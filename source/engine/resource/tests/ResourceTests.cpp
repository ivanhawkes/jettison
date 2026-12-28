#include <jettison/resource/ResourceHandle.h>
#include <jettison/resource/ResourceManager.h>

#include <jettison/core/Log.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/profile/FrameEvents.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>
#include <jettison/vfs/Pack.h>

#include <doctest/doctest.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <format>
#include <future>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace Jettison;
using Resource::Status;

namespace
{
struct Text
{
	std::string contents;
};

struct Length
{
	std::size_t bytes{0};
};

struct Shout
{
	std::string contents;
};

struct Echo
{
	std::string contents;
};

// A base and a mod mount of their own per test case, removed when the fixture goes.
class Scratch : public Test::Scratch
{
  public:
	Scratch() : Test::Scratch{"resource-tests"}
	{
		std::filesystem::create_directories(Path("base"));
		std::filesystem::create_directories(Path("mod"));
		m_fileSystem.AddMount({"base", Path("base"), false});
		m_fileSystem.AddMount({"mod", Path("mod"), false});
	}


	const Vfs::FileSystem &Files() const
	{
		return m_fileSystem;
	}

  private:
	Vfs::FileSystem m_fileSystem;
};


// A Text is the file's bytes; a file that says "bad" is refused, as a parser refuses bad data.
Resource::Loader<Text> TextLoader()
{
	return {
	    [](std::span<const std::byte> bytes, std::string_view)
	    {
		    std::string contents{reinterpret_cast<const char *>(bytes.data()), bytes.size()};
		    if (contents == "bad")
			    throw std::runtime_error{"the text is bad"};
		    return std::make_unique<Text>(Text{std::move(contents)});
	    },
	    {},
	    {}};
}


// Finishes the loads the worker has, as a frame's Update does once they are done.
void Settle(Jobs::IoWorker &worker, Resource::ResourceManager &manager)
{
	worker.WaitIdle();
	manager.Update();
}


Resource::ResourceOptions NoHotReload()
{
	return {.hotReload = false, .pollInterval = {}};
}


// TextLoader, counting its reads, and the two types made from a Text: its length and its contents
// in capitals.
void RegisterMadeFromText(
    Resource::ResourceManager &manager, std::shared_ptr<std::atomic<int>> reads, bool keep)
{
	Resource::Loader<Text> text = TextLoader();
	text.decode = [reads, decode = std::move(text.decode)](
	                  std::span<const std::byte> bytes, std::string_view path)
	{
		++*reads;
		return decode(bytes, path);
	};
	text.keep = keep;
	manager.RegisterLoader(std::move(text));
	manager.RegisterLoader(
	    Resource::DerivedLoader<Length, Text>{
	        [](const Text &source, std::string_view)
	        { return std::make_unique<Length>(Length{source.contents.size()}); },
	        {},
	        {}});
	manager.RegisterLoader(
	    Resource::DerivedLoader<Shout, Text>{
	        [](const Text &source, std::string_view)
	        {
		        if (source.contents == "quiet")
			        throw std::runtime_error{"nothing to shout"};
		        std::string contents = source.contents;
		        for (char &character : contents)
			        character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
		        return std::make_unique<Shout>(Shout{std::move(contents)});
	        },
	        {},
	        {}});
}
} // namespace


TEST_CASE("Resource: a default handle is null and handles compare by index and generation")
{
	using Handle = Resource::ResourceHandle<Text>;
	CHECK(Handle{}.IsNull());
	CHECK(Handle{3, 1} == Handle{3, 1});
	CHECK(Handle{3, 1} != Handle{3, 2});
}


TEST_CASE("Resource: a load returns at once, and the value is there after the next Update")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	manager.RegisterLoader(TextLoader());

	const auto handle = manager.Load<Text>("greeting.txt");
	CHECK_FALSE(handle.IsNull());
	CHECK(manager.StatusOf(handle) == Status::Loading);
	CHECK(manager.TryGet(handle) == nullptr);
	CHECK(manager.RevisionOf(handle) == 0);

	Settle(worker, manager);
	CHECK(manager.StatusOf(handle) == Status::Ready);
	REQUIRE(manager.TryGet(handle) != nullptr);
	CHECK(manager.TryGet(handle)->contents == "hello");
	CHECK(manager.RevisionOf(handle) == 1);
	CHECK(manager.ErrorOf(handle).empty());
}


