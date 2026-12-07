#include <jettison/render/Material.h>

#include <jettison/serialise/Archive.h>

#include <doctest/doctest.h>

#include <glm/glm.hpp>

#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

using namespace Jettison::Render;
using Jettison::Serialise::FormatError;

// The shaders' own source, as C++: the coverage every masked pass computes.
namespace Glsl
{
using namespace glm;

// GLSL's qualifier, which C++ evaluates as written anyway.
#define precise
#include "alpha_test.glsl"
#undef precise
} // namespace Glsl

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

	// Left out, a program's back faces are culled; a double-sided one draws them, and keeps saying so.
	CHECK_FALSE(program.doubleSided);
	const ProgramDefinition canopy = ReadProgram(
	    std::string{kProgram} + "blend: Transparent\ndoubleSided: true\n", "canopy.program.yaml");
	CHECK(canopy.doubleSided);
	CHECK(ReadProgram(WriteProgram(canopy), "again").doubleSided);
	CHECK(DoubleSided(canopy, 0));
	CHECK_FALSE(DoubleSided(program, 0));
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

	// A masked program, or one with a masked variant, lays out its base colour and cutoff as mesh
	// does, which the masked depth programs read; kProgram has no alphaTest.
	CHECK_THROWS_WITH_AS(
	    ReadProgram(std::string{kProgram} + "blend: Masked\n", "cards.program.yaml"),
	    doctest::Contains("'cards.program.yaml': is masked"), FormatError);
	CHECK_THROWS_WITH_AS(
	    ReadProgram(
	        std::string{kProgram} + "variants:\n  - name: cut\n    parameters: [emissive]\n"
	                                "    blend: Masked\n",
	        "cut.program.yaml"),
	    doctest::Contains("parameter 19 as 'alphaTest'"), FormatError);

	std::string tooMany = "version: 1\ntextures:\n";
	for (std::size_t slot = 0; slot <= kMaterialTextureSlots; ++slot)
		tooMany += "  - name: t" + std::to_string(slot) + "\n";
	CHECK_THROWS_AS(ReadProgram(tooMany, "wide"), FormatError);
}


TEST_CASE("Material: a program's ranges refuse a material's values that are out of them")
{
	const ProgramDefinition program = ReadProgram(
	    R"(version: 1
parameters:
  - name: rough
    default: [0.5, 0.5, 7, 0]
    components: 2
    range: [0, 1]
  - name: ior
    default: [1.5, 0, 0, 0]
    components: 1
    range: [1, 1000]
  - name: volume
    default: [1, 1, 1, .inf]
  - name: glow
    default: [0, 0, 0, 0]
)",
	    "ranged");
	const auto resolve = [&](const std::string &body)
	{
		return ResolveMaterial(
		    program, ReadMaterial("version: 1\nprogram: ranged\n" + body, "hand.material.yaml"),
		    "hand.material.yaml");
	};
	const auto value = [](const std::string &name, const std::string &vec)
	{ return "parameters:\n  - name: " + name + "\n    value: " + vec + "\n"; };
	const auto from = [](const std::string &name, const std::string &vec)
	{ return "animated:\n  - name: " + name + "\n    from: " + vec + "\n    to: [1, 1, 1, 1]\n"; };
	const auto to = [](const std::string &name, const std::string &vec)
	{ return "animated:\n  - name: " + name + "\n    from: [1, 1, 1, 1]\n    to: " + vec + "\n"; };

	// In range reads, the unused components of a ranged parameter being free, and an unranged one
	// taking any finite number, a restated infinite default included.
	CHECK(resolve(value("rough", "[0, 1, 99, -4]")).parameters[0] == glm::vec4{0, 1, 99, -4});
	CHECK(resolve(value("ior", "[2.4, 0, 0, 0]")).parameters[1].x == 2.4f);
	CHECK_NOTHROW(resolve(value("volume", "[3, 3, 3, .inf]")));
	CHECK_NOTHROW(resolve(value("glow", "[-5, 100, 0, 0]")));
	CHECK_NOTHROW(resolve(from("rough", "[0, 0.5, 0, 0]")));

	// Out of it, a negative roughness and a metallic of 3 as the item's example, naming the file and
	// the parameter.
	CHECK_THROWS_AS(resolve(value("rough", "[-0.1, 0.5, 0, 0]")), FormatError);
	CHECK_THROWS_AS(resolve(value("rough", "[0.5, 3, 0, 0]")), FormatError);
	CHECK_THROWS_AS(resolve(value("ior", "[0.9, 0, 0, 0]")), FormatError);
	CHECK_THROWS_AS(resolve(from("rough", "[0.5, 1.5, 0, 0]")), FormatError);
	CHECK_THROWS_AS(resolve(to("rough", "[-1, 0, 0, 0]")), FormatError);
	try
	{
		resolve(value("rough", "[0.5, 3, 0, 0]"));
	}
	catch (const FormatError &error)
	{
		CHECK(std::string{error.what()}.find("hand.material.yaml") != std::string::npos);
		CHECK(std::string{error.what()}.find("rough") != std::string::npos);
	}

	// Not finite, ranged or not.
	CHECK_THROWS_AS(resolve(value("rough", "[.nan, 0, 0, 0]")), FormatError);
	CHECK_THROWS_AS(resolve(value("glow", "[.inf, 0, 0, 0]")), FormatError);
	CHECK_THROWS_AS(resolve(value("glow", "[0, 0, 0, .nan]")), FormatError);
	CHECK_THROWS_AS(resolve(value("volume", "[1, 1, 1, -.inf]")), FormatError);
	CHECK_THROWS_AS(resolve(to("glow", "[0, 0, .inf, 0]")), FormatError);
}


TEST_CASE("Material: a program refuses a range that is not finite, not ordered or without its default")
{
	const auto program = [](const std::string &parameter)
	{ return ReadProgram("version: 1\nparameters:\n  - name: p\n" + parameter, "bad.program.yaml"); };
	CHECK_NOTHROW(program("    default: [0.5, 0, 0, 0]\n    range: [0, 1]\n"));
	CHECK_THROWS_AS(program("    range: [1, 0]\n"), FormatError);
	CHECK_THROWS_AS(program("    range: [0, .inf]\n"), FormatError);
	CHECK_THROWS_AS(program("    range: [.nan, 1]\n"), FormatError);

	// A default outside it, in a component the parameter uses; one it does not use is free.
	CHECK_THROWS_AS(program("    default: [2, 0, 0, 0]\n    range: [0, 1]\n"), FormatError);
	CHECK_NOTHROW(program("    default: [0.5, 9, 0, 0]\n    components: 1\n    range: [0, 1]\n"));
	CHECK_THROWS_AS(program("    components: 0\n"), FormatError);
	CHECK_THROWS_AS(program("    components: 5\n"), FormatError);
}


TEST_CASE("Material: a material uses a program's variant where it moves a parameter or fills a slot")
{
	const std::string program = std::string{kProgram} + R"(variants:
  - name: glow
    parameters: [emissive]
  - name: relief
    textures: [normal]
)";
	const ProgramDefinition lit = ReadProgram(program, "lit.program.yaml");
	REQUIRE(lit.variants.size() == 2);
	CHECK(ReadProgram(WriteProgram(lit), "again").variants[1].textures[0] == "normal");

	// The defaults use none; kMaterial animates the emissive and fills the normal slot, so both.
	CHECK(ResolveDefaults(lit).variants == 0u);
	CHECK(ResolveMaterial(lit, ReadMaterial(kMaterial, "test"), "test").variants == 3u);

	// A parameter set to its default is not moved; one set to anything else is.
	const auto resolve = [&](const std::string &parameters)
	{
		return ResolveMaterial(
		           lit, ReadMaterial("version: 1\nprogram: lit\nparameters:\n" + parameters, "set"),
		           "set")
		    .variants;
	};
	CHECK(resolve("  - name: emissive\n    value: [0, 0, 0, 0]\n") == 0u);
	CHECK(resolve("  - name: emissive\n    value: [0, 0, 0, 1]\n") == 1u);
	CHECK(resolve("  - name: baseColor\n    value: [0, 0, 0, 1]\n") == 0u);

	// A variant naming what the program lacks is refused, as is one given twice.
	CHECK_THROWS_AS(
	    ReadProgram(std::string{kProgram} + "variants:\n  - name: a\n    parameters: [gloss]\n", "x"),
	    FormatError);
	CHECK_THROWS_AS(
	    ReadProgram(std::string{kProgram} + "variants:\n  - name: a\n    textures: [orm]\n", "x"),
	    FormatError);
	CHECK_THROWS_AS(
	    ReadProgram(std::string{kProgram} + "variants:\n  - name: a\n  - name: a\n", "x"), FormatError);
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

	// The skin's thickness, a colour set the cook bakes, is found by its role wherever the mesh has
	// it, and is none where it has not (J105).
	CHECK(
	    ResolveSets(defaults, trimOnly, std::vector<std::string>{"base", "thickness"}, "a").thickness ==
	    1u);
	CHECK_FALSE(onHull.thickness.has_value());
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


TEST_CASE("Material: a material file sets the glTF extensions' parameters and textures by name")
{
	const std::filesystem::path assets{JETTISON_ASSET_SOURCE_DIR};
	const ProgramDefinition program =
	    ReadProgram(ReadFile(assets / "shaders" / "mesh.program.yaml"), "mesh");

	// A material that sets none has the glTF specification's defaults, as before.
	const ResolvedMaterial defaults = ResolveDefaults(program);
	REQUIRE(defaults.parameters.size() == 24);
	const auto index = [&](std::string_view name)
	{
		for (std::size_t at = 0; at < program.parameters.size(); ++at)
			if (program.parameters[at].name == name)
				return at;
		FAIL("no parameter ", name);
		return std::size_t{0};
	};
	CHECK(defaults.parameters[index("emissiveStrength")] == glm::vec4{1, 0, 0, 0});
	CHECK(defaults.parameters[index("ior")] == glm::vec4{1.5f, 0, 0, 0});
	CHECK(defaults.parameters[index("specular")] == glm::vec4{1});
	CHECK(defaults.parameters[index("clearcoat")] == glm::vec4{0, 0, 1, 0});
	CHECK(defaults.parameters[index("volume")].a == std::numeric_limits<float>::infinity());
	CHECK(defaults.parameters[index("skin")] == glm::vec4{0});
	CHECK(defaults.parameters[index("skinTint")] == glm::vec4{0.1f, 0.033f, 0, 0});
	CHECK(defaults.parameters[index("hair")] == glm::vec4{0});

	const MaterialDefinition material = ReadMaterial(
	    R"(version: 1
program: mesh
parameters:
  - name: normalScale
    value: [0.5, 0, 0, 0]
  - name: emissiveStrength
    value: [3, 0, 0, 0]
  - name: ior
    value: [1.25, 0, 0, 0]
  - name: specular
    value: [0.25, 0.5, 0.75, 0.5]
  - name: clearcoat
    value: [0.75, 0.25, 0.125, 0]
  - name: sheen
    value: [0.125, 0.25, 0.5, 0.625]
  - name: anisotropy
    value: [0.75, 1.5, 0, 0]
  - name: transmission
    value: [0.875, 0, 0, 0]
  - name: thickness
    value: [2, 0, 0, 0]
  - name: volume
    value: [0.5, 0.25, 1, 4]
  - name: diffuseTransmission
    value: [0.875, 0.75, 0.5, 0.375]
  - name: skin
    value: [0.004, 0.0008, 0.0004, 1]
textures:
  - slot: normal
    path: textures/trim-normal.ktx2
  - slot: specular
    path: textures/trim-mask.ktx2
  - slot: specularColor
    path: textures/trim-specular-color.ktx2
  - slot: clearcoat
    path: textures/trim-mask.ktx2
  - slot: clearcoatRoughness
    path: textures/trim-mask.ktx2
  - slot: clearcoatNormal
    path: textures/trim-normal.ktx2
    uv: trim
  - slot: sheenColor
    path: textures/trim-sheen-color.ktx2
  - slot: sheenRoughness
    path: textures/trim-mask.ktx2
  - slot: anisotropy
    path: textures/trim-mask.ktx2
  - slot: transmission
    path: textures/trim-mask.ktx2
  - slot: thickness
    path: textures/trim-mask.ktx2
  - slot: diffuseTransmission
    path: textures/trim-mask.ktx2
  - slot: diffuseTransmissionColor
    path: textures/trim-diffuse-transmission-color.ktx2
)",
	    "extensions.material.yaml");
	const ResolvedMaterial resolved = ResolveMaterial(program, material, "extensions");
	CHECK(resolved.parameters[index("normalScale")] == glm::vec4{0.5f, 0, 0, 0});
	CHECK(resolved.parameters[index("emissiveStrength")] == glm::vec4{3, 0, 0, 0});
	CHECK(resolved.parameters[index("ior")] == glm::vec4{1.25f, 0, 0, 0});
	CHECK(resolved.parameters[index("specular")] == glm::vec4{0.25f, 0.5f, 0.75f, 0.5f});
	CHECK(resolved.parameters[index("clearcoat")] == glm::vec4{0.75f, 0.25f, 0.125f, 0});
	CHECK(resolved.parameters[index("sheen")] == glm::vec4{0.125f, 0.25f, 0.5f, 0.625f});
	CHECK(resolved.parameters[index("anisotropy")] == glm::vec4{0.75f, 1.5f, 0, 0});
	CHECK(resolved.parameters[index("transmission")] == glm::vec4{0.875f, 0, 0, 0});
	CHECK(resolved.parameters[index("thickness")] == glm::vec4{2, 0, 0, 0});
	CHECK(resolved.parameters[index("volume")] == glm::vec4{0.5f, 0.25f, 1, 4});
	CHECK(resolved.parameters[index("diffuseTransmission")] == glm::vec4{0.875f, 0.75f, 0.5f, 0.375f});
	CHECK(resolved.parameters[index("skin")] == glm::vec4{0.004f, 0.0008f, 0.0004f, 1});

	// The extensions' slots, each at its place in the program, the wrinkles' after them.
	REQUIRE(program.textures.size() <= kMaterialTextureSlots);
	std::size_t filled = 0;
	for (std::size_t slot = 0; slot < program.textures.size(); ++slot)
		if (!resolved.textures[slot].empty())
		{
			CAPTURE(program.textures[slot].name);
			++filled;
		}
	CHECK(filled == 13);
	const auto texture = [&](std::string_view name)
	{
		for (std::size_t slot = 0; slot < program.textures.size(); ++slot)
			if (program.textures[slot].name == name)
				return slot;
		FAIL("no slot ", name);
		return std::size_t{0};
	};
	CHECK(resolved.textures[texture("specularColor")] == "textures/trim-specular-color.ktx2");
	CHECK(resolved.textures[texture("clearcoatNormal")] == "textures/trim-normal.ktx2");
	CHECK(resolved.uvRoles[texture("clearcoatNormal")] == "trim");
	CHECK(resolved.fallbacks[texture("clearcoatNormal")] == TextureFallback::FlatNormal);
	CHECK(resolved.fallbacks[texture("sheenColor")] == TextureFallback::White);

	// Those the material leaves empty are the fallback, no change.
	const ResolvedMaterial bare =
	    ResolveMaterial(program, ReadMaterial("version: 1\nprogram: mesh\n", "bare"), "bare");
	for (const std::string &path : bare.textures)
		CHECK(path.empty());
}


TEST_CASE("Material: the default program's normal map is empty and flat, at a scale of one")
{
	// mesh.frag's kNormalTexture and kNormalScale: the fourth slot and the fourth parameter.
	constexpr std::size_t kNormalSlot = 3;
	const std::filesystem::path assets{JETTISON_ASSET_SOURCE_DIR};
	const ProgramDefinition program =
	    ReadProgram(ReadFile(assets / "shaders" / "mesh.program.yaml"), "mesh");
	REQUIRE(program.textures.size() > kNormalSlot);
	CHECK(program.textures[kNormalSlot].name == "normal");
	REQUIRE(program.parameters.size() > kNormalSlot);
	CHECK(program.parameters[kNormalSlot].name == "normalScale");
	CHECK(program.parameters[kNormalSlot].defaultValue.x == 1.0f);

	const ResolvedMaterial resolved = ResolveDefaults(program);
	CHECK(resolved.textures[kNormalSlot].empty());
	CHECK(resolved.fallbacks[kNormalSlot] == TextureFallback::FlatNormal);
}


TEST_CASE("Material: a flat alpha at its cutoff is covered whole, and an edge sharpened over its pixel")
{
	// glTF's test is inclusive: an opaque card's alpha of 1 throughout, at a cutoff of 1, is covered
	// whole in every pass (a cascade draws from a half), not at the sharpened edge's middle; past 1 it
	// is not covered.
	CHECK(Glsl::MaskedCoverageOf(1.0f, 0.0f, 1.0f) == 1.0f);
	CHECK(Glsl::MaskedCoverageOf(1.0f, 0.0f, 1.01f) == 0.0f);
	CHECK(Glsl::MaskedCoverageOf(0.5f, 0.0f, 0.5f) == 1.0f);
	CHECK(Glsl::MaskedCoverageOf(0.4999f, 0.0f, 0.5f) == 0.0f);

	// An alpha changing across the pixel is sharpened over its width, the cutoff at the edge's middle.
	CHECK(Glsl::MaskedCoverageOf(0.5f, 0.2f, 0.5f) == doctest::Approx(0.5));
	CHECK(Glsl::MaskedCoverageOf(0.45f, 0.2f, 0.5f) == doctest::Approx(0.25));
	CHECK(Glsl::MaskedCoverageOf(0.6f, 0.2f, 0.5f) == 1.0f);
	CHECK(Glsl::MaskedCoverageOf(1.0f, 0.2f, 1.01f) == 0.0f);

	// Soft coverage is the alpha times its gain, within half a step of 4x MSAA's either way by the
	// pixel; none where there is none, and whole past a step over one.
	CHECK(Glsl::SoftCoverageOf(0.0f, 2.0f, glm::vec2{7.5f, 3.5f}) == 0.0f);
	CHECK(Glsl::SoftCoverageOf(0.6f, 2.0f, glm::vec2{7.5f, 3.5f}) == 1.0f);
	for (int x = 0; x < 16; ++x)
		CHECK(
		    Glsl::SoftCoverageOf(0.2f, 2.0f, glm::vec2{static_cast<float>(x) + 0.5f, 3.5f}) ==
		    doctest::Approx(0.4).epsilon(0.0).scale(1.0).epsilon(0.126));
}
