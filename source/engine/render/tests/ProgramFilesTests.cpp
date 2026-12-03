#include "vulkan/ProgramFiles.h"

#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
// A SPIR-V header and one entry point, "main", for the execution model (0 vertex, 4 fragment),
// padded with OpNops so two versions of a file differ in size as well as time.
std::vector<std::uint32_t> Module(std::uint32_t executionModel, int nops = 0)
{
	std::vector<std::uint32_t> words{0x07230203, 0x00010000, 0, 2, 0};
	words.insert(words.end(), {(5u << 16) | 15u, executionModel, 1, 0x6e69616d, 0});
	words.insert(words.end(), static_cast<std::size_t>(nops), 1u << 16);
	return words;
}


// An engine stage as the build wrote it (assets/shaders).
std::vector<std::byte> ReadEngineShader(const char *name)
{
	std::ifstream file{
	    std::filesystem::path{JETTISON_ENGINE_ASSET_DIR} / "shaders" / name, std::ios::binary};
	const std::vector<char> bytes{std::istreambuf_iterator<char>{file}, {}};
	std::vector<std::byte> code(bytes.size());
	std::memcpy(code.data(), bytes.data(), bytes.size());
	return code;
}


// Whether a module's functions whose debug names begin with the name given, or any function they call,
// take a derivative: an implicit level's sample (OpImageSample*ImplicitLod, OpImageSparseSample*
// ImplicitLod) or query (OpImageQueryLod), or OpDPdx to OpFwidthCoarse. None when no function has the
// name.
std::optional<bool> TakesDerivatives(const std::vector<std::byte> &code, std::string_view name)
{
	std::vector<std::uint32_t> words(code.size() / sizeof(std::uint32_t));
	std::memcpy(words.data(), code.data(), words.size() * sizeof(std::uint32_t));
	std::set<std::uint32_t> named;
	std::map<std::uint32_t, std::pair<std::size_t, std::size_t>> bodies;
	std::uint32_t function = 0;
	for (std::size_t index = 5; index < words.size(); index += words[index] >> 16)
	{
		const std::uint32_t opcode = words[index] & 0xffff;
		const std::string_view text{
		    reinterpret_cast<const char *>(words.data() + index + 2),
		    ((words[index] >> 16) - 2) * sizeof(std::uint32_t)};
		if (opcode == 5 && text.starts_with(name))
			named.insert(words[index + 1]);
		else if (opcode == 54)
			bodies[function = words[index + 2]].first = index;
		else if (opcode == 56)
			bodies[function].second = index;
	}
	if (named.empty())
		return std::nullopt;
	const std::set<std::uint32_t> derivatives{87,  89,  91,  93,  105, 207, 208, 209,
	                                          210, 211, 212, 213, 214, 215, 305, 307};
	std::set<std::uint32_t> seen;
	std::vector<std::uint32_t> pending(named.begin(), named.end());
	while (!pending.empty())
	{
		const std::uint32_t id = pending.back();
		pending.pop_back();
		if (!seen.insert(id).second)
			continue;
		const auto [begin, end] = bodies.at(id);
		for (std::size_t index = begin; index < end; index += words[index] >> 16)
		{
			const std::uint32_t opcode = words[index] & 0xffff;
			if (derivatives.contains(opcode))
				return true;
			if (opcode == 57)
				pending.push_back(words[index + 3]);
		}
	}
	return false;
}


// A module without its debug instructions, as spirv-opt --strip-debug leaves it: OpSourceContinued
// to OpLine (2 to 8), OpNoLine (317) and OpModuleProcessed (330).
std::vector<std::byte> StripDebug(const std::vector<std::byte> &code)
{
	std::vector<std::uint32_t> words(code.size() / sizeof(std::uint32_t));
	std::memcpy(words.data(), code.data(), words.size() * sizeof(std::uint32_t));
	std::vector<std::uint32_t> kept(words.data(), words.data() + 5);
	for (std::size_t index = 5; index < words.size();)
	{
		const std::uint32_t count = words[index] >> 16;
		const std::uint32_t opcode = words[index] & 0xffff;
		const bool debug = (opcode >= 2 && opcode <= 8) || opcode == 317 || opcode == 330;
		if (!debug)
			kept.insert(kept.end(), words.data() + index, words.data() + index + count);
		index += count;
	}
	std::vector<std::byte> stripped(kept.size() * sizeof(std::uint32_t));
	std::memcpy(stripped.data(), kept.data(), stripped.size());
	return stripped;
}


struct Scratch
{
	Scratch()
	{
		std::filesystem::remove_all(root);
		std::filesystem::create_directories(root / "base" / "shaders");
		std::filesystem::create_directories(root / "mod" / "shaders");
		files.AddMount({"base", root / "base", false});
		files.AddMount({"mod", root / "mod", false});
	}