TEST_CASE("Resource: under a limit one load at least is finished, in order, and the rest stay loading")
{
	const Scratch scratch;
	for (const char *name : {"a", "b", "c"})
		scratch.Put(std::string{"base/"} + name + ".txt", name);
	Jobs::IoWorker worker;
	bool room = true;
	std::string finished;
	Resource::Loader<Text> loader = TextLoader();
	loader.finish = [&](Text &text, std::string_view) { finished += text.contents; };
	loader.fits = [&](const Text &) { return room; };

	SUBCASE("by time")
	{
		Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
		manager.RegisterLoader(std::move(loader));
		const Resource::Held<Text> a{manager, "a.txt"};
		Resource::Held<Text> b{manager, "b.txt"};
		const Resource::Held<Text> c{manager, "c.txt"};
		worker.WaitIdle();
		manager.Update(std::chrono::nanoseconds{0});
		CHECK(finished == "a");
		CHECK(manager.StatusOf(b.Handle()) == Status::Loading);
		CHECK(manager.Loading() == 2);

		// Let go before its turn, it is never finished.
		b = {};
		manager.Update(std::chrono::nanoseconds{0});
		manager.Update(std::chrono::nanoseconds{0});
		CHECK(finished == "ac");
		CHECK(manager.Loading() == 0);
	}
	SUBCASE("by what fits")
	{
		Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
		manager.RegisterLoader(std::move(loader));
		const Resource::Held<Text> a{manager, "a.txt"};
		const Resource::Held<Text> b{manager, "b.txt"};
		const Resource::Held<Text> c{manager, "c.txt"};
		worker.WaitIdle();
		room = false;
		manager.Update(std::chrono::hours{1});
		CHECK(finished == "a");
		room = true;
		manager.Update(std::chrono::hours{1});
		CHECK(finished == "abc");
	}
	SUBCASE("which settled loads have none of")
	{
		Resource::ResourceManager manager{
		    scratch.Files(), worker, {.hotReload = false, .settleLoads = true}};
		manager.RegisterLoader(std::move(loader));
		const Resource::Held<Text> a{manager, "a.txt"};
		const Resource::Held<Text> b{manager, "b.txt"};
		room = false;
		manager.Update(std::chrono::nanoseconds{0});
		CHECK(finished == "ab");
	}
}


TEST_CASE("Resource: settled, a load and those its finish asks for end in one Update")
{
	const Scratch scratch;
	scratch.Put("base/parent.txt", "parent");
	scratch.Put("base/child.txt", "child");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    scratch.Files(), worker, {.hotReload = false, .settleLoads = true}};
	Resource::ResourceHandle<Text> child;
	manager.RegisterLoader(
	    Resource::Loader<Text>{
	        [](std::span<const std::byte> bytes, std::string_view)
	        {
		        std::this_thread::sleep_for(std::chrono::milliseconds{50});
		        return std::make_unique<Text>(
		            Text{std::string{reinterpret_cast<const char *>(bytes.data()), bytes.size()}});
	        },
	        [&](Text &text, std::string_view)
	        {
		        if (text.contents == "parent")
			        child = manager.Load<Text>("child.txt");
	        },
	        {}});

	const auto parent = manager.Load<Text>("parent.txt");
	CHECK(manager.Loading() == 1);
	manager.Update();
	CHECK(manager.StatusOf(parent) == Status::Ready);
	REQUIRE_FALSE(child.IsNull());
	CHECK(manager.StatusOf(child) == Status::Ready);
	CHECK(manager.Loading() == 0);
	manager.Release(child);
	manager.Release(parent);
}


TEST_CASE("Resource: the count of first loads in flight, which a reload and a failure leave")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	scratch.Put("base/other.txt", "other");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	manager.RegisterLoader(TextLoader());
	CHECK(manager.Loading() == 0);

	const auto greeting = manager.Load<Text>("greeting.txt");
	const auto again = manager.Load<Text>("greeting.txt");
	const auto missing = manager.Load<Text>("missing.txt");
	CHECK(manager.Loading() == 2);
	Settle(worker, manager);
	CHECK(manager.StatusOf(missing) == Status::Failed);
	CHECK(manager.Loading() == 0);

	// A reload keeps the value it replaces, so it is not a resource still to arrive.
	manager.ReloadAll();
	CHECK(manager.Loading() == 0);
	const auto other = manager.Load<Text>("other.txt");
	CHECK(manager.Loading() == 1);

	// Released while in flight, it is no longer anything's to wait for.
	manager.Release(other);
	CHECK(manager.Loading() == 0);
	Settle(worker, manager);
	manager.Release(greeting);
	manager.Release(again);
	manager.Release(missing);
}


TEST_CASE("Resource: loads of one path share a slot, counted, and the last release frees it")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	manager.RegisterLoader(TextLoader());

	const auto first = manager.Load<Text>("greeting.txt");
	const auto second = manager.Load<Text>("greeting.txt");
	CHECK(first == second);
	Settle(worker, manager);

	manager.Release(first);
	CHECK(manager.TryGet(second) != nullptr);
	manager.Release(second);
	CHECK(manager.StatusOf(second) == Status::Invalid);
	CHECK(manager.TryGet(second) == nullptr);
	CHECK_THROWS_WITH_AS(
	    manager.Release(second), doctest::Contains("released a stale handle"), std::logic_error);

	// The slot is reused under a new generation, so the old handle stays stale.
	scratch.Put("base/other.txt", "other");
	const auto reused = manager.Load<Text>("other.txt");
	CHECK(reused.index == first.index);
	CHECK(reused.generation != first.generation);
	Settle(worker, manager);
	CHECK(manager.TryGet(first) == nullptr);
	CHECK(manager.TryGet(reused)->contents == "other");
}


