#include "vulkan/ProgramFiles.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <utility>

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
constexpr std::uint32_t kExecutionModelFragment = 4;
constexpr std::uint32_t kExecutionModelGlCompute = 5;
constexpr std::uint32_t kExecutionModelTaskExt = 5364;
constexpr std::uint32_t kExecutionModelMeshExt = 5365;

// An entry point's operands before its name: the execution model and the function's id.
constexpr std::size_t kEntryPointNameWord = 3;

// The instructions and decoration a specialisation constant is declared by, with their word counts:
// OpName's id before its string, OpDecorate's id, decoration and SpecId, OpTypeFloat's result and
// width, and OpSpecConstant's type, result and one word of value.
constexpr std::uint32_t kOpName = 5;
constexpr std::uint32_t kOpTypeFloat = 22;
constexpr std::uint32_t kOpSpecConstant = 50;
constexpr std::uint32_t kOpDecorate = 71;
constexpr std::uint32_t kDecorationSpecId = 1;
constexpr std::size_t kNameStringWord = 2;
constexpr std::uint32_t kDecorateSpecIdWords = 4;
constexpr std::uint32_t kTypeFloatWords = 3;
constexpr std::uint32_t kSpecConstantWords = 4;
constexpr std::uint32_t kFloatBits = 32;

// The name the pipelines give every stage (PipelineCache's pName); compared with its terminator.
constexpr char kEntryPoint[] = "main";


std::uint32_t ExecutionModel(ShaderStage stage)
{
	switch (stage)
	{
		case ShaderStage::Vertex: return kExecutionModelVertex;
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


bool DeclaresFloatConstant(std::span<const std::byte> code, std::uint32_t id, std::string_view name)
{
	const std::size_t words = code.size() / sizeof(std::uint32_t);
	const auto word = [&](std::size_t index)
	{
		std::uint32_t value = 0;
		std::memcpy(&value, code.data() + index * sizeof(std::uint32_t), sizeof(value));
		return value;
	};
	if (code.size() % sizeof(std::uint32_t) != 0 || words < kSpirvHeaderWords || word(0) != kSpirvMagic)
		return false;
	std::vector<std::uint32_t> named;
	std::vector<std::uint32_t> decorated;
	std::vector<std::uint32_t> floats;
	std::vector<std::pair<std::uint32_t, std::uint32_t>> constants;
	for (std::size_t index = kSpirvHeaderWords; index < words;)
	{
		const std::uint32_t count = word(index) >> kWordCountShift;
		if (count == 0 || index + count > words)
			return false;
		const std::uint32_t opcode = word(index) & kOpcodeMask;
		const std::size_t nameBytes =
		    count > kNameStringWord ? (count - kNameStringWord) * sizeof(std::uint32_t) : 0;
		const auto nameIs = [&]
		{
			const std::byte *pName = code.data() + (index + kNameStringWord) * sizeof(std::uint32_t);
			return std::memcmp(pName, name.data(), name.size()) == 0 &&
			       pName[name.size()] == std::byte{0};
		};
		if (opcode == kOpName && nameBytes > name.size() && nameIs())
			named.push_back(word(index + 1));
		else if (
		    opcode == kOpDecorate && count == kDecorateSpecIdWords &&
		    word(index + 2) == kDecorationSpecId && word(index + 3) == id)
			decorated.push_back(word(index + 1));
		else if (opcode == kOpTypeFloat && count >= kTypeFloatWords && word(index + 2) == kFloatBits)
			floats.push_back(word(index + 1));
		else if (opcode == kOpSpecConstant && count == kSpecConstantWords)
			constants.emplace_back(word(index + 2), word(index + 1));
		index += count;
	}
	const auto has = [](const std::vector<std::uint32_t> &ids, std::uint32_t found)
	{ return std::ranges::find(ids, found) != ids.end(); };
	return std::ranges::any_of(
	    constants,
	    [&](const std::pair<std::uint32_t, std::uint32_t> &constant)
	    {
		    return has(named, constant.first) && has(decorated, constant.first) &&
		           has(floats, constant.second);
	    });
}


std::string ProgramFilePath(const std::string &program, ShaderStage stage)
{
	switch (stage)
	{
		case ShaderStage::Vertex: return "shaders/" + program + ".vert.spv";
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


std::vector<std::byte> ProgramFiles::Record(const std::string &program, const std::string &path)
{
	// Recorded before it is read: a file written between the two is newer than what was recorded,
	// and is read again on the next look.
	File &file = m_files[path];
	file = {};
	file.program = program;
	file.info = m_assets.Find(path);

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


std::map<std::string, std::string> ProgramFiles::TakeChanged()
{
	std::map<std::string, std::string> changed;
	for (auto &[path, file] : m_files)
	{
		const std::optional<Vfs::FileInfo> info = m_assets.Find(path);
		if (info == file.info)
		{
			file.changing = false;
			continue;
		}
		if (!file.changing || info != file.seen)
		{
			file.changing = true;
			file.seen = info;
			continue;
		}
		file.changing = false;
		file.info = info;
		changed.try_emplace(file.program, path);
	}
	return changed;
}
} // namespace Jettison::Render
