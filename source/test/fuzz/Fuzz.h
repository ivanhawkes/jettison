#pragma once


#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

#include <jettison/core/Log.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

// What the fuzz targets share (docs/build-and-gates.md, "Fuzzing"). Each target is one format's
// loading path, the engine's own, given libFuzzer's input as a file of that format: it either refuses
// the input, by the exception its contract names, or reads it, and the sanitisers report anything
// else. Any other exception escapes, and libFuzzer reports it as a crash.
namespace Jettison::Fuzz
{
inline std::span<const std::byte> Bytes(const std::uint8_t *pData, std::size_t size)
{
	return std::as_bytes(std::span{pData, size});
}


// Whether the call refused its input by the exception its contract names, a Refusal; any other
// escapes to libFuzzer, which reports it.
template <typename Refusal, typename Call> bool Refuses(Call &&call)
{
	try
	{
		call();
		return false;
	}
	catch (const Refusal &)
	{
		return true;
	}
}


// Logging down to the reports of failed assertions: a refusal is the expected outcome for most
// inputs, and a line for each would be most of a run's time. From LLVMFuzzerInitialize.
inline void Quiet()
{
	Core::InitLogging(Core::Severity::Fatal);
}

// A directory of the process's own, mounted, for a loader that reads through the file system: an
// input is written into it as the file the loader reads.
class Scratch : public Test::Scratch
{
  public:
	explicit Scratch(const std::string &name) : Test::Scratch{"fuzz-" + name}
	{
		m_files.AddMount({"scratch", Directory(), false});
	}


	// The scratch mount alone; a target that needs another mounts its own file system.
	const Vfs::FileSystem &Files() const
	{
		return m_files;
	}

  private:
	Vfs::FileSystem m_files;
};
} // namespace Jettison::Fuzz
