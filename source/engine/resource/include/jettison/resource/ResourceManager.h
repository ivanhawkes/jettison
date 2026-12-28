#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <utility>

#include <jettison/core/Bytes.h>
#include <jettison/resource/ResourceHandle.h>

namespace Jettison::Jobs
{
class IoWorker;
}
namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Resource
{
// How a resource type is made from a file's bytes. Registered by the module that owns the type
// (models by render, documents by ui), so this module depends on none of them.
template <typename T> struct Loader
{
	// On the I/O worker: the file's bytes to a value. Throws for data it cannot use; the message
	// becomes the resource's error. Called from one thread at a time, but not the main one, so it
	// touches nothing the main thread owns.
	std::function<std::unique_ptr<T>(std::span<const std::byte> bytes, std::string_view virtualPath)>
	    decode;


	// On the main thread, optional: what has to happen there before the value is visible, such as
	// a GPU upload. Throws like decode.
	std::function<void(T &value, std::string_view virtualPath)> finish;

	// On the main thread, optional: the manager is done with a value that finish made ready,
	// because a reload replaced it or its last reference was released, and drops it after this
	// returns. For a value holding what a destructor must not free on the spot, such as a GPU image
	// a frame in flight may still read, which this hands to whatever frees it later. A value still
	// held when the manager is destroyed is dropped without it: release every handle first.
	// Must not throw.
	std::function<void(T &value)> retire;

	// False for a value that is only a step towards the types made from it (DerivedLoader): it is
	// dropped once they have it, so it holds no memory past their making, and TryGet gives null for
	// it. A type made from it that is asked for after that reads the file again for itself. It may have
	// no finish and no retire.
	bool keep{true};

	// On the I/O worker, in place of decode, which it is given instead: reads what it needs of the file
	// itself and makes the value, for a type that keeps most of a large file to read later by range
	// (Vfs::FileSystem::ReadRangeInMount), as a texture's finer levels are (docs/rendering.md,
	// "Streaming textures"). Null for a file in no mount; throws as decode does.
	std::function<std::unique_ptr<T>(const Vfs::FileSystem &files, std::string_view virtualPath)>
	    load{};

	// On the main thread, optional: whether there is room to finish the value now, asked under a limit
	// (ResourceManager::Update) before finish. False leaves it, and all that was read after it, to a
	// later Update.
	std::function<bool(const T &value)> fits{};
};

// How a resource type is made from another type's value of the same path rather than from the file,
// so one read and one decode serve several types: a model file's rig and its geometry, from its one
// parse. The source is read from its file (a Loader, not another DerivedLoader), and its loader has no
// finish and no retire, which would change its value as the worker reads it. The types made from
// a source when its read starts are made by the same job, from what it read, and those asked for
// while it is in flight once it lands. A reload of the source makes them all again; a source that
// fails fails them, with its error.
template <typename T, typename Source> struct DerivedLoader
{
	static_assert(!std::is_same_v<T, Source>, "a type cannot be made from itself");

	// On the I/O worker, as Loader::decode: the source's value to this type's.
	std::function<std::unique_ptr<T>(const Source &source, std::string_view virtualPath)> derive;

	// As Loader's.
	std::function<void(T &value, std::string_view virtualPath)> finish;

	std::function<void(T &value)> retire;
};

enum class Status : std::uint8_t
{
	// A null or stale handle.
	Invalid,
	Loading,
	Ready,
	// The file is missing, or decode or finish threw: ErrorOf says which. A hot reload retries it.
	Failed,
};

struct ResourceOptions
{
	// Development builds (no NDEBUG) reload a resource whose file changed, polled from Update().
#ifdef NDEBUG
	bool hotReload{false};
#else
	bool hotReload{true};
#endif
	std::chrono::milliseconds pollInterval{500};

	// Update() returns with no first load in flight, those a finish asks for included, so the frame a
	// load ends on is set by the frame count and not by how fast the worker ran: for a run whose
	// frames must be the same every time (AppArguments::frameStep). It blocks the calling thread.
	bool settleLoads{false};
};

// Loads resources by virtual path through the VFS, on the I/O worker, reference-counted, with hot
// reload. Main thread only, apart from the loaders' decode.
//
// Each Load is paired with one Release. Loading a path already loaded for the same type returns
// the same handle and counts one more reference; the last Release destroys the value and frees
// the slot, which makes every handle to it stale. A handle is a plain value: copying one does not
// count a reference. An owner holds a Held (below), which pairs them for it.
//
// The file system and the worker outlive the manager. Work in flight when the manager goes still
// reads its file, and its result is dropped.
class ResourceManager
{
  public:
	ResourceManager(
	    const Vfs::FileSystem &fileSystem, Jobs::IoWorker &ioWorker, ResourceOptions options = {});

	~ResourceManager();

	ResourceManager(const ResourceManager &) = delete;

	ResourceManager &operator=(const ResourceManager &) = delete;

	// Throws std::logic_error for a loader with no decode, or a type registered twice.
	template <typename T> void RegisterLoader(Loader<T> loader)
	{
		// Checked here: the wrappers below are never empty, whatever they wrap.
		if (!loader.decode && !loader.load)
			ThrowNoDecode(typeid(T));
		DecodeRaw decode;
		if (loader.decode)
			decode = [decode = std::move(loader.decode)](
			             std::span<const std::byte> bytes,
			             std::string_view path) -> std::shared_ptr<void>
			{ return std::shared_ptr<T>{decode(bytes, path)}; };
		ReadDecodeRaw load;
		if (loader.load)
			load = [load = std::move(loader.load)](
			           const Vfs::FileSystem &files, std::string_view path) -> std::shared_ptr<void>
			{ return std::shared_ptr<T>{load(files, path)}; };
		FitsRaw fits;
		if (loader.fits)
			fits = [fits = std::move(loader.fits)](const void *value)
			{ return fits(*static_cast<const T *>(value)); };
		RegisterRaw(
		    typeid(T), {std::move(decode),
		                WrapFinish(std::move(loader.finish)),
		                WrapRetire(std::move(loader.retire)),
		                std::nullopt,
		                {},
		                loader.keep,
		                std::move(load),
		                std::move(fits)});
	}

	// A loader for a type read from its file's text, with no finish: read(text, virtualPath) makes the
	// value, and throws for text it cannot use. Throws as RegisterLoader does.
	template <typename T, typename Read> void RegisterTextLoader(Read read)
	{
		RegisterLoader(
		    Loader<T>{
		        [read = std::move(read)](std::span<const std::byte> bytes, std::string_view path)
		        { return std::make_unique<T>(read(Core::AsText(bytes), path)); },
		        {},
		        {}});
	}

	// Throws as the other: for a loader with no derive, or a type registered twice. The source's
	// loader may be registered after this one, but before the first Load of this type.
	template <typename T, typename Source> void RegisterLoader(DerivedLoader<T, Source> loader)
	{
		if (!loader.derive)
			ThrowNoDecode(typeid(T));
		RegisterRaw(
		    typeid(T),
		    {{},
		     WrapFinish(std::move(loader.finish)),
		     WrapRetire(std::move(loader.retire)),
		     typeid(Source),
		     [derive = std::move(loader.derive)](
		         const void *source, std::string_view path) -> std::shared_ptr<void>
		     { return std::shared_ptr<T>{derive(*static_cast<const Source *>(source), path)}; },
		     true,
		     {},
		     {}});
	}

	// Returns at once with a handle; the resource becomes available after a later Update().
	// Throws std::logic_error for a type with no loader (or a derived type whose source has none)
	// and std::invalid_argument for a path that is not a valid virtual path.
	template <typename T> ResourceHandle<T> Load(std::string_view virtualPath)
	{
		const RawHandle raw = LoadRaw(typeid(T), virtualPath);
		return {raw.index, raw.generation};
	}

	// The value, or null while it loads, after it failed, or for a stale handle. The pointer is
	// valid until the next Update(), which may swap in a reloaded value, or Release(). It, StatusOf
	// and RevisionOf only read, so several threads may call them at once while nothing else uses the
	// manager, as the renderer's and the scene's workers do.
	template <typename T> const T *TryGet(ResourceHandle<T> handle) const
	{
		return static_cast<const T *>(TryGetRaw(typeid(T), Raw(handle)));
	}

	template <typename T> Status StatusOf(ResourceHandle<T> handle) const
	{
		return StatusRaw(typeid(T), Raw(handle));
	}

	// Why the resource failed, or why its last reload did; empty if it has not failed.
	template <typename T> std::string_view ErrorOf(ResourceHandle<T> handle) const
	{
		return ErrorRaw(typeid(T), Raw(handle));
	}

	// Starts at 1 when the resource is first ready and goes up with each reload, so a cache built
	// from the value knows to rebuild. 0 before it is ready and for a stale handle.
	template <typename T> std::uint32_t RevisionOf(ResourceHandle<T> handle) const
	{
		return RevisionRaw(typeid(T), Raw(handle));
	}

	// Throws std::logic_error for a stale handle: a second Release of the last reference.
	template <typename T> void Release(ResourceHandle<T> handle)
	{
		ReleaseRaw(typeid(T), Raw(handle));
	}

	// Whether a mount has a file at the virtual path: for a file that may stand beside another or not,
	// as a model's control rigs do.
	bool Exists(std::string_view virtualPath) const;

	// The file system it loads through, for a file read in another way, as a scene's groups are, whose
	// layers are merged.
	const Vfs::FileSystem &Files() const;

	// Resources of every type that are loading for the first time: neither ready nor failed yet. A
	// reload in flight is not counted, since the resource still has its last value to show. What a
	// game waits on before a scene it changes to is shown.
	std::size_t Loading() const;

	// The worker it loads on, for other reads that complete on its Drain, as a model's meshlet pages
	// do (docs/rendering.md, "Streaming meshlets").
	Jobs::IoWorker &Worker() const;

	// Whether loads are settled (ResourceOptions::settleLoads), so that whatever else reads beside the
	// frame, as a scene's groups are, is to be waited for too.
	bool SettlesLoads() const;

	// Drains the worker, finishing the loads it completed, and with hot reload on checks for
	// changed files once per poll interval. Under a limit, loads are finished in the order they were
	// read until they have taken so long, or one does not fit (Loader::fits); at least one is, and the
	// rest wait for a later Update, still loading. Loads that are settled take no limit.
	void Update(std::chrono::nanoseconds limit = kNoLimit);

	static constexpr std::chrono::nanoseconds kNoLimit = std::chrono::nanoseconds::max();

	// Starts a reload of every resource whose file changed, was added or was removed since it was
	// read: a mod that shadows a base file counts. Update calls it; tests call it directly.
	void CheckForChanges();

	// How many times CheckForChanges has run: what a system that looks at files no handle holds, as
	// a model's control rigs beside it, looks again on, once per poll rather than once per frame.
	std::uint64_t ChangeChecks() const;

	// Starts a reload of every resource, changed or not: a developer's "reload everything", and
	// the render test's way through the reload path without writing to the asset tree.
	void ReloadAll();

  private:
	using RawHandle = Core::Handle<void>;
	using DecodeRaw =
	    std::function<std::shared_ptr<void>(std::span<const std::byte>, std::string_view)>;
	using FinishRaw = std::function<void(void *, std::string_view)>;
	using RetireRaw = std::function<void(void *)>;
	using FitsRaw = std::function<bool(const void *)>;
	using DeriveRaw = std::function<std::shared_ptr<void>(const void *, std::string_view)>;
	using ReadDecodeRaw =
	    std::function<std::shared_ptr<void>(const Vfs::FileSystem &, std::string_view)>;
	struct RawLoader
	{
		DecodeRaw decode;
		FinishRaw finish;
		RetireRaw retire;

		// Set for a DerivedLoader, which has a derive and no decode.
		std::optional<std::type_index> source;
		DeriveRaw derive;
		bool keep{true};

		// Set for a Loader with a load, which reads the file itself in place of decode.
		ReadDecodeRaw load{};
		FitsRaw fits{};
	};

	template <typename T> static FinishRaw WrapFinish(std::function<void(T &, std::string_view)> finish)
	{
		if (!finish)
			return {};
		return [finish = std::move(finish)](void *value, std::string_view path)
		{ finish(*static_cast<T *>(value), path); };
	}

	template <typename T> static RetireRaw WrapRetire(std::function<void(T &)> retire)
	{
		if (!retire)
			return {};
		return [retire = std::move(retire)](void *value) { retire(*static_cast<T *>(value)); };
	}

	template <typename T> static RawHandle Raw(ResourceHandle<T> handle)
	{
		return {handle.index, handle.generation};
	}

	[[noreturn]] static void ThrowNoDecode(std::type_index type);

	void RegisterRaw(std::type_index type, RawLoader loader);

	RawHandle LoadRaw(std::type_index type, std::string_view virtualPath);

	const void *TryGetRaw(std::type_index type, RawHandle handle) const;

	Status StatusRaw(std::type_index type, RawHandle handle) const;

	std::string_view ErrorRaw(std::type_index type, RawHandle handle) const;

	std::uint32_t RevisionRaw(std::type_index type, RawHandle handle) const;

	void ReleaseRaw(std::type_index type, RawHandle handle);

	struct State;

	// Shared so a completion can tell, through a weak pointer, that the manager has gone.
	std::shared_ptr<State> m_pState;
};

// A counted reference held: loaded as it is made, released when it goes or is assigned over, so an
// owner keeps no pairing of Load and Release of its own. Assigning a new one over an old loads the new
// before the old is let go. It goes before the manager does. The plain handle stays for a key or a
// component.
template <typename T> class Held
{
  public:
	Held() = default;

	Held(ResourceManager &manager, std::string_view virtualPath)
	    : m_pManager{&manager}, m_handle{manager.Load<T>(virtualPath)}
	{
	}

	Held(Held &&other) noexcept
	    : m_pManager{std::exchange(other.m_pManager, nullptr)},
	      m_handle{std::exchange(other.m_handle, {})}
	{
	}

	Held &operator=(Held &&other) noexcept
	{
		Held taken{std::move(other)};
		std::swap(m_pManager, taken.m_pManager);
		std::swap(m_handle, taken.m_handle);
		return *this;
	}

	~Held()
	{
		if (m_pManager != nullptr)
			m_pManager->Release(m_handle);
	}

	Held(const Held &) = delete;

	Held &operator=(const Held &) = delete;

	// Null when it holds none.
	ResourceHandle<T> Handle() const
	{
		return m_handle;
	}

  private:
	ResourceManager *m_pManager{nullptr};
	ResourceHandle<T> m_handle;
};
} // namespace Jettison::Resource
