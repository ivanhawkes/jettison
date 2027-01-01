#include "vulkan/ProgramFiles.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace Jettison::Render
{
namespace
{
// SPIR-V's own numbers (the SPIR-V specification, "Physical Layout" and "OpEntryPoint").
constexpr std::uint32_t kSpirvMagic = 0x07230203;
constexpr std::size_t kSpirvHeaderWords = 5;
constexpr std::uint32_t kOpEntryPoint = 15;
constexpr std::uint32_t kOpcodeMask = 0xffff;
constexpr unsigned kWordCountShift = 16;
constexpr std::uint32_t kExecutionModelVertex = 0;
constexpr std::uint32_t kExecutionModelGeometry = 3;
constexpr std::uint32_t kExecutionModelFragment = 4;
constexpr std::uint32_t kExecutionModelGlCompute = 5;
constexpr std::uint32_t kExecutionModelTaskExt = 5364;
constexpr std::uint32_t kExecutionModelMeshExt = 5365;

// An entry point's operands before its name: the execution model and the function's id.
constexpr std::size_t kEntryPointNameWord = 3;

// The instructions and decoration a specialisation constant is declared by, with their word counts:
// OpDecorate's id, decoration and SpecId, OpTypeInt's result, width and signedness, and
// OpSpecConstant's type, result and one word of value.
constexpr std::uint32_t kOpTypeInt = 21;
constexpr std::uint32_t kOpSpecConstant = 50;
constexpr std::uint32_t kOpDecorate = 71;
constexpr std::uint32_t kDecorationSpecId = 1;
constexpr std::uint32_t kDecorateSpecIdWords = 4;
constexpr std::uint32_t kTypeIntWords = 4;
constexpr std::uint32_t kSpecConstantWords = 4;
constexpr std::uint32_t kUintBits = 32;

// The name the pipelines give every stage (PipelineCache's pName); compared with its terminator.
constexpr char kEntryPoint[] = "main";


std::uint32_t ExecutionModel(ShaderStage stage)
{
	switch (stage)
	{
		case ShaderStage::Vertex: return kExecutionModelVertex;
		case ShaderStage::Geometry: return kExecutionModelGeometry;
		case ShaderStage::Fragment: return kExecutionModelFragment;
		case ShaderStage::Compute: return kExecutionModelGlCompute;
		case ShaderStage::Task: return kExecutionModelTaskExt;
		case ShaderStage::Mesh: return kExecutionModelMeshExt;
	}
	return kExecutionModelVertex;
}


// Walks every instruction, so a file cut short in an instruction is refused before a driver reads
// past its end; a driver is given only a module whose words are whole and which has the stage's
// entry point. More than that is spirv-val's, which the engine does not carry.
void CheckSpirv(std::span<const std::byte> code, ShaderStage stage, const std::string &path)
{
	const std::size_t words = code.size() / sizeof(std::uint32_t);
	const auto word = [&](std::size_t index)
	{
		std::uint32_t value = 0;
		std::memcpy(&value, code.data() + index * sizeof(std::uint32_t), sizeof(value));
		return value;
	};
	if (code.size() % sizeof(std::uint32_t) != 0 || words < kSpirvHeaderWords || word(0) != kSpirvMagic)
		throw std::runtime_error("shader module '" + path + "' is not SPIR-V");
	bool found = false;
	for (std::size_t index = kSpirvHeaderWords; index < words;)
	{
		const std::uint32_t count = word(index) >> kWordCountShift;
		if (count == 0 || index + count > words)
			throw std::runtime_error(
			    "shader module '" + path + "' is not SPIR-V: an instruction is cut short");
		const std::size_t nameBytes =
		    count > kEntryPointNameWord ? (count - kEntryPointNameWord) * sizeof(std::uint32_t) : 0;
		if ((word(index) & kOpcodeMask) == kOpEntryPoint && nameBytes >= sizeof(kEntryPoint) &&
		    word(index + 1) == ExecutionModel(stage) &&
		    std::memcmp(
		        code.data() + (index + kEntryPointNameWord) * sizeof(std::uint32_t), kEntryPoint,
		        sizeof(kEntryPoint)) == 0)
			found = true;
		index += count;
	}
	if (!found)
		throw std::runtime_error(
		    "shader module '" + path + "' has no entry point 'main' for its stage");
}
} // namespace


std::optional<std::uint32_t> UintConstant(std::span<const std::byte> code, std::uint32_t id)
{
	const std::size_t words = code.size() / sizeof(std::uint32_t);
	const auto word = [&](std::size_t index)
	{
		std::uint32_t value = 0;
		std::memcpy(&value, code.data() + index * sizeof(std::uint32_t), sizeof(value));
		return value;
	};
	if (code.size() % sizeof(std::uint32_t) != 0 || words < kSpirvHeaderWords || word(0) != kSpirvMagic)
		return std::nullopt;
	std::vector<std::uint32_t> decorated;
	std::vector<std::uint32_t> uints;
	// Each OpSpecConstant's type, result and default.
	std::vector<std::array<std::uint32_t, 3>> constants;
	for (std::size_t index = kSpirvHeaderWords; index < words;)
	{
		const std::uint32_t count = word(index) >> kWordCountShift;
		if (count == 0 || index + count > words)
			return std::nullopt;
		const std::uint32_t opcode = word(index) & kOpcodeMask;
		if (opcode == kOpDecorate && count == kDecorateSpecIdWords &&
		    word(index + 2) == kDecorationSpecId && word(index + 3) == id)
			decorated.push_back(word(index + 1));
		else if (
		    opcode == kOpTypeInt && count == kTypeIntWords && word(index + 2) == kUintBits &&
		    word(index + 3) == 0)
			uints.push_back(word(index + 1));
		else if (opcode == kOpSpecConstant && count == kSpecConstantWords)
			constants.push_back({word(index + 1), word(index + 2), word(index + 3)});
		index += count;
	}
	for (const auto &[type, result, value] : constants)
		if (std::ranges::find(uints, type) != uints.end() &&
		    std::ranges::find(decorated, result) != decorated.end())
			return value;
	return std::nullopt;
}


std::string ProgramFilePath(const std::string &program, ShaderStage stage)
{
	switch (stage)
	{
		case ShaderStage::Vertex: return "shaders/" + program + ".vert.spv";
		case ShaderStage::Geometry: return "shaders/" + program + ".geom.spv";
		case ShaderStage::Fragment: return "shaders/" + program + ".frag.spv";
		case ShaderStage::Compute: return "shaders/" + program + ".comp.spv";
		case ShaderStage::Task: return "shaders/" + program + ".task.spv";
		case ShaderStage::Mesh: return "shaders/" + program + ".mesh.spv";
	}
	return "shaders/" + program + ".vert.spv";
}


std::string ProgramDescriptorPath(const std::string &program)
{
	return "shaders/" + program + ".program.yaml";
}


ProgramFiles::ProgramFiles(const Vfs::FileSystem &assets) : m_assets{assets}
{
}


std::vector<std::byte> ProgramFiles::Read(const std::string &program, ShaderStage stage)
{
	const std::string path = ProgramFilePath(program, stage);
	std::vector<std::byte> code = Record(program, path);
	CheckSpirv(code, stage, path);
	return code;
}


std::vector<std::byte> ProgramFiles::ReadDescriptor(const std::string &program)
{
	return Record(program, ProgramDescriptorPath(program));
}


std::optional<Vfs::FileInfo> ProgramFiles::Locate(const std::string &program, const std::string &path)
{
	File &file = m_files[path];
	file = {};
	file.program = program;
	file.info = m_assets.Find(path);
	return file.info;
}


std::optional<Vfs::FileInfo> ProgramFiles::Recorded(const std::string &path) const
{
	const auto found = m_files.find(path);
	return found == m_files.end() ? std::nullopt : found->second.info;
}


std::vector<std::byte> ProgramFiles::Record(const std::string &program, const std::string &path)
{
	// Recorded before it is read: a file written between the two is newer than what was recorded,
	// and is read again on the next look.
	Locate(program, path);

	// The words "failed to open file" are what the render test's start-up check reads for: a run
	// with no shaders has to stop here, before a frame, and say which file it wanted.
	auto code = m_assets.Read(path);
	if (!code)
		throw std::runtime_error("failed to open file: " + path + " (no asset mount has it)");
	return std::move(*code);
}


bool ProgramFiles::Has(const std::string &program, ShaderStage stage) const
{
	return m_assets.Find(ProgramFilePath(program, stage)).has_value();
}


std::map<std::string, std::vector<std::string>> ProgramFiles::TakeChanged()
{
	// A rebuild writes several files: while any is still being written, a program given now could read
	// a sibling stage half done, or the task stage every meshlet program shares, so none is.
	bool writing = false;
	for (auto &[path, file] : m_files)
	{
		const std::optional<Vfs::FileInfo> info = m_assets.Find(path);
		if (info == file.info)
			file.changing = false;
		else if (!file.changing || info != file.seen)
		{
			file.changing = true;
			file.seen = info;
			writing = true;
		}
	}
	std::map<std::string, std::vector<std::string>> changed;
	if (writing)
		return changed;
	for (auto &[path, file] : m_files)
		if (file.changing)
		{
			file.changing = false;
			file.info = file.seen;
			changed[file.program].push_back(path);
		}
	return changed;
}
} // namespace Jettison::Render