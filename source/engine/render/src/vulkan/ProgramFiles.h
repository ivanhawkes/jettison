#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/vfs/FileSystem.h>

namespace Jettison::Render
{
enum class ShaderStage
{
	Vertex,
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

// Whether a stage's SPIR-V declares a 32-bit float specialisation constant of this id and name, as
// the engine's own includes declare the constants its pipelines set: a stage that declares the id
// otherwise is a game's own, and keeps its default. False for a module that is not whole SPIR-V.
bool DeclaresFloatConstant(std::span<const std::byte> code, std::uint32_t id, std::string_view name);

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

	// Whether some mount has the stage's file: a program has a meshlet variant only where its mesh
	// stage was built.
	bool Has(const std::string &program, ShaderStage stage) const;

	// The programs one of whose files has changed since it was read, or that another mount's file
	// now shadows or no longer does, by name, each with a file that changed. A change is given once
	// it has settled: the call before saw the file as it is now, so a file being written (glslc
	// writes in place) is never read half done, and one that keeps changing waits. Each change is
	// given once: what the files are now is what the next call compares with. Called once a poll.
	std::map<std::string, std::string> TakeChanged();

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