	~Scratch()
	{
		std::filesystem::remove_all(root);
	}


	Scratch(const Scratch &) = delete;


	Scratch &operator=(const Scratch &) = delete;


	void Put(const std::string &mount, const std::string &name, const std::vector<std::uint32_t> &words)
	{
		std::ofstream file{root / mount / "shaders" / name, std::ios::binary | std::ios::trunc};
		file.write(
		    reinterpret_cast<const char *>(words.data()),
		    static_cast<std::streamsize>(words.size() * sizeof(std::uint32_t)));
	}


	const std::filesystem::path root = std::filesystem::temp_directory_path() /
	                                   ("jettison-program-files-" + std::to_string(::getpid()));
	Vfs::FileSystem files;
};


std::string ErrorOf(ProgramFiles &programs, const std::string &program, ShaderStage stage)
{
	try
	{
		programs.Read(program, stage);
	}
	catch (const std::runtime_error &error)
	{
		return error.what();
	}
	return {};
}
} // namespace


TEST_CASE("Program files: a changed file names its program alone, once")
{
	Scratch scratch;
	scratch.Put("base", "lamp.vert.spv", Module(0));
	scratch.Put("base", "lamp.frag.spv", Module(4));
	scratch.Put("base", "hull.vert.spv", Module(0));
	scratch.Put("base", "hull.frag.spv", Module(4));
	ProgramFiles programs{scratch.files};
	CHECK(programs.Read("lamp", ShaderStage::Vertex).size() == 40);
	programs.Read("lamp", ShaderStage::Fragment);
	programs.Read("hull", ShaderStage::Vertex);
	programs.Read("hull", ShaderStage::Fragment);
	CHECK(programs.TakeChanged().empty());

	scratch.Put("base", "lamp.frag.spv", Module(4, 1));
	CHECK(programs.TakeChanged().empty());
	const auto changed = programs.TakeChanged();
	REQUIRE(changed.size() == 1);
	CHECK(changed.at("lamp") == "shaders/lamp.frag.spv");
	CHECK(programs.TakeChanged().empty());

	// A mod's file over the base's is a change, and so is its going.
	scratch.Put("mod", "hull.vert.spv", Module(0));
	CHECK(programs.TakeChanged().empty());
	CHECK(programs.TakeChanged().count("hull") == 1);
	std::filesystem::remove(scratch.root / "mod" / "shaders" / "hull.vert.spv");
	CHECK(programs.TakeChanged().empty());
	CHECK(programs.TakeChanged().count("hull") == 1);
	CHECK(programs.TakeChanged().empty());
}


TEST_CASE("Program files: a descriptor is recorded as read, and given once it has settled")
{
	Scratch scratch;
	const auto put = [&](const std::string &mount, const std::string &text)
	{ std::ofstream{scratch.root / mount / "shaders" / "lamp.program.yaml", std::ios::trunc} << text; };
	put("base", "version: 1\n");
	ProgramFiles descriptors{scratch.files};
	CHECK(descriptors.ReadDescriptor("lamp").size() == 11);
	CHECK(descriptors.TakeChanged().empty());

	put("base", "version: 1\nparameters: []\n");
	CHECK(descriptors.TakeChanged().empty());
	CHECK(descriptors.TakeChanged().at("lamp") == ProgramDescriptorPath("lamp"));
	CHECK(descriptors.TakeChanged().empty());

	// A mod's descriptor over the base's counts, and a missing one is refused, once.
	put("mod", "version: 1\n");
	CHECK(descriptors.TakeChanged().empty());
	CHECK(descriptors.TakeChanged().count("lamp") == 1);
	CHECK_THROWS_AS(descriptors.ReadDescriptor("hull"), std::runtime_error);
	CHECK(descriptors.TakeChanged().empty());
}


TEST_CASE("Program files: a file is given only once it has settled")
{
	Scratch scratch;
	scratch.Put("base", "lamp.vert.spv", Module(0));
	ProgramFiles programs{scratch.files};
	programs.Read("lamp", ShaderStage::Vertex);

	// Being written: a new size at every look is never given.
	for (int nops = 1; nops <= 4; ++nops)
	{
		scratch.Put("base", "lamp.vert.spv", Module(0, nops));
		CHECK(programs.TakeChanged().empty());
	}

	// Seen the same at the next look, it is.
	CHECK(programs.TakeChanged().count("lamp") == 1);
	CHECK(programs.TakeChanged().empty());
}