TEST_CASE("Resource: each type has its own table, so one path can be two resources")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	manager.RegisterLoader(TextLoader());
	manager.RegisterLoader(
	    Resource::Loader<Length>{
	        [](std::span<const std::byte> bytes, std::string_view)
	        { return std::make_unique<Length>(Length{bytes.size()}); },
	        {},
	        {}});

	const auto text = manager.Load<Text>("greeting.txt");
	const auto length = manager.Load<Length>("greeting.txt");
	Settle(worker, manager);
	CHECK(manager.TryGet(text)->contents == "hello");
	CHECK(manager.TryGet(length)->bytes == 5);
}


TEST_CASE("Resource: a missing file or bad data fails the resource, with the reason kept")
{
	const Scratch scratch;
	scratch.Put("base/bad.txt", "bad");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	manager.RegisterLoader(TextLoader());

	const auto missing = manager.Load<Text>("missing.txt");
	const auto bad = manager.Load<Text>("bad.txt");
	Settle(worker, manager);
	CHECK(manager.StatusOf(missing) == Status::Failed);
	CHECK(manager.ErrorOf(missing) == "'missing.txt' is not in any mount");
	CHECK(manager.TryGet(missing) == nullptr);
	CHECK(manager.StatusOf(bad) == Status::Failed);
	CHECK(manager.ErrorOf(bad) == "the text is bad");

	// A failed resource still holds its reference until it is released.
	manager.Release(bad);
	CHECK(manager.StatusOf(bad) == Status::Invalid);
}


TEST_CASE("Resource: misuse is refused at the call")
{
	const Scratch scratch;
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	CHECK_THROWS_WITH_AS(
	    (void)manager.Load<Text>("greeting.txt"), doctest::Contains("no loader is registered"),
	    std::logic_error);
	manager.RegisterLoader(TextLoader());
	CHECK_THROWS_WITH_AS(
	    manager.RegisterLoader(TextLoader()), doctest::Contains("already registered"),
	    std::logic_error);
	CHECK_THROWS_AS(manager.RegisterLoader(Resource::Loader<Length>{}), std::logic_error);
	CHECK_THROWS_AS((void)manager.Load<Text>("../escape.txt"), std::invalid_argument);
	CHECK_THROWS_AS(manager.Release(Resource::ResourceHandle<Text>{}), std::logic_error);
}


TEST_CASE("Resource: decode runs on the worker and finish on the main thread, and finish can fail")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	scratch.Put("base/refused.txt", "refused");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	const std::thread::id main = std::this_thread::get_id();
	bool decodedOffMain = true;
	bool finishedOnMain = true;
	manager.RegisterLoader(
	    Resource::Loader<Text>{
	        [&](std::span<const std::byte> bytes, std::string_view)
	        {
		        decodedOffMain = decodedOffMain && std::this_thread::get_id() != main;
		        return std::make_unique<Text>(
		            Text{std::string{reinterpret_cast<const char *>(bytes.data()), bytes.size()}});
	        },
	        [&](Text &text, std::string_view path)
	        {
		        finishedOnMain = finishedOnMain && std::this_thread::get_id() == main;
		        if (path == "refused.txt")
			        throw std::runtime_error{"the upload was refused"};
		        text.contents += ", finished";
	        },
	        {}});

	// Each is an event of the frame's, the reads told apart as they do not hold it up.
	Profile::StartFrame();
	const auto greeting = manager.Load<Text>("greeting.txt");
	const auto refused = manager.Load<Text>("refused.txt");
	Settle(worker, manager);
	std::string events;
	for (const Profile::FrameEvent &event : Profile::EndFrame().events)
		events += std::format("{} {}{}; ", event.kind, event.name, event.beside ? " beside" : "");
	CHECK(
	    events == "loads greeting.txt beside; loads refused.txt beside; resources greeting.txt; "
	              "resources refused.txt; ");
	CHECK(decodedOffMain);
	CHECK(finishedOnMain);
	CHECK(manager.TryGet(greeting)->contents == "hello, finished");
	CHECK(manager.StatusOf(refused) == Status::Failed);
	CHECK(manager.ErrorOf(refused) == "the upload was refused");
}


TEST_CASE("Resource: a release while the load is in flight drops its result")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	scratch.Put("base/other.txt", "other");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	manager.RegisterLoader(TextLoader());

	// Hold the worker so the load stays in flight until the slot has been released and reused.
	std::promise<void> open;
	worker.Enqueue([gate = open.get_future().share()] { gate.wait(); }, {});
	const auto released = manager.Load<Text>("greeting.txt");
	manager.Release(released);
	const auto reused = manager.Load<Text>("other.txt");
	REQUIRE(reused.index == released.index);
	open.set_value();
	Settle(worker, manager);

	CHECK(manager.TryGet(released) == nullptr);
	REQUIRE(manager.TryGet(reused) != nullptr);
	CHECK(manager.TryGet(reused)->contents == "other");
}


TEST_CASE("Resource: a manager destroyed with work in flight drops the completions")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	{
		Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
		manager.RegisterLoader(TextLoader());
		(void)manager.Load<Text>("greeting.txt");
	}
	worker.WaitIdle();
	worker.Drain();
}


TEST_CASE(
    "Resource: hot reload keeps the handle, bumps the revision, and keeps the old value on failure")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	manager.RegisterLoader(TextLoader());
	const auto handle = manager.Load<Text>("greeting.txt");
	Settle(worker, manager);

	// Nothing changed, so nothing reloads.
	manager.CheckForChanges();
	Settle(worker, manager);
	CHECK(manager.RevisionOf(handle) == 1);

	// The sizes differ at each step, so the change is seen whatever the clock's resolution.
	scratch.Put("base/greeting.txt", "hello again");
	manager.CheckForChanges();
	Settle(worker, manager);
	CHECK(manager.TryGet(handle)->contents == "hello again");
	CHECK(manager.RevisionOf(handle) == 2);

	// A mod shadowing the file is a change too.
	scratch.Put("mod/greeting.txt", "modded hello");
	manager.CheckForChanges();
	Settle(worker, manager);
	CHECK(manager.TryGet(handle)->contents == "modded hello");
	CHECK(manager.RevisionOf(handle) == 3);

	// A bad save keeps the last good value, with the reason.
	scratch.Put("mod/greeting.txt", "bad");
	manager.CheckForChanges();
	Settle(worker, manager);
	CHECK(manager.StatusOf(handle) == Status::Ready);
	CHECK(manager.TryGet(handle)->contents == "modded hello");
	CHECK(manager.RevisionOf(handle) == 3);
	CHECK(manager.ErrorOf(handle) == "the text is bad");

	// Removing the mod's file falls back to the base, and the error clears.
	scratch.Remove("mod/greeting.txt");
	manager.CheckForChanges();
	Settle(worker, manager);
	CHECK(manager.TryGet(handle)->contents == "hello again");
	CHECK(manager.RevisionOf(handle) == 4);
	CHECK(manager.ErrorOf(handle).empty());
}


TEST_CASE("Resource: hot reload reads a pack written again, and keeps the old one if it is damaged")
{
	const Scratch scratch;
	scratch.Put("src/greeting.txt", "hello");
	Vfs::WritePack(scratch.Path("src"), scratch.Path("mod.pack"));
	Vfs::FileSystem files;
	files.AddMount({"mod", scratch.Path("mod.pack")});
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{files, worker, NoHotReload()};
	manager.RegisterLoader(TextLoader());
	const auto handle = manager.Load<Text>("greeting.txt");
	Settle(worker, manager);
	CHECK(manager.TryGet(handle)->contents == "hello");

	// The sizes differ at each step, so the change is seen whatever the clock's resolution.
	scratch.Put("src/greeting.txt", "hello from a new pack");
	Vfs::WritePack(scratch.Path("src"), scratch.Path("mod.pack"));
	manager.CheckForChanges();
	Settle(worker, manager);
	CHECK(manager.TryGet(handle)->contents == "hello from a new pack");
	CHECK(manager.RevisionOf(handle) == 2);

	// A pack that does not open leaves the old one, and no reload.
	scratch.Put("broken.pack", "not a pack at all");
	std::filesystem::rename(scratch.Path("broken.pack"), scratch.Path("mod.pack"));
	manager.CheckForChanges();
	Settle(worker, manager);
	CHECK(manager.TryGet(handle)->contents == "hello from a new pack");
	CHECK(manager.RevisionOf(handle) == 2);
}


