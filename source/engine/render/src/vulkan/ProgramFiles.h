#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <jettison/vfs/FileSystem.h>

namespace Jettison::Render
{
enum class ShaderStage
{
	Vertex,

	// The views of cost's alone.
	Geometry,
	Fragment,
	Compute,

	// The meshlet programs' (VertexLayout::Meshlets).
	Task,
	Mesh,
};

// shaders/<program>.<stage>.spv, the stage's file of a program in the asset tree.
std::string ProgramFilePath(const std::string &program, ShaderStage stage);

// shaders/<program>.program.yaml, the program's descriptor.
std::string ProgramDescriptorPath(const std::string &program);

// The default of a 32-bit unsigned int specialisation constant of this id a stage's SPIR-V declares,
// by its SpecId and type alone, as an optimiser may strip the debug names (OpName); nothing where it
// declares none or is not whole SPIR-V.
std::optional<std::uint32_t> UintConstant(std::span<const std::byte> code, std::uint32_t id);

// The files a program is made from, read through the asset tree, and each as it was when it was read,
// so a file changed on the disk names the program to make again: the SPIR-V its pipelines are built
// from (PipelineCache::ReloadChanged) or its descriptor (MaterialCache::ReloadChangedPrograms), each
// kept in a ProgramFiles of its own, so TakeChanged gives one kind alone. Main thread only.
class ProgramFiles
{
  public:
	explicit ProgramFiles(const Vfs::FileSystem &assets);

	// The stage's file (ProgramFilePath), checked to be SPIR-V with an entry point "main" for the
	// stage. Throws naming the file when no mount has it or it is not; either way the file is recorded
	// as it was, so a broken one is not tried again until it changes.
	std::vector<std::byte> Read(const std::string &program, ShaderStage stage);

	// The program's descriptor (ProgramDescriptorPath), its text for ReadProgram, recorded as the
	// SPIR-V is. Throws naming the file when no mount has it, and then it too is not tried again until
	// it changes; whether the text is a program is the reader's to say.
	std::vector<std::byte> ReadDescriptor(const std::string &program);

	// The file at the path, recorded as one of the program's as Read records it, but not read: a file
	// whose mount alone is wanted, a change to which makes the program again. Nothing where no mount
	// has it.
	std::optional<Vfs::FileInfo> Locate(const std::string &program, const std::string &path);

	// The file at the path as it was when it was last read or located; nothing where no mount had it,
	// or it has not been.
	std::optional<Vfs::FileInfo> Recorded(const std::string &path) const;

	// Whether some mount has the stage's file: a program has a meshlet variant only where its mesh
	// stage was built.
	bool Has(const std::string &program, ShaderStage stage) const;

	// The programs one of whose files has changed since it was read, or that another mount's file
	// now shadows or no longer does, by name, each with its files that changed. A change is given once
	// it has settled: the call before saw the file as it is now, so a file being written (glslc
	// writes in place) is never read half done, and one that keeps changing waits. Nothing is given
	// while any file is still changing, so a program's build reads none of its siblings, or the
	// meshlet programs' shared task stage, half written. Each change is
	// given once: what the files are now is what the next call compares with. Called once a poll.
	std::map<std::string, std::vector<std::string>> TakeChanged();

  private:
	// The file at the path as one of the program's, recorded before it is read.
	std::vector<std::byte> Record(const std::string &program, const std::string &path);

	struct File
	{
		std::string program;
		std::optional<Vfs::FileInfo> info;

		// What the last call saw where the file differed from info, waiting for a call to see it
		// again unchanged.
		bool changing{false};
		std::optional<Vfs::FileInfo> seen;
	};

	const Vfs::FileSystem &m_assets;
	std::map<std::string, File> m_files;
};
} // namespace Jettison::Render