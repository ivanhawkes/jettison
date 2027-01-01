#include "vulkan/ProgramFiles.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/geometry/Material.h>
#include <jettison/test/Scratch.h>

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
	return Core::ReadFile(std::filesystem::path{JETTISON_ENGINE_ASSET_DIR} / "shaders" / name);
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


struct Scratch : Test::Scratch
{
	Scratch() : Test::Scratch{"program-files"}
	{
		for (const char *mount : {"base", "mod"})
		{
			std::filesystem::create_directories(Path(mount) / "shaders");
			files.AddMount({mount, Path(mount), false});
		}
	}


	void Put(const std::string &mount, const std::string &name, const std::vector<std::uint32_t> &words)
	{
		Test::Scratch::Put(
		    std::filesystem::path{mount} / "shaders" / name, std::as_bytes(std::span{words}));
	}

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
	CHECK(changed.at("lamp") == std::vector<std::string>{"shaders/lamp.frag.spv"});
	CHECK(programs.TakeChanged().empty());

	// A mod's file over the base's is a change, and so is its going.
	scratch.Put("mod", "hull.vert.spv", Module(0));
	CHECK(programs.TakeChanged().empty());
	CHECK(programs.TakeChanged().count("hull") == 1);
	std::filesystem::remove(scratch.Directory() / "mod" / "shaders" / "hull.vert.spv");
	CHECK(programs.TakeChanged().empty());
	CHECK(programs.TakeChanged().count("hull") == 1);
	CHECK(programs.TakeChanged().empty());
}