TEST_CASE(
    "Resource: hot reload keeps the value of a file it cannot look up, and reads it again once it can")
{
	const Scratch scratch;
	scratch.Put("base/greetings/a.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	manager.RegisterLoader(TextLoader());
	const auto handle = manager.Load<Text>("greetings/a.txt");
	Settle(worker, manager);
	REQUIRE(manager.TryGet(handle) != nullptr);

	std::filesystem::permissions(scratch.Path("base/greetings"), std::filesystem::perms::none);

	// Root looks it up anyway, and the case is not made.
	std::error_code error;
	if (!std::filesystem::exists(scratch.Path("base/greetings/a.txt"), error))
	{
		CHECK_NOTHROW(manager.CheckForChanges());
		Settle(worker, manager);
		CHECK(manager.TryGet(handle)->contents == "hello");
		CHECK(manager.ErrorOf(handle).find("greetings/a.txt") != std::string::npos);
	}
	std::filesystem::permissions(scratch.Path("base/greetings"), std::filesystem::perms::owner_all);
	manager.CheckForChanges();
	Settle(worker, manager);
	CHECK(manager.TryGet(handle)->contents == "hello");
	CHECK(manager.ErrorOf(handle).empty());
}


TEST_CASE("Resource: hot reload retries a failed resource once its file appears, from Update")
{
	const Scratch scratch;
	Jobs::IoWorker worker;

	// A zero interval polls on every Update.
	Resource::ResourceManager manager{scratch.Files(), worker, {.hotReload = true, .pollInterval = {}}};
	manager.RegisterLoader(TextLoader());
	const auto handle = manager.Load<Text>("late.txt");
	Settle(worker, manager);
	CHECK(manager.StatusOf(handle) == Status::Failed);

	scratch.Put("base/late.txt", "here now");
	manager.Update(); // Sees the change and starts the reload.
	Settle(worker, manager);
	CHECK(manager.StatusOf(handle) == Status::Ready);
	CHECK(manager.TryGet(handle)->contents == "here now");
}


TEST_CASE("Resource: retire sees a value a reload replaced and a value the last release dropped")
{
	const Scratch scratch;
	scratch.Put("base/note.txt", "first");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	auto retired = std::make_shared<std::vector<std::string>>();
	Resource::Loader<Text> loader = TextLoader();
	loader.retire = [retired](Text &text) { retired->push_back(text.contents); };
	manager.RegisterLoader(std::move(loader));

	const auto handle = manager.Load<Text>("note.txt");
	Settle(worker, manager);
	CHECK(retired->empty());

	// A failed reload keeps the value, so nothing is retired.
	scratch.Put("base/note.txt", "bad");
	manager.ReloadAll();
	Settle(worker, manager);
	CHECK(retired->empty());
	CHECK(manager.TryGet(handle)->contents == "first");

	// ReloadAll reads the file whether or not its stamp moved.
	scratch.Put("base/note.txt", "second");
	manager.ReloadAll();
	Settle(worker, manager);
	CHECK(*retired == std::vector<std::string>{"first"});
	CHECK(manager.TryGet(handle)->contents == "second");
	CHECK(manager.RevisionOf(handle) == 2);

	manager.Release(handle);
	CHECK(*retired == std::vector<std::string>{"first", "second"});
}


TEST_CASE("Resource: types made from another share its one read, and a changed file makes both again")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, {.hotReload = true, .pollInterval = {}}};
	const auto reads = std::make_shared<std::atomic<int>>(0);
	RegisterMadeFromText(manager, reads, false);

	// The first starts the read, whose job makes it; the second, asked for while the read is in
	// flight, is made from it once it lands.
	const auto length = manager.Load<Length>("greeting.txt");
	const auto shout = manager.Load<Shout>("greeting.txt");
	CHECK(manager.Loading() == 3);
	Settle(worker, manager);
	CHECK(manager.TryGet(length)->bytes == 5);
	Settle(worker, manager);
	CHECK(*reads == 1);
	CHECK(manager.TryGet(length)->bytes == 5);
	CHECK(manager.TryGet(shout)->contents == "HELLO");
	CHECK(manager.Loading() == 0);

	// The source is not kept once they have it.
	const auto text = manager.Load<Text>("greeting.txt");
	CHECK(manager.StatusOf(text) == Status::Ready);
	CHECK(manager.TryGet(text) == nullptr);

	scratch.Put("base/greeting.txt", "hello there");
	manager.Update(); // Sees the change and starts the reload.
	Settle(worker, manager);
	CHECK(*reads == 2);
	CHECK(manager.TryGet(length)->bytes == 11);
	CHECK(manager.TryGet(shout)->contents == "HELLO THERE");
	CHECK(manager.RevisionOf(length) == 2);
	CHECK(manager.RevisionOf(shout) == 2);

	// ReloadAll reads the file whether or not it changed, and makes both again from that read.
	manager.ReloadAll();
	Settle(worker, manager);
	CHECK(*reads == 3);
	CHECK(manager.RevisionOf(length) == 3);
	CHECK(manager.RevisionOf(shout) == 3);
	manager.Release(text);
	manager.Release(length);
	manager.Release(shout);
}


TEST_CASE("Resource: a reload is one line at debug, however much is made from the file, none at info")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	RegisterMadeFromText(manager, std::make_shared<std::atomic<int>>(0), false);
	const Test::LogCapture capture{"resource"};
	Core::SetLogLevel("resource", Core::Severity::Trace);
	const auto length = manager.Load<Length>("greeting.txt");
	const auto shout = manager.Load<Shout>("greeting.txt");
	Settle(worker, manager);
	Settle(worker, manager);
	// The read's, and that of the one asked for while it was in flight, made after.
	CHECK(
	    capture.Messages() ==
	    std::vector<std::string>{"'greeting.txt' loaded", "'greeting.txt' loaded"});
	CHECK(capture.Records().front().severity == Core::Severity::Trace);

	Core::SetLogLevel("resource", Core::Severity::Debug);
	Test::LogCapture reloads{"resource"};
	manager.ReloadAll();
	Settle(worker, manager);
	CHECK(reloads.Messages() == std::vector<std::string>{"'greeting.txt' reloaded"});
	CHECK(reloads.Records().front().severity == Core::Severity::Debug);

	Core::ResetLogLevel("resource");
	reloads.Clear();
	manager.ReloadAll();
	Settle(worker, manager);
	CHECK(reloads.Records().empty());
	manager.Release(length);
	manager.Release(shout);
}