TEST_CASE("Program files: a file that is not SPIR-V for its stage is refused, naming it, once")
{
	Scratch scratch;
	scratch.Put("base", "lamp.vert.spv", Module(0));
	scratch.Put("base", "lamp.frag.spv", Module(4));
	ProgramFiles programs{scratch.files};
	programs.Read("lamp", ShaderStage::Fragment);

	CHECK(
	    ErrorOf(programs, "lamp", ShaderStage::Compute)
	        .find("failed to open file: shaders/lamp.comp.spv") != std::string::npos);
	CHECK(ErrorOf(programs, "lamp", ShaderStage::Vertex).empty());

	// A fragment stage where the vertex stage should be has no entry point for it.
	scratch.Put("base", "lamp.vert.spv", Module(4, 1));
	CHECK(
	    ErrorOf(programs, "lamp", ShaderStage::Vertex) ==
	    "shader module 'shaders/lamp.vert.spv' has no entry point 'main' for its stage");

	// Not SPIR-V at all, and SPIR-V cut short in an instruction.
	scratch.Put("base", "lamp.frag.spv", {1, 2, 3, 4, 5, 6});
	CHECK(
	    ErrorOf(programs, "lamp", ShaderStage::Fragment) ==
	    "shader module 'shaders/lamp.frag.spv' is not SPIR-V");
	std::vector<std::uint32_t> cut = Module(4);
	cut.pop_back();
	scratch.Put("base", "lamp.frag.spv", cut);
	CHECK(ErrorOf(programs, "lamp", ShaderStage::Fragment).find("is not SPIR-V") != std::string::npos);

	// What was refused is what the next look compares with, so it is not tried again until it
	// changes, and a fixed file is.
	CHECK(programs.TakeChanged().empty());
	scratch.Put("base", "lamp.frag.spv", Module(4, 2));
	CHECK(programs.TakeChanged().empty());
	CHECK(programs.TakeChanged().count("lamp") == 1);
	CHECK(ErrorOf(programs, "lamp", ShaderStage::Fragment).empty());
}


TEST_CASE("Program files: a stage declares the material anisotropy by its id and type alone")
{
	// A module of one specialisation constant at an id, of a 32-bit float (22) or int (21), unnamed.
	const auto constant = [](std::uint32_t id, std::uint32_t typeOpcode)
	{
		std::vector<std::uint32_t> words = Module(4);
		words.insert(words.end(), {(4u << 16) | 71u, 10, 1, id});
		if (typeOpcode == 22)
			words.insert(words.end(), {(3u << 16) | 22u, 2, 32});
		else
			words.insert(words.end(), {(4u << 16) | 21u, 2, 32, 1});
		words.insert(words.end(), {(4u << 16) | 50u, 2, 10, 7});
		std::vector<std::byte> code(words.size() * sizeof(std::uint32_t));
		std::memcpy(code.data(), words.data(), code.size());
		return code;
	};
	CHECK(DeclaresFloatConstant(constant(1, 22), 1));

	// A game's own constant at the id, an int, or a float at another id.
	CHECK_FALSE(DeclaresFloatConstant(constant(1, 21), 1));
	CHECK_FALSE(DeclaresFloatConstant(constant(2, 22), 1));
	std::vector<std::byte> cut = constant(1, 22);
	cut.resize(cut.size() - sizeof(std::uint32_t));
	CHECK_FALSE(DeclaresFloatConstant(cut, 1));

	// The engine's: planet's fragment stage reads it, with its debug names or stripped of them as an
	// optimiser strips them (glslc -O, spirv-opt --strip-debug); the debug lines' does not.
	const std::vector<std::byte> planet = ReadEngineShader("planet.frag.spv");
	const std::vector<std::byte> stripped = StripDebug(planet);
	const std::string_view name = "kMaterialAnisotropy";
	const auto names = [&](const std::vector<std::byte> &code)
	{
		const std::string_view text{reinterpret_cast<const char *>(code.data()), code.size()};
		return text.find(name) != std::string_view::npos;
	};
	REQUIRE(names(planet));
	REQUIRE_FALSE(names(stripped));
	CHECK(DeclaresFloatConstant(planet, 1));
	CHECK(DeclaresFloatConstant(stripped, 1));
	CHECK_FALSE(DeclaresFloatConstant(ReadEngineShader("debug_line.frag.spv"), 1));
}


TEST_CASE("Program files: mesh's lighting takes no derivatives, so a pixel may skip it on its own")
{
	// mesh.frag skips ShadeSurfaceSunlit where a surface only darkens, which varies by pixel, and
	// Vulkan leaves derivatives undefined where a quad's pixels part.
	const std::vector<std::byte> mesh = ReadEngineShader("mesh.frag.spv");
	const std::optional<bool> lighting = TakesDerivatives(mesh, "ShadeSurfaceSunlit(");
	REQUIRE(lighting.has_value());
	CHECK_FALSE(*lighting);

	// The check finds one where there is: a material texture's sample at the device's level.
	CHECK(TakesDerivatives(mesh, "MaterialTexture(") == true);
}