TEST_CASE("Program files: a descriptor is recorded as read, and given once it has settled")
{
	Scratch scratch;
	const auto put = [&](const std::string &mount, const std::string &text)
	{
		std::ofstream{scratch.Directory() / mount / "shaders" / "lamp.program.yaml", std::ios::trunc}
		    << text;
	};
	put("base", "version: 1\n");
	ProgramFiles descriptors{scratch.files};
	CHECK(descriptors.ReadDescriptor("lamp").size() == 11);
	CHECK(descriptors.TakeChanged().empty());

	put("base", "version: 1\nparameters: []\n");
	CHECK(descriptors.TakeChanged().empty());
	CHECK(
	    descriptors.TakeChanged().at("lamp") ==
	    std::vector<std::string>{ProgramDescriptorPath("lamp")});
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


TEST_CASE("Program files: nothing is given while any file is still being written, a shared stage's too")
{
	Scratch scratch;
	scratch.Put("base", "lamp.vert.spv", Module(0));
	scratch.Put("base", "lamp.frag.spv", Module(4));
	scratch.Put("base", "meshlet.task.spv", Module(5364));
	ProgramFiles programs{scratch.files};
	programs.Read("lamp", ShaderStage::Vertex);
	programs.Read("lamp", ShaderStage::Fragment);
	programs.Read("meshlet", ShaderStage::Task);

	// The vertex stage settles as the fragment stage is first seen changing: the program waits for
	// both, so its build reads no sibling half written.
	scratch.Put("base", "lamp.vert.spv", Module(0, 1));
	CHECK(programs.TakeChanged().empty());
	scratch.Put("base", "lamp.frag.spv", Module(4, 1));
	CHECK(programs.TakeChanged().empty());
	CHECK(programs.TakeChanged().count("lamp") == 1);
	CHECK(programs.TakeChanged().empty());

	// The task stage every meshlet program shares, being written, holds another program's settled
	// change, as that program's meshlet variants read it; then both are given at once.
	scratch.Put("base", "lamp.frag.spv", Module(4, 2));
	CHECK(programs.TakeChanged().empty());
	scratch.Put("base", "meshlet.task.spv", Module(5364, 1));
	CHECK(programs.TakeChanged().empty());
	const auto changed = programs.TakeChanged();
	CHECK(changed.count("lamp") == 1);
	CHECK(changed.count("meshlet") == 1);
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


TEST_CASE("Program files: mesh's fragment stage declares the bit of its descriptor's masked variant")
{
	// Specialisation constant 2 (kAlphaTestVariantConstant), a uint: mesh.frag's default is the bit of
	// mesh.program.yaml's alphaTest, the one variant it masks; a signed int or none is no bit.
	const std::string text = Core::ReadTextFile(
	    std::filesystem::path{JETTISON_ENGINE_ASSET_DIR} / "shaders" / "mesh.program.yaml");
	const Geometry::ProgramDefinition program = Geometry::ReadProgram(text, "mesh.program.yaml");
	const auto masked = std::ranges::find(
	    program.variants, Geometry::ProgramBlend::Masked, &Geometry::ProgramVariant::blend);
	REQUIRE(masked != program.variants.end());
	CHECK(masked->name == "alphaTest");
	const auto bit = static_cast<std::uint32_t>(masked - program.variants.begin());
	CHECK(UintConstant(ReadEngineShader("mesh.frag.spv"), 2) == bit);
	CHECK_FALSE(UintConstant(ReadEngineShader("debug_line.frag.spv"), 2));
	std::vector<std::uint32_t> words = Module(4);
	words.insert(
	    words.end(),
	    {(4u << 16) | 71u, 10, 1, 2, (4u << 16) | 21u, 2, 32, 1, (4u << 16) | 50u, 2, 10, 9});
	std::vector<std::byte> signedConstant(words.size() * sizeof(std::uint32_t));
	std::memcpy(signedConstant.data(), words.data(), signedConstant.size());
	CHECK_FALSE(UintConstant(signedConstant, 2));
	words[words.size() - 5] = 0;
	std::memcpy(signedConstant.data(), words.data(), signedConstant.size());
	CHECK(UintConstant(signedConstant, 2) == 9u);
	CHECK_FALSE(UintConstant(signedConstant, 1));
	signedConstant.resize(signedConstant.size() - sizeof(std::uint32_t));
	CHECK_FALSE(UintConstant(signedConstant, 2));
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

TEST_CASE(
    "Program files: each fragment stage reads its slots and parameters where its descriptor has them")
{
	// A stage names the index it reads a slot at k<Slot>Texture and a parameter at k<Parameter>, a uint
	// constant, which has to be the slot's or the parameter's place in the descriptor; a constant whose
	// name the descriptor does not have (a variant's bit, the first of a run) is not one of them.
	const std::filesystem::path shaders = std::filesystem::path{JETTISON_ASSET_SOURCE_DIR} / "shaders";
	const std::regex constant{R"(const uint k(\w+) = (\d+)u;)"};
	for (const std::string name : {"mesh", "planet", "unlit", "glass", "water"})
	{
		CAPTURE(name);
		const Geometry::ProgramDefinition program =
		    Geometry::ReadProgram(Core::ReadTextFile(shaders / (name + ".program.yaml")), name);

		// Water's are its surface's, seen from over it and from beneath.
		const std::string stage = Core::ReadTextFile(
		    shaders / (name == "water" ? "include/water_surface.glsl" : name + ".frag"));
		const auto indexOf = [](const auto &items,
		                        std::string_view wanted) -> std::optional<std::size_t>
		{
			const auto found =
			    std::ranges::find(items, wanted, [](const auto &item) { return item.name; });
			if (found == items.end())
				return std::nullopt;
			return static_cast<std::size_t>(found - items.begin());
		};
		int checked = 0;
		for (auto match = std::sregex_iterator{stage.begin(), stage.end(), constant};
		     match != std::sregex_iterator{}; ++match)
		{
			std::string key = (*match)[1];
			const std::size_t value = std::stoul((*match)[2]);
			const bool texture = key.ends_with("Texture");
			if (texture)
				key.resize(key.size() - std::strlen("Texture"));
			key[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(key[0])));
			const std::optional<std::size_t> index =
			    texture ? indexOf(program.textures, key) : indexOf(program.parameters, key);
			if (!index)
				continue;
			CAPTURE(key);
			CHECK(*index == value);
			++checked;
		}
		CHECK(checked >= 2);
	}
}