TEST_CASE("Resource: a type made from another, asked for late, reads only if the source was dropped")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;

	// Asked for while the read is in flight, it is made once the read lands, from that read.
	{
		Resource::ResourceManager manager{
		    scratch.Files(), worker, {.hotReload = false, .settleLoads = true}};
		const auto reads = std::make_shared<std::atomic<int>>(0);
		RegisterMadeFromText(manager, reads, false);
		const auto length = manager.Load<Length>("greeting.txt");
		worker.WaitIdle();
		const auto shout = manager.Load<Shout>("greeting.txt");
		manager.Update();
		CHECK(*reads == 1);
		CHECK(manager.TryGet(shout)->contents == "HELLO");

		// Asked for once the source was dropped, the file is read again for it alone, and the
		// type made before is left as it was.
		manager.Release(shout);
		const auto again = manager.Load<Shout>("greeting.txt");
		manager.Update();
		CHECK(*reads == 2);
		CHECK(manager.TryGet(again)->contents == "HELLO");
		CHECK(manager.RevisionOf(length) == 1);
		manager.Release(again);
		manager.Release(length);
	}

	// A kept source makes a late type without a read, and goes with the last type made from it.
	{
		Resource::ResourceManager manager{
		    scratch.Files(), worker, {.hotReload = false, .settleLoads = true}};
		const auto reads = std::make_shared<std::atomic<int>>(0);
		RegisterMadeFromText(manager, reads, true);
		const auto length = manager.Load<Length>("greeting.txt");
		manager.Update();
		const auto shout = manager.Load<Shout>("greeting.txt");
		manager.Update();
		CHECK(*reads == 1);
		CHECK(manager.TryGet(shout)->contents == "HELLO");
		manager.Release(length);
		manager.Release(shout);
		const auto reloaded = manager.Load<Length>("greeting.txt");
		manager.Update();
		CHECK(*reads == 2);
		manager.Release(reloaded);
	}
}


TEST_CASE("Resource: a type asked for late reads for itself, and leaves the others as they were")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	const auto reads = std::make_shared<std::atomic<int>>(0);
	RegisterMadeFromText(manager, reads, false);
	const auto length = manager.Load<Length>("greeting.txt");
	Settle(worker, manager);

	// The file changed since the source's read: the late type is made from what it reads, and the
	// type made before keeps its value until the next poll reloads the source.
	scratch.Put("base/greeting.txt", "hello there");
	const auto shout = manager.Load<Shout>("greeting.txt");
	Settle(worker, manager);
	CHECK(*reads == 2);
	CHECK(manager.TryGet(shout)->contents == "HELLO THERE");
	CHECK(manager.TryGet(length)->bytes == 5);
	CHECK(manager.RevisionOf(length) == 1);

	manager.CheckForChanges();
	Settle(worker, manager);
	CHECK(*reads == 3);
	CHECK(manager.TryGet(length)->bytes == 11);
	CHECK(manager.RevisionOf(length) == 2);
	CHECK(manager.RevisionOf(shout) == 2);
	manager.Release(length);
	manager.Release(shout);
}


TEST_CASE("Resource: a type asked for while another is made from a dropped source is made too")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	const auto reads = std::make_shared<std::atomic<int>>(0);
	RegisterMadeFromText(manager, reads, false);
	manager.RegisterLoader(
	    Resource::DerivedLoader<Echo, Text>{
	        [](const Text &source, std::string_view)
	        { return std::make_unique<Echo>(Echo{source.contents}); },
	        {},
	        {}});

	// The second is made from the read's value as it lands, held on the worker; the source is dropped
	// then, so the third, asked for meanwhile, reads the file.
	const auto length = manager.Load<Length>("greeting.txt");
	worker.WaitIdle();
	const auto shout = manager.Load<Shout>("greeting.txt");
	std::promise<void> open;
	worker.Enqueue([gate = open.get_future().share()] { gate.wait(); }, {});
	manager.Update();
	const auto echo = manager.Load<Echo>("greeting.txt");
	open.set_value();
	Settle(worker, manager);
	Settle(worker, manager);

	CHECK(*reads == 2);
	CHECK(manager.Loading() == 0);
	CHECK(manager.RevisionOf(length) == 1);
	CHECK(manager.RevisionOf(shout) == 1);
	CHECK(manager.RevisionOf(echo) == 1);
	CHECK(manager.TryGet(echo)->contents == "hello");
	manager.Release(length);
	manager.Release(shout);
	manager.Release(echo);
}


