// A shipped build has no socket to test, and refuses the flag (AppArgumentsTests.cpp).
#ifndef NDEBUG

#include "../src/ConsoleSocket.h"

#include <doctest/doctest.h>

#include <array>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>

#include <sys/socket.h>
#include <sys/un.h>

#include <jettison/test/Scratch.h>

using namespace Jettison;

namespace
{
Core::UniqueDescriptor Connect(const std::filesystem::path &path)
{
	Core::UniqueDescriptor descriptor{socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)};
	sockaddr_un address{};
	address.sun_family = AF_UNIX;
	std::strncpy(address.sun_path, path.c_str(), sizeof(address.sun_path) - 1);
	REQUIRE(
	    connect(descriptor.Get(), reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0);
	return descriptor;
}


void Send(const Core::UniqueDescriptor &to, std::string_view text)
{
	REQUIRE(Core::WriteAll(to.Get(), text.data(), text.size()));
}


// All that comes until the other end closes.
std::string Answered(const Core::UniqueDescriptor &by)
{
	std::string text;
	std::array<char, 4096> bytes{};
	for (ssize_t count = 0; (count = read(by.Get(), bytes.data(), bytes.size())) > 0;)
		text.append(bytes.data(), static_cast<std::size_t>(count));
	return text;
}


std::string Echo(const std::string &line)
{
	return "ok\nran " + line + '\n';
}
} // namespace


TEST_CASE("Console socket: a line is answered and the connection closed, in as many frames as it takes")
{
	const Test::Scratch scratch{"console-socket-tests"};
	const std::filesystem::path path = scratch.Path("console.sock");
	App::ConsoleSocket console{path};
	CHECK(
	    (std::filesystem::status(path).permissions() & std::filesystem::perms::all) ==
	    (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));

	const Core::UniqueDescriptor slow = Connect(path);
	const Core::UniqueDescriptor quick = Connect(path);
	Send(slow, "log re");
	Send(quick, "help\n");
	console.Serve(Echo);
	CHECK(Answered(quick) == "ok\nran help\n");
	Send(slow, "nder\n");
	console.Serve(Echo);
	CHECK(Answered(slow) == "ok\nran log render\n");

	// More than a socket holds at once goes as it is read, and no frame waits for it.
	const std::string much(4'000'000, 'x');
	const Core::UniqueDescriptor reader = Connect(path);
	Send(reader, "much\n");
	console.Serve([&much](const std::string &) { return much; });
	std::string got;
	std::array<char, 65536> bytes{};
	for (ssize_t count = 0; (count = read(reader.Get(), bytes.data(), bytes.size())) > 0;)
	{
		got.append(bytes.data(), static_cast<std::size_t>(count));
		console.Serve(Echo);
	}
	CHECK(got == much);

	// One that goes before its line ends, or before it is answered, runs nothing and stops nothing.
	int ran = 0;
	const auto counted = [&ran](const std::string &line)
	{
		++ran;
		return line;
	};
	Send(Connect(path), "qu");
	console.Serve(counted);
	CHECK(ran == 0);
	Send(Connect(path), "gone\n");
	console.Serve(counted);
	CHECK(ran == 1);

	const Core::UniqueDescriptor endless = Connect(path);
	Send(endless, std::string(5000, 'x'));
	console.Serve(counted);
	CHECK(Answered(endless).starts_with("error\n"));
	CHECK(ran == 1);
}


TEST_CASE("Console socket: another user's line is not run, and nothing is said to them")
{
	const Test::Scratch scratch{"console-socket-tests"};
	const std::filesystem::path path = scratch.Path("console.sock");

	// The kernel says who connects, so the test is another user by the socket's being another's.
	App::ConsoleSocket console{path, geteuid() + 1};
	const Core::UniqueDescriptor other = Connect(path);
	Send(other, "quit\n");
	bool ran = false;
	console.Serve(
	    [&ran](const std::string &line)
	    {
		    ran = true;
		    return line;
	    });
	CHECK_FALSE(ran);
	CHECK(Answered(other).empty());
}


TEST_CASE(
    "Console socket: a run that is gone leaves its place, and one that listens or a file keeps it")
{
	const Test::Scratch scratch{"console-socket-tests"};
	const std::filesystem::path path = scratch.Path("console.sock");
	{
		const App::ConsoleSocket first{path};
		CHECK_THROWS_WITH_AS(
		    App::ConsoleSocket{path}, doctest::Contains("another run listens there"),
		    std::runtime_error);
		std::filesystem::rename(path, scratch.Path("left.sock"));
	}

	// Its end unlinked its path, so the one moved aside is as a crash leaves it.
	CHECK_NOTHROW(App::ConsoleSocket{scratch.Path("left.sock")});
	CHECK_FALSE(std::filesystem::exists(scratch.Path("left.sock")));

	scratch.Put("notes.txt", "kept");
	CHECK_THROWS_WITH_AS(
	    App::ConsoleSocket{scratch.Path("notes.txt")}, doctest::Contains("no socket"),
	    std::runtime_error);
	CHECK(std::filesystem::exists(scratch.Path("notes.txt")));
	CHECK_THROWS_WITH_AS(
	    App::ConsoleSocket{scratch.Path(std::string(120, 'x'))}, doctest::Contains("path is under"),
	    std::runtime_error);
}

#endif
