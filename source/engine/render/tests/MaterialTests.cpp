#include <jettison/render/Material.h>

#include <jettison/serialise/Archive.h>

#include <doctest/doctest.h>

#include <glm/glm.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace Jettison::Render;
using Jettison::Serialise::FormatError;

namespace
{
std::string ReadFile(const std::filesystem::path &path)
{
	std::ifstream file{path, std::ios::binary};
	REQUIRE(file);
	std::ostringstream contents;
	contents << file.rdbuf();
	return contents.str();
}

constexpr const char *kProgram = R"(version: 1
parameters:
  - name: baseColor
    default: [1, 1, 1, 1]
  - name: emissive
    default: [0, 0, 0, 0]
textures:
  - name: baseColor
    fallback: White
  - name: normal
    fallback: FlatNormal
)";

constexpr const char *kMaterial = R"(version: 1
program: lit
parameters:
  - name: baseColor
    value: [0.5, 0.25, 1, 1]
textures:
  - slot: normal
    path: textures/plate.linear.png
animated:
  - name: emissive
    wave: Triangle
    period: 4
    from: [0, 0, 0, 0]
    to: [2, 4, 6, 8]
)";
} // namespace


TEST_CASE("Material: a material and a program round-trip through the YAML archive")
{
	const MaterialDefinition material = ReadMaterial(kMaterial, "test.material.yaml");
	CHECK(material.program == "lit");
	REQUIRE(material.parameters.size() == 1);
	CHECK(material.parameters[0].value == glm::vec4{0.5f, 0.25f, 1.0f, 1.0f});
	REQUIRE(material.animated.size() == 1);
	CHECK(material.animated[0].wave == Wave::Triangle);
	CHECK(material.animated[0].period == 4.0);

	// Left out, so the default member initialiser.
	CHECK(material.animated[0].phase == 0.0);

	const MaterialDefinition again = ReadMaterial(WriteMaterial(material), "again");
	CHECK(again.program == material.program);
	REQUIRE(again.textures.size() == 1);
	CHECK(again.textures[0].slot == "normal");
	CHECK(again.textures[0].path == "textures/plate.linear.png");
	CHECK(again.animated[0].to == material.animated[0].to);

	const ProgramDefinition program = ReadProgram(kProgram, "lit.program.yaml");
	const ProgramDefinition programAgain = ReadProgram(WriteProgram(program), "again");
	REQUIRE(programAgain.textures.size() == 2);
	CHECK(programAgain.textures[1].fallback == TextureFallback::FlatNormal);
	CHECK(programAgain.parameters[1].name == "emissive");

	// Left out, a program is opaque; a transparent one says so, and keeps saying so.
	CHECK(program.blend == ProgramBlend::Opaque);
	const ProgramDefinition glass =
	    ReadProgram(std::string{kProgram} + "blend: Transparent\n", "glass.program.yaml");
	CHECK(glass.blend == ProgramBlend::Transparent);
	CHECK(ReadProgram(WriteProgram(glass), "again").blend == ProgramBlend::Transparent);
	CHECK_THROWS_AS(ReadProgram(std::string{kProgram} + "blend: Murky\n", "murky"), FormatError);
}


TEST_CASE("Material: reading refuses what the format alone would let through")
{
	CHECK_THROWS_AS(ReadMaterial("version: 1\nparameters: []\n", "unnamed"), FormatError);
	CHECK_THROWS_AS(
	    ReadMaterial("version: 1\nprogram: mesh\nparameters:\n  - name: a\n  - name: a\n", "repeated"),
	    FormatError);
	CHECK_THROWS_AS(
	    ReadMaterial("version: 1\nprogram: mesh\nanimated:\n  - name: a\n    period: 0\n", "still"),
	    FormatError);
	CHECK_THROWS_AS(
	    ReadMaterial("version: 1\nprogram: mesh\ntextures:\n  - slot: baseColor\n", "pathless"),
	    FormatError);

	// A misspelt key is an error, not a field quietly left at its default.
	CHECK_THROWS_AS(ReadMaterial("version: 1\nprogramme: mesh\n", "misspelt"), FormatError);

	std::string tooMany = "version: 1\ntextures:\n";
	for (std::size_t slot = 0; slot <= kMaterialTextureSlots; ++slot)
		tooMany += "  - name: t" + std::to_string(slot) + "\n";
	CHECK_THROWS_AS(ReadProgram(tooMany, "wide"), FormatError);
}


TEST_CASE("Material: resolving binds parameters and textures in the program's order")
{
	const ProgramDefinition program = ReadProgram(kProgram, "lit.program.yaml");

	const ResolvedMaterial defaults = ResolveDefaults(program);
	REQUIRE(defaults.parameters.size() == 2);
	CHECK(defaults.parameters[0] == glm::vec4{1.0f});
	CHECK(defaults.textures[0].empty());
	CHECK(defaults.fallbacks[1] == TextureFallback::FlatNormal);

	const ResolvedMaterial resolved =
	    ResolveMaterial(program, ReadMaterial(kMaterial, "test"), "test.material.yaml");
	CHECK(resolved.parameters[0] == glm::vec4{0.5f, 0.25f, 1.0f, 1.0f});
	CHECK(resolved.parameters[1] == glm::vec4{0.0f});
	CHECK(resolved.textures[0].empty());
	CHECK(resolved.textures[1] == "textures/plate.linear.png");
	REQUIRE(resolved.animations.size() == 1);
	CHECK(resolved.animations[0].parameter == 1);

	MaterialDefinition unknownParameter;
	unknownParameter.program = "lit";
	unknownParameter.parameters.push_back({"roughness", glm::vec4{0.5f}});
	CHECK_THROWS_AS(ResolveMaterial(program, unknownParameter, "rough"), FormatError);
	MaterialDefinition unknownSlot;
	unknownSlot.program = "lit";
	unknownSlot.textures.push_back({"occlusion", "textures/ao.png", {}});
	CHECK_THROWS_AS(ResolveMaterial(program, unknownSlot, "occluded"), FormatError);
}


TEST_CASE(
    "Material: a material's roles resolve to a mesh's sets by name, wherever the mesh has them, a role "
    "it lacks refused and the default one read as none")
{
	const ProgramDefinition program = ReadProgram(kProgram, "lit.program.yaml");
	const ResolvedMaterial material = ResolveMaterial(
	    program,
	    ReadMaterial(
	        "version: 1\nprogram: lit\nvertexColor: wear\ntextures:\n  - slot: baseColor\n"
	        "    path: textures/trim.png\n    uv: trim\n  - slot: normal\n"
	        "    path: textures/plate.linear.png\n",
	        "trim.material.yaml"),
	    "trim.material.yaml");
	CHECK(material.uvRoles[0] == "trim");
	CHECK(material.uvRoles[1].empty());
	CHECK(material.vertexColorRole == "wear");

	// One library material on two meshes whose sets differ in number and order.
	const std::vector<std::string> hull{"unique", "trim", "decal"};
	const std::vector<std::string> pod{"trim", "detail", "atlas", "unique"};
	const std::vector<std::string> colors{"base", "wear"};
	const MaterialSets onHull = ResolveSets(material, hull, colors, "trim.material.yaml");
	CHECK(onHull.slotSets[0] == 1);
	CHECK(onHull.slotSets[1] == 0);
	CHECK(onHull.texCoordMask == 0b11u);
	CHECK(onHull.color == 1u);
	const MaterialSets onPod = ResolveSets(material, pod, std::vector<std::string>{"wear"}, "trim");
	CHECK(onPod.slotSets[0] == 0);
	CHECK(onPod.slotSets[1] == 3);
	CHECK(onPod.texCoordMask == 0b1001u);
	CHECK(onPod.color == 0u);

	// A slot with no texture reads no set; the default role a mesh lacks reads none, and a named one
	// it lacks is refused, naming the material and the role.
	CHECK(onHull.slotSets[2] == MaterialSets::kNoSet);
	const std::vector<std::string> trimOnly{"trim"};
	const MaterialSets noUnique = ResolveSets(material, trimOnly, colors, "trim");
	CHECK(noUnique.slotSets[1] == MaterialSets::kNoSet);
	CHECK(noUnique.texCoordMask == 0b1u);
	CHECK_THROWS_WITH(
	    ResolveSets(material, std::vector<std::string>{"unique"}, colors, "trim.material.yaml"),
	    doctest::Contains("'trim.material.yaml' reads the texture coordinate set 'trim'"));
	CHECK_THROWS_WITH(
	    ResolveSets(material, hull, std::vector<std::string>{"base"}, "trim.material.yaml"),
	    doctest::Contains("the colour set 'wear'"));
	const ResolvedMaterial defaults = ResolveMaterial(
	    program,
	    ReadMaterial(
	        "version: 1\nprogram: lit\ntextures:\n  - slot: baseColor\n    path: a.png\n", "a"),
	    "a");
	CHECK_FALSE(ResolveSets(defaults, trimOnly, trimOnly, "a").color.has_value());
}


TEST_CASE("Material: waves run from 0 to 1 over a period, and time-driven values follow them")
{
	CHECK(EvaluateWave(Wave::Sine, 0.0) == doctest::Approx(0.0));
	CHECK(EvaluateWave(Wave::Sine, 0.5) == doctest::Approx(1.0));
	CHECK(EvaluateWave(Wave::Sine, 0.25) == doctest::Approx(0.5));
	CHECK(EvaluateWave(Wave::Triangle, 0.25) == doctest::Approx(0.5));
	CHECK(EvaluateWave(Wave::Triangle, 0.5) == doctest::Approx(1.0));
	CHECK(EvaluateWave(Wave::Saw, 0.75) == doctest::Approx(0.75));
	CHECK(EvaluateWave(Wave::Square, 0.49) == 0.0f);
	CHECK(EvaluateWave(Wave::Square, 0.51) == 1.0f);

	// Whole cycles fall away, negative ones too.
	CHECK(EvaluateWave(Wave::Saw, 3.25) == doctest::Approx(0.25));
	CHECK(EvaluateWave(Wave::Saw, -0.75) == doctest::Approx(0.25));

	const ProgramDefinition program = ReadProgram(kProgram, "lit.program.yaml");
	const ResolvedMaterial resolved = ResolveMaterial(program, ReadMaterial(kMaterial, "test"), "test");
	std::vector<glm::vec4> parameters{glm::vec4{-1.0f}};

	// A quarter of the way through the triangle's period: halfway up.
	EvaluateParameters(resolved, 1.0, parameters);
	REQUIRE(parameters.size() == 3);
	CHECK(parameters[0] == glm::vec4{-1.0f});
	CHECK(parameters[1] == glm::vec4{0.5f, 0.25f, 1.0f, 1.0f});
	CHECK(parameters[2].y == doctest::Approx(2.0));

	// Eleven and a half days in, the wave is where it was a second in: the cycle is taken in
	// double precision, so float time's loss of the fraction never reaches it.
	std::vector<glm::vec4> later;
	EvaluateParameters(resolved, 1'000'000.0 + 1.0, later);
	CHECK(later[1].y == doctest::Approx(parameters[2].y).epsilon(1e-4));
}


TEST_CASE("Material: the shipped materials resolve against the programs they name")
{
	const std::filesystem::path assets{JETTISON_ASSET_SOURCE_DIR};
	const std::filesystem::path content{JETTISON_TEST_CONTENT_DIR};
	const std::filesystem::path cooked{JETTISON_COOKED_CONTENT_DIR};
	std::size_t materials = 0;
	for (const auto &entry : std::filesystem::recursive_directory_iterator{content / "materials"})
	{
		const std::string name = entry.path().filename().string();
		if (!name.ends_with(".material.yaml"))
			continue;
		CAPTURE(name);
		CHECK(entry.path().parent_path().parent_path() == content / "materials"); // In a class folder.
		// As the game reads it: cooked, a source image it names renamed to its KTX 2.
		const MaterialDefinition material =
		    ReadMaterial(ReadFile(cooked / entry.path().lexically_relative(content)), name);

		// The engine's programs, or a fixture of the test content's (the sixteen-slot one).
		auto programPath = assets / "shaders" / (material.program + ".program.yaml");
		if (!std::filesystem::is_regular_file(programPath))
			programPath = content / "shaders" / (material.program + ".program.yaml");
		REQUIRE(std::filesystem::is_regular_file(programPath));
		const ProgramDefinition program = ReadProgram(ReadFile(programPath), material.program);
		const ResolvedMaterial resolved = ResolveMaterial(program, material, name);
		for (const std::string &texture : resolved.textures)
			if (!texture.empty())
				CHECK(
				    std::filesystem::is_regular_file(cooked / texture)); // A PNG's KTX 2 is the cook's.
		++materials;
	}
	CHECK(materials >= 3);
}


TEST_CASE("Material: the default program's normal map is empty and flat, at a scale of one")
{
	// mesh.frag's kNormalTexture and kNormalScale: the fourth slot and the fourth parameter.
	constexpr std::size_t kNormalSlot = 3;
	const std::filesystem::path assets{JETTISON_ASSET_SOURCE_DIR};
	const ProgramDefinition program =
	    ReadProgram(ReadFile(assets / "shaders" / "mesh.program.yaml"), "mesh");
	REQUIRE(program.textures.size() == kNormalSlot + 1);
	CHECK(program.textures[kNormalSlot].name == "normal");
	REQUIRE(program.parameters.size() == kNormalSlot + 1);
	CHECK(program.parameters[kNormalSlot].name == "normalScale");
	CHECK(program.parameters[kNormalSlot].defaultValue.x == 1.0f);

	const ResolvedMaterial resolved = ResolveDefaults(program);
	CHECK(resolved.textures[kNormalSlot].empty());
	CHECK(resolved.fallbacks[kNormalSlot] == TextureFallback::FlatNormal);
}