TEST_CASE("Resource: a load in flight is not started again by a poll, nor a reload by ReloadAll")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	const auto reads = std::make_shared<std::atomic<int>>(0);
	RegisterMadeFromText(manager, reads, true);

	std::promise<void> first;
	worker.Enqueue([gate = first.get_future().share()] { gate.wait(); }, {});
	const auto handle = manager.Load<Text>("greeting.txt");
	manager.CheckForChanges();
	manager.CheckForChanges();
	first.set_value();
	Settle(worker, manager);
	CHECK(*reads == 1);
	CHECK(manager.RevisionOf(handle) == 1);

	std::promise<void> second;
	worker.Enqueue([gate = second.get_future().share()] { gate.wait(); }, {});
	manager.ReloadAll();
	manager.ReloadAll();
	second.set_value();
	Settle(worker, manager);
	CHECK(*reads == 2);
	CHECK(manager.RevisionOf(handle) == 2);
	manager.Release(handle);
}


TEST_CASE("Resource: Update checks the files once a poll interval, not every frame")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    scratch.Files(), worker, {.hotReload = true, .pollInterval = std::chrono::hours{1}}};
	manager.RegisterLoader(TextLoader());
	const auto handle = manager.Load<Text>("greeting.txt");
	Settle(worker, manager);

	scratch.Put("base/greeting.txt", "hello again");
	manager.Update();
	Settle(worker, manager);
	CHECK(manager.RevisionOf(handle) == 1);
	CHECK(manager.ChangeChecks() == 0);
	manager.Release(handle);
}


TEST_CASE("Resource: a held reference is released as it goes, and a new one loads before the old goes")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	const auto reads = std::make_shared<std::atomic<int>>(0);
	RegisterMadeFromText(manager, reads, true);

	// Moved, the reference goes with it: the one moved from releases nothing as it goes.
	Resource::Held<Text> held;
	Resource::ResourceHandle<Text> handle;
	{
		Resource::Held<Text> first{manager, "greeting.txt"};
		Settle(worker, manager);
		handle = first.Handle();
		CHECK(manager.StatusOf(handle) == Status::Ready);
		held = std::move(first);
	}
	CHECK(held.Handle() == handle);
	CHECK(manager.StatusOf(handle) == Status::Ready);

	// The same path assigned over it keeps the slot, its value and its one read.
	held = Resource::Held<Text>{manager, "greeting.txt"};
	CHECK(held.Handle() == handle);
	CHECK(manager.StatusOf(handle) == Status::Ready);
	CHECK(*reads == 1);

	held = {};
	CHECK(manager.StatusOf(handle) == Status::Invalid);
	{
		const Resource::Held<Text> scoped{manager, "greeting.txt"};
		CHECK(manager.Loading() == 1);
	}
	CHECK(manager.Loading() == 0);
}


TEST_CASE("Resource: a source that fails fails what is made from it, with its error, until it reloads")
{
	const Scratch scratch;
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{
	    scratch.Files(), worker, {.hotReload = true, .pollInterval = {}, .settleLoads = true}};
	const auto reads = std::make_shared<std::atomic<int>>(0);
	RegisterMadeFromText(manager, reads, false);

	const auto length = manager.Load<Length>("late.txt");
	manager.Update();
	CHECK(manager.StatusOf(length) == Status::Failed);
	CHECK(manager.ErrorOf(length) == "'late.txt' is not in any mount");

	// Asked for after the failure, it fails at once, with the same error.
	const auto shout = manager.Load<Shout>("late.txt");
	CHECK(manager.StatusOf(shout) == Status::Failed);
	CHECK(manager.ErrorOf(shout) == "'late.txt' is not in any mount");

	scratch.Put("base/late.txt", "here");
	manager.Update(); // Sees the file and starts the reload.
	manager.Update();
	CHECK(manager.TryGet(length)->bytes == 4);
	CHECK(manager.TryGet(shout)->contents == "HERE");
	CHECK(manager.ErrorOf(shout).empty());

	// A reload that fails keeps the values made before, and says why.
	scratch.Put("base/late.txt", "bad");
	manager.Update();
	manager.Update();
	CHECK(manager.TryGet(length)->bytes == 4);
	CHECK(manager.StatusOf(length) == Status::Ready);
	CHECK(manager.ErrorOf(length) == "the text is bad");

	// A type that cannot be made from a good source fails alone.
	scratch.Put("base/late.txt", "quiet");
	manager.Update();
	manager.Update();
	CHECK(manager.TryGet(length)->bytes == 5);
	CHECK(manager.ErrorOf(length).empty());
	CHECK(manager.TryGet(shout)->contents == "HERE");
	CHECK(manager.ErrorOf(shout) == "nothing to shout");
	manager.Release(length);
	manager.Release(shout);
}


TEST_CASE("Resource: a type made from one with no loader, or from a made type, is refused")
{
	const Scratch scratch;
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	manager.RegisterLoader(
	    Resource::DerivedLoader<Length, Text>{
	        [](const Text &source, std::string_view)
	        { return std::make_unique<Length>(Length{source.contents.size()}); },
	        {},
	        {}});
	CHECK_THROWS_WITH_AS(
	    (void)manager.Load<Length>("a.txt"), doctest::Contains("no loader"), std::logic_error);
	manager.RegisterLoader(TextLoader());
	manager.RegisterLoader(
	    Resource::DerivedLoader<Echo, Length>{
	        [](const Length &, std::string_view) { return std::make_unique<Echo>(); }, {}, {}});
	CHECK_THROWS_AS((void)manager.Load<Echo>("a.txt"), std::logic_error);
	CHECK_THROWS_AS(manager.RegisterLoader(Resource::DerivedLoader<Shout, Text>{}), std::logic_error);
	CHECK(manager.Loading() == 0);
}


TEST_CASE("Resource: a loader that reads its file itself is given the file system, not the bytes")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	scratch.Put("mod/greeting.txt", "howdy");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};

	// The first two bytes of the file from the mount it is found in, the topmost.
	manager.RegisterLoader(
	    Resource::Loader<Text>{
	        .decode = {},
	        .finish = {},
	        .retire = {},
	        .keep = true,
	        .load = [](const Vfs::FileSystem &files, std::string_view path) -> std::unique_ptr<Text>
	        {
		        const std::optional<Vfs::FileInfo> info = files.Find(path);
		        if (!info)
			        return nullptr;
		        const std::vector<std::byte> bytes =
		            files.ReadRangeInMount(info->mount, path, 0, 2).value();
		        return std::make_unique<Text>(
		            Text{std::string{reinterpret_cast<const char *>(bytes.data()), bytes.size()}});
	        }});
	const auto greeting = manager.Load<Text>("greeting.txt");
	const auto missing = manager.Load<Text>("missing.txt");
	Settle(worker, manager);
	REQUIRE(manager.StatusOf(greeting) == Status::Ready);
	CHECK(manager.TryGet(greeting)->contents == "ho");
	CHECK(manager.StatusOf(missing) == Status::Failed);
	CHECK(manager.ErrorOf(missing).find("not in any mount") != std::string_view::npos);
	manager.Release(greeting);
	manager.Release(missing);
}


TEST_CASE("Resource: a text loader makes the value from the file's text and its path")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
	manager.RegisterTextLoader<Text>([](std::string_view text, std::string_view path)
	                                 { return Text{std::format("{} from {}", text, path)}; });

	const auto handle = manager.Load<Text>("greeting.txt");
	Settle(worker, manager);
	REQUIRE(manager.TryGet(handle) != nullptr);
	CHECK(manager.TryGet(handle)->contents == "hello from greeting.txt");
}


TEST_CASE("Resource: a type made from one with a finish or a retire is refused, however registered")
{
	// The worker may be reading the source's value as either runs.
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	const auto lengthLoader = []
	{
		return Resource::DerivedLoader<Length, Text>{
		    [](const Text &source, std::string_view)
		    { return std::make_unique<Length>(Length{source.contents.size()}); },
		    {},
		    {}};
	};
	for (const bool finishes : {true, false})
		for (const bool sourceFirst : {true, false})
		{
			CAPTURE(finishes);
			CAPTURE(sourceFirst);
			Resource::ResourceManager manager{scratch.Files(), worker, NoHotReload()};
			Resource::Loader<Text> text = TextLoader();
			if (finishes)
				text.finish = [](Text &, std::string_view) {};
			else
				text.retire = [](Text &) {};
			if (!sourceFirst)
				manager.RegisterLoader(lengthLoader());
			manager.RegisterLoader(text);
			if (sourceFirst)
				manager.RegisterLoader(lengthLoader());
			CHECK_THROWS_WITH_AS(
			    (void)manager.Load<Length>("greeting.txt"), doctest::Contains("finish or a retire"),
			    std::logic_error);
			CHECK(manager.Loading() == 0);

			// On its own the source may have both, unless it is kept only to make others.
			manager.Release(manager.Load<Text>("greeting.txt"));
			Resource::ResourceManager unkept{scratch.Files(), worker, NoHotReload()};
			text.keep = false;
			CHECK_THROWS_AS(unkept.RegisterLoader(text), std::logic_error);
		}
}


TEST_CASE("Resource: a late read that a reload overtakes is dropped before it is published")
{
	const Scratch scratch;
	scratch.Put("base/greeting.txt", "hello");
	Jobs::IoWorker worker;
	Resource::ResourceManager manager{scratch.Files(), worker, {.hotReload = true, .pollInterval = {}}};
	RegisterMadeFromText(manager, std::make_shared<std::atomic<int>>(0), false);
	const auto length = manager.Load<Length>("greeting.txt");
	Settle(worker, manager);

	// Its own read is done and waits for the main thread as the changed file starts the source's.
	const auto shout = manager.Load<Shout>("greeting.txt");
	worker.WaitIdle();
	scratch.Put("base/greeting.txt", "hello there");
	manager.CheckForChanges();
	Settle(worker, manager);
	CHECK(manager.TryGet(shout)->contents == "HELLO THERE");
	CHECK(manager.RevisionOf(shout) == 1);
	CHECK(manager.RevisionOf(length) == 2);
	manager.Release(shout);
	manager.Release(length);
}
