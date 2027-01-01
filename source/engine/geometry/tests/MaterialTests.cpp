#include <jettison/geometry/Material.h>

#include <jettison/core/File.h>
#include <jettison/serialise/Archive.h>

#include <doctest/doctest.h>

#include <glm/glm.hpp>

#include <filesystem>
#include <limits>
#include <string>
#include <vector>

using namespace Jettison::Geometry;
using Jettison::Math::Wave;
using Jettison::Serialise::FormatError;

namespace
{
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

	// Left out, a ray that hits it takes its first colour alone; the way one says it is read is kept.
	CHECK(ResolveDefaults(program).hit == ProgramHit::Plain);
	const ProgramDefinition glow = ReadProgram(std::string{kProgram} + "hit: Glow\n", "glow");
	CHECK(ReadProgram(WriteProgram(glow), "again").hit == ProgramHit::Glow);
	CHECK(ResolveDefaults(glow).hit == ProgramHit::Glow);
}


TEST_CASE("Material: a material that can never mirror the scene is known by its values")
{
	const std::filesystem::path shaders = std::filesystem::path{JETTISON_ASSET_SOURCE_DIR} / "shaders";
	const auto read = [&](const char *name)
	{ return ReadProgram(Jettison::Core::ReadTextFile(shaders / name), name); };
	const ProgramDefinition mesh = read("mesh.program.yaml");
	const auto mirrors = [](const ProgramDefinition &program, const std::string &values)
	{
		const MaterialDefinition material =
		    ReadMaterial("version: 1\nprogram: any\n" + values, "any.material.yaml");
		return MayMirror(program, ResolveMaterial(program, material, "any.material.yaml"));
	};
	const std::string smooth = "  - {name: metallicRoughness, value: [0, 0.1, 0, 0]}\n";

	// Rough by default, on both layouts, and up to the limit itself.
	for (const ProgramDefinition &program : {mesh, read("mesh_triplanar.program.yaml")})
	{
		CHECK_FALSE(mirrors(program, ""));
		CHECK_FALSE(
		    mirrors(program, "parameters:\n  - {name: metallicRoughness, value: [0, 0.3, 0, 0]}\n"));
		CHECK(mirrors(program, "parameters:\n" + smooth));

		// Where the reflections reach further, so does the limit, but for one that refuses them.
		const auto reaches = [&](const std::string &values)
		{
			const MaterialDefinition material =
			    ReadMaterial("version: 1\nprogram: any\nparameters:\n" + values, "any.material.yaml");
			return MayMirror(program, ResolveMaterial(program, material, "any.material.yaml"), 2.0f);
		};
		CHECK(reaches("  - {name: metallicRoughness, value: [0, 0.59, 0, 0]}\n"));
		CHECK_FALSE(reaches("  - {name: metallicRoughness, value: [0, 0.6, 0, 0]}\n"));
		CHECK_FALSE(reaches(smooth + "  - {name: reflectionRoughness, value: [0, 0, 0, 0]}\n"));
		CHECK(
		    mirrors(program, "parameters:\n  - {name: reflectionRoughness, value: [0.7, 0, 0, 0]}\n"));
		CHECK_FALSE(mirrors(
		    program,
		    "parameters:\n" + smooth + "  - {name: reflectionRoughness, value: [0, 0, 0, 0]}\n"));

		// A map, or an animation, may take it anywhere.
		CHECK(mirrors(program, "textures:\n  - {slot: orm, path: textures/orm.linear.png}\n"));
		CHECK(mirrors(
		    program,
		    "animated:\n  - {name: metallicRoughness, wave: Sine, period: 4, from: [0, 0, 0, 0], "
		    "to: [0, 1, 0, 0]}\n"));
	}

	// The coat's roughness is its own; hair and skin mirror nothing, and the eye does.
	CHECK(mirrors(mesh, "parameters:\n  - {name: clearcoat, value: [1, 0, 1, 0]}\n"));
	CHECK_FALSE(mirrors(mesh, "parameters:\n" + smooth + "  - {name: hair, value: [1, 1, 0.5, 0]}\n"));
	const std::string skin = "parameters:\n" + smooth + "  - {name: skin, value: [0.01, 0, 0, 1]}\n";
	CHECK_FALSE(mirrors(mesh, skin));
	CHECK(mirrors(mesh, skin + "  - {name: iris, value: [0.1, 0.006, 0.002, 0]}\n"));

	// The ground never does, however smooth.
	CHECK_FALSE(
	    mirrors(read("ground.program.yaml"), "parameters:\n  - {name: layer0, value: [1, 0, 1, 0]}\n"));

	// Glass, of a layout of its own, is not read.
	CHECK(mirrors(read("glass.program.yaml"), ""));
}


TEST_CASE(
    "Material: what a material reads of its mesh's vertices is no more than its values and sets need")
{
	const std::filesystem::path shaders = std::filesystem::path{JETTISON_ASSET_SOURCE_DIR} / "shaders";
	const auto read = [&](const char *name)
	{ return ReadProgram(Jettison::Core::ReadTextFile(shaders / name), name); };
	const ProgramDefinition mesh = read("mesh.program.yaml");
	const auto reads =
	    [](const ProgramDefinition &program, const std::string &values, const MaterialSets &sets = {})
	{
		const MaterialDefinition material =
		    ReadMaterial("version: 1\nprogram: any\n" + values, "any.material.yaml");
		return VertexReads(program, ResolveMaterial(program, material, "any.material.yaml"), sets);
	};

	// vertex_reads.glsl's.
	constexpr std::uint32_t kColour = 1;
	constexpr std::uint32_t kSets = 2;
	constexpr std::uint32_t kGlow = 4;
	constexpr std::uint32_t kTangent = 8;
	const std::uint32_t least = reads(mesh, "");
	CHECK((least & (kColour | kSets | kGlow | kTangent)) == 0);
	MaterialSets sets;
	sets.slotSets[0] = 0;
	CHECK(reads(mesh, "", sets) == least);
	sets.slotSets[2] = 1;
	CHECK(reads(mesh, "", sets) == (least | kSets));
	sets = {};
	sets.color = 0;
	CHECK(reads(mesh, "", sets) == (least | kColour));

	CHECK(reads(mesh, "parameters:\n  - {name: emissive, value: [1, 1, 1, 5]}\n") == (least | kGlow));
	CHECK(reads(mesh, "parameters:\n  - {name: emissive, value: [1, 1, 1, 0]}\n") == least);
	CHECK(
	    reads(
	        mesh, "animated:\n  - {name: emissive, wave: Sine, period: 4, from: [0, 0, 0, 0], "
	              "to: [0, 1, 0, 1]}\n") == (least | kGlow));

	CHECK(
	    reads(mesh, "textures:\n  - {slot: normal, path: textures/n.linear.png}\n") ==
	    (least | kTangent));
	CHECK(
	    reads(mesh, "parameters:\n  - {name: anisotropy, value: [1, 0, 0, 0]}\n") ==
	    (least | kTangent));
	CHECK(reads(mesh, "parameters:\n  - {name: doubleSided, value: [1, 0, 0, 0]}\n") == least);

	// But for a leaf's, which is found at the pixel.
	CHECK(
	    reads(
	        mesh, "parameters:\n  - {name: through, value: [0.5, 0, 0, 0]}\n"
	              "textures:\n  - {slot: normal, path: textures/n.linear.png}\n") == least);

	// A layout of its own is not known.
	CHECK(reads(read("glass.program.yaml"), "") == (least | kColour | kSets | kGlow | kTangent));
}


TEST_CASE("Material: what a ray hits is read by the layout the program's descriptor names")
{
	// reflections.glsl's kHit* places.
	const std::filesystem::path shaders = std::filesystem::path{JETTISON_ASSET_SOURCE_DIR} / "shaders";
	const auto read = [&](const char *name)
	{ return ReadProgram(Jettison::Core::ReadTextFile(shaders / name), name); };
	const ProgramDefinition mesh = read("mesh.program.yaml");
	const ProgramDefinition triplanar = read("mesh_triplanar.program.yaml");
	const ProgramDefinition unlit = read("unlit.program.yaml");
	CHECK(mesh.hit == ProgramHit::Surface);
	CHECK(triplanar.hit == ProgramHit::Triplanar);
	CHECK(unlit.hit == ProgramHit::Glow);
	for (const ProgramDefinition *pProgram : {&mesh, &triplanar})
	{
		REQUIRE(pProgram->parameters.size() > 4);
		REQUIRE(pProgram->textures.size() > 2);
		CHECK(pProgram->parameters[0].name == "baseColor");
		CHECK(pProgram->parameters[1].name == "emissive");
		CHECK(pProgram->parameters[2].name == "metallicRoughness");
		CHECK(pProgram->textures[0].name == "baseColor");
		CHECK(pProgram->textures[1].name == "emissive");
		CHECK(pProgram->textures[2].name == "orm");
	}
	CHECK(mesh.parameters[3].name == "normalScale");
	CHECK(mesh.parameters[4].name == "emissiveStrength");
	CHECK(mesh.parameters[25].name == "skySeen");
	CHECK(mesh.parameters[26].name == "through");
	CHECK(mesh.parameters[28].name == "throughColor");

	// A leaf's material says so itself.
	const auto hit = [&](const char *text)
	{ return ResolveMaterial(mesh, ReadMaterial(text, "leaf.material.yaml"), "leaf").hit; };
	CHECK(hit("version: 1\nprogram: mesh\n") == ProgramHit::Surface);
	CHECK(
	    hit("version: 1\nprogram: mesh\nparameters:\n  - {name: through, value: [0.5, 0, 0, 0]}\n") ==
	    ProgramHit::Leaf);

	// What a light's ray reads of a pane, by rays.glsl's places.
	const ProgramDefinition glass = read("glass.program.yaml");
	CHECK(glass.hit == ProgramHit::Pane);
	CHECK(glass.parameters[0].name == "tint");
	CHECK(glass.textures[0].name == "tint");
	CHECK(mesh.parameters[6].name == "specular");
	CHECK(mesh.parameters[10].name == "transmission");
	CHECK(mesh.parameters[11].name == "thickness");
	CHECK(mesh.parameters[12].name == "volume");
	CHECK(mesh.parameters[17].name == "alphaBlend");
	CHECK(mesh.parameters[18].name == "alphaTest");
	CHECK(mesh.parameters[19].name == "doubleSided");
	CHECK(mesh.textures[12].name == "transmission");

	// Which tint one: glass, what covers a share and what transmits, but not what is whole, nor a
	// shadow painted on.
	CHECK(TintsLight(glass, ResolveDefaults(glass)));
	CHECK_FALSE(TintsLight(unlit, ResolveDefaults(unlit)));
	const auto tints = [&](const std::string &parameters)
	{
		return TintsLight(
		    mesh,
		    ResolveMaterial(
		        mesh, ReadMaterial("version: 1\nprogram: mesh\nparameters:\n" + parameters, "pane"),
		        "pane"));
	};
	const std::string blended = "  - {name: alphaBlend, value: [1, 0, 0, 0]}\n";
	const std::string black = "  - {name: baseColor, value: [0, 0, 0, 0.5]}\n";
	CHECK_FALSE(tints("  - {name: baseColor, value: [1, 1, 1, 0.5]}\n"));
	CHECK(tints(blended));
	CHECK(tints(blended + black));
	CHECK_FALSE(tints(blended + black + "  - {name: specular, value: [1, 1, 1, 0]}\n"));
	CHECK(tints("  - {name: transmission, value: [1, 0, 0, 0]}\n"));
	CHECK(triplanar.parameters[3].name == "triplanar");
	CHECK(unlit.parameters[0].name == "color");
	CHECK(unlit.textures[0].name == "color");

	// include/ground.glsl's places, eight of each.
	const ProgramDefinition ground = read("ground.program.yaml");
	CHECK(ground.hit == ProgramHit::Ground);
	REQUIRE(ground.parameters.size() == 29);
	REQUIRE(ground.textures.size() == 37);
	CHECK(ground.parameters[0].name == "ground");
	for (std::size_t index = 0; index < 8; ++index)
	{
		CAPTURE(index);
		const std::string material = std::to_string(index);
		CHECK(ground.parameters[2 + 2 * index].name == "layer" + material);
		CHECK(ground.parameters[3 + 2 * index].name == "tint" + material);
		CHECK(ground.textures[index].name == "color" + material);
		CHECK(ground.textures[8 + index].name == "normal" + material);
		CHECK(ground.textures[16 + index].name == "orm" + material);
	}
	CHECK(ground.textures[24].name == "weights0");
	CHECK(ground.textures[25].name == "weights1");
	CHECK(ground.parameters[18].name == "road");
	CHECK(ground.parameters[19].name == "plants");
	CHECK(ground.parameters[20].name == "shade0");
	CHECK(ground.parameters[21].name == "shade1");
	CHECK(ground.parameters[22].name == "landform");
	CHECK(ground.parameters[23].name == "rule0");
	CHECK(ground.parameters[26].name == "rule3");
	CHECK(ground.parameters[27].name == "over");
	CHECK(ground.parameters[28].name == "kinds");
	CHECK(ground.textures[31].name == "cover0");
	CHECK(ground.textures[32].name == "cover1");
	CHECK(ground.textures[33].name == "cover2");
	CHECK(ground.textures[34].name == "heights");
	CHECK(ground.textures[35].name == "overColor");
	CHECK(ground.textures[36].name == "overNormal");
	CHECK(ground.textures[26].name == "road");
	CHECK(ground.textures[27].name == "roadColor");
	CHECK(ground.textures[28].name == "roadNormal");
	CHECK(ground.textures[29].name == "roadOrm");
	CHECK(ground.textures[30].name == "far");
}


TEST_CASE("Material: a texture laid by the metre has its repeats of the parameter its slot names")
{
	const std::string file =
	    "version: 1\nstreams: true\nparameters:\n  - {name: laid, default: [0.5, 9, 9, 9]}\n"
	    "textures:\n  - {name: stones, repeats: laid}\n  - {name: trim}\n";
	const ProgramDefinition program = ReadProgram(file, "laid.program.yaml");
	CHECK(ResolveDefaults(program).repeats[0] == 0.5f);
	const MaterialDefinition material = ReadMaterial(
	    "version: 1\nprogram: laid\nparameters:\n  - {name: laid, value: [0.25, 0, 0, 0]}\n",
	    "stones.material.yaml");
	const ResolvedMaterial resolved = ResolveMaterial(program, material, "stones.material.yaml");
	CHECK(resolved.repeats[0] == 0.25f);
	CHECK(resolved.repeats[1] == 0.0f);

	std::string misspelt = file;
	misspelt.replace(misspelt.find("repeats: laid"), 13, "repeats: lain");
	CHECK_THROWS_WITH_AS(
	    ReadProgram(misspelt, "laid.program.yaml"), doctest::Contains("repeats by no parameter"),
	    FormatError);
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
	    doctest::Contains("parameter 18 as 'alphaTest'"), FormatError);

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


// Against the colours of black bodies as Mitchell Charity tabulates them for sRGB.
TEST_CASE("Material: a black body glows from red through white to blue")
{
	const auto near = [](float kelvin, glm::vec3 color)
	{
		CAPTURE(kelvin);
		const glm::vec3 found = BlackBodyColor(kelvin);
		for (glm::length_t channel = 0; channel < 3; ++channel)
			CHECK(found[channel] == doctest::Approx(color[channel]).epsilon(0.05).scale(1.0));
	};
	near(1000.0f, {1.0f, 0.04f, 0.0f});
	near(2000.0f, {1.0f, 0.25f, 0.006f});
	near(6500.0f, {1.0f, 0.95f, 0.98f});
	near(10000.0f, {0.6f, 0.71f, 1.0f});
}


TEST_CASE("Material: a particle's sheet is whole frames that fit in it, and shows a picture")
{
	const ProgramDefinition program = ReadProgram(
	    Jettison::Core::ReadTextFile(
	        std::filesystem::path{JETTISON_ASSET_SOURCE_DIR} / "shaders" / "particle.program.yaml"),
	    "particle.program.yaml");
	CHECK(program.particles);
	const auto resolve = [&](const std::string &sheet, const std::string &slot = "mask")
	{
		std::string text =
		    "version: 1\nprogram: particle\nparameters:\n  - {name: sheet, value: " + sheet + "}\n";
		if (!slot.empty())
			text += "textures:\n  - {slot: " + slot + ", path: textures/puff-mask.png}\n";
		return ResolveMaterial(program, ReadMaterial(text, "puff.material.yaml"), "puff.material.yaml");
	};
	CHECK(resolve("[8, 8, 64, 0]").parameters[0] == glm::vec4{8.0f, 8.0f, 64.0f, 0.0f});
	CHECK_NOTHROW(resolve("[8, 8, 61, 0.5]", "color"));
	for (const char *sheet :
	     {"[8, 8, 0, 0]", "[0, 8, 8, 0]", "[8, 8, 65, 0]", "[8, 8, 1000000, 0]", "[2.5, 2, 4, 0]",
	      "[8, 8, 7.5, 0]", "[8, 8, 64, .nan]", "[8, 8, 64, -1]", "[.inf, 8, 64, 0]"})
	{
		CAPTURE(sheet);
		CHECK_THROWS_WITH_AS(resolve(sheet), doctest::Contains("puff.material.yaml"), FormatError);
	}
	CHECK_THROWS_WITH_AS(
	    resolve("[8, 8, 64, 0]", ""), doctest::Contains("neither a mask nor a color"), FormatError);

	// Frames that are volumes have whole tiles, a height, a depth, and heats to hold.
	const auto deep = [&](const std::string &volume, const std::string &rest)
	{
		return ResolveMaterial(
		    program,
		    ReadMaterial(
		        "version: 1\nprogram: particle\nparameters:\n  - {name: volume, value: " + volume +
		            "}\n" + rest,
		        "deep.material.yaml"),
		    "deep.material.yaml");
	};
	const std::string held = "textures:\n  - {slot: mask, path: textures/deep-mask.png}\n";
	const std::string heats = held + "heat:\n  - {at: 1, kelvin: 1900, nits: 9}\n";
	CHECK(deep("[4, 3, 0.6, 0.1]", heats).parameters[3] == glm::vec4{4.0f, 3.0f, 0.6f, 0.1f});
	CHECK_NOTHROW(deep("[0, 0, 1, 0.1]", held));
	for (const char *volume :
	     {"[4, 0, 1, 0.1]", "[1.5, 2, 1, 0.1]", "[4, 3, 0, 0.1]", "[4, 3, 1.5, 0.1]", "[4, 3, 1, 0]"})
	{
		CAPTURE(volume);
		CHECK_THROWS_WITH_AS(deep(volume, heats), doctest::Contains("deep.material.yaml"), FormatError);
	}
	CHECK_THROWS_WITH_AS(
	    deep("[4, 3, 1, 0.1]", held), doctest::Contains("so it has a heat and a mask"), FormatError);

	// What each heat looks like: between the stops by their light, from none below the first.
	const auto heated = [&](const std::string &heat)
	{
		return ResolveMaterial(
		    program,
		    ReadMaterial(
		        "version: 1\nprogram: particle\ntextures:\n  - {slot: mask, path: "
		        "textures/puff-mask.png}\n" +
		            heat,
		        "flame.material.yaml"),
		    "flame.material.yaml");
	};
	CHECK(heated("").heat.empty());
	CHECK(heated("").parameters[2].y == 0.0f);
	const ResolvedMaterial flame = heated(
	    "heat:\n  - {at: 0.2, color: [1, 0, 0], nits: 30}\n  - {at: 1, color: [1, 1, 0], nits: 100}\n");
	REQUIRE(flame.heat.size() == 2 * kHeatSteps);
	CHECK(flame.parameters[2].y == 1.0f);
	CHECK(flame.heat[0] == glm::vec4{0.0f});
	CHECK(flame.heat[1].r == doctest::Approx(10.0));
	CHECK(flame.heat[3].r == doctest::Approx(30.0));
	CHECK(flame.heat[9].r == doctest::Approx(65.0));
	CHECK(flame.heat[9].g == doctest::Approx(50.0));
	CHECK(flame.heat[15] == glm::vec4{100.0f, 100.0f, 0.0f, 0.0f});
	CHECK(
	    std::equal(
	        flame.heat.begin(), flame.heat.begin() + kHeatSteps, flame.heat.begin() + kHeatSteps));
	const ResolvedMaterial burner = heated(
	    "heat:\n  - {at: 1, color: [0, 0, 1], nits: 9}\nheatEnd:\n  - {kelvin: 2000, nits: 9}\n");
	CHECK(burner.heat[kHeatSteps - 1] == glm::vec4{0.0f, 0.0f, 9.0f, 0.0f});
	CHECK(burner.heat.back() == glm::vec4{BlackBodyColor(2000.0f) * 9.0f, 0.0f});
	for (const char *heat :
	     {"heat:\n  - {at: 1.5, kelvin: 1900, nits: 9}\n",
	      "heat:\n  - {at: .nan, kelvin: 1900, nits: 9}\n",
	      "heat:\n  - {at: 0.5, kelvin: 1900, nits: 9}\n  - {at: 0.5, kelvin: 2000, nits: 9}\n",
	      "heat:\n  - {nits: 9}\n", "heat:\n  - {kelvin: 1900, color: [1, 1, 1], nits: 9}\n",
	      "heat:\n  - {kelvin: 20, nits: 9}\n", "heat:\n  - {kelvin: 1900, nits: -1}\n",
	      "heat:\n  - {color: [1, .inf, 0], nits: 1}\n", "heatEnd:\n  - {kelvin: 1900, nits: 9}\n"})
	{
		CAPTURE(heat);
		CHECK_THROWS_WITH_AS(heated(heat), doctest::Contains("flame.material.yaml"), FormatError);
	}

	// What the renderer reads by place is held to its places.
	CHECK_THROWS_WITH_AS(
	    ReadProgram("version: 1\nparticles: true\n", "bare.program.yaml"),
	    doctest::Contains("'bare.program.yaml'"), FormatError);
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
	unknownSlot.textures.push_back({"occlusion", "textures/ao.png", {}, {}});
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


TEST_CASE("Material: a slot names a screen in place of a file, black until a draw has one to show")
{
	const ProgramDefinition program = ReadProgram(
	    "version: 1\nparameters:\n  - name: baseColor\n    default: [1, 1, 1, 1]\n  - name: emissive\n"
	    "    default: [0, 0, 0, 0]\ntextures:\n  - name: baseColor\n    fallback: White\n"
	    "  - name: emissive\n    fallback: White\n",
	    "lit.program.yaml");
	const auto withTexture = [](const std::string &texture)
	{ return "version: 1\nprogram: lit\ntextures:\n  - " + texture + "\n"; };
	const MaterialDefinition material =
	    ReadMaterial(withTexture("{slot: emissive, screen: left, uv: panel}"), "left.material.yaml");
	CHECK(ReadMaterial(WriteMaterial(material), "again").textures.at(0).screen == "left");

	const ResolvedMaterial resolved = ResolveMaterial(program, material, "left.material.yaml");
	REQUIRE(resolved.screen);
	CHECK(resolved.screen->place == "left");
	CHECK(resolved.screen->binding == 1);
	CHECK(resolved.screen->parameter == 1);
	CHECK(resolved.textures[1].empty());
	CHECK(resolved.fallbacks[1] == TextureFallback::Black);
	CHECK(resolved.fallbacks[0] == TextureFallback::White);

	// It is read through a set of the mesh's, as a texture is.
	const std::vector<std::string> roles{"unique", "panel"};
	const MaterialSets sets = ResolveSets(resolved, roles, {}, "left.material.yaml");
	CHECK(sets.slotSets[1] == 1);
	CHECK(sets.slotSets[0] == MaterialSets::kNoSet);

	CHECK_THROWS_WITH(
	    ReadMaterial(withTexture("{slot: baseColor, screen: left}"), "base"),
	    doctest::Contains("'baseColor' names a screen, which only 'emissive' can"));
	CHECK_THROWS_WITH(
	    ReadMaterial(withTexture("{slot: emissive, screen: left, path: textures/a.png}"), "both"),
	    doctest::Contains("names a file and a screen"));
	CHECK_THROWS_WITH(
	    ReadMaterial(withTexture("{slot: emissive}"), "neither"),
	    doctest::Contains("names no file and no screen"));
	const ProgramDefinition dark = ReadProgram(
	    "version: 1\ntextures:\n  - name: emissive\n    fallback: White\n", "dark.program.yaml");
	CHECK_THROWS_WITH(
	    ResolveMaterial(dark, material, "left.material.yaml"),
	    doctest::Contains("has no parameter 'emissive'"));
}


TEST_CASE("Material: time-driven values follow their waves")
{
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


TEST_CASE("Material: held down, a glow's colour, nits and strength are eased as one light")
{
	const ProgramDefinition program = ReadProgram(
	    "version: 1\nparameters:\n  - name: emissive\n    default: [0, 0, 0, 0]\n"
	    "  - name: emissiveStrength\n    default: [1, 0, 0, 0]\n",
	    "glow.program.yaml");
	const auto resolve = [&](const std::string &animated)
	{
		return ResolveMaterial(
		    program, ReadMaterial("version: 1\nprogram: glow\nanimated:\n" + animated, "glow"), "glow");
	};
	const std::string square = "    wave: Square\n    period: 0.3333333333333333\n";

	// White of no nits and black of many, and nits with no strength and strength with no nits.
	for (const ResolvedMaterial &dark :
	     {resolve(
	          "  - name: emissive\n" + square + "    from: [1, 1, 1, 0]\n    to: [0, 0, 0, 2400]\n"),
	      resolve(
	          "  - name: emissive\n" + square + "    from: [1, 1, 1, 1000]\n    to: [1, 1, 1, 0]\n" +
	          "  - name: emissiveStrength\n" + square +
	          "    from: [0, 0, 0, 0]\n    to: [2, 0, 0, 0]\n")})
		for (int frame = 0; frame < 120; ++frame)
		{
			const double time = frame / 60.0;
			for (const bool calm : {false, true})
			{
				std::vector<glm::vec4> at;
				EvaluateParameters(dark, time, at, calm);
				CAPTURE(calm);
				CHECK(glm::vec3{at[0]} * at[0].a * at[1].x == glm::vec3{0.0f});
			}
		}
}


TEST_CASE("Material: a material file sets the glTF extensions' parameters and textures by name")
{
	const std::filesystem::path assets{JETTISON_ASSET_SOURCE_DIR};
	const ProgramDefinition program =
	    ReadProgram(Jettison::Core::ReadTextFile(assets / "shaders" / "mesh.program.yaml"), "mesh");

	// A material that sets none has the glTF specification's defaults, as before.
	const ResolvedMaterial defaults = ResolveDefaults(program);
	REQUIRE(defaults.parameters.size() == 29);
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
	CHECK(filled == 11);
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
	    ReadProgram(Jettison::Core::ReadTextFile(assets / "shaders" / "mesh.program.yaml"), "mesh");
	REQUIRE(program.textures.size() > kNormalSlot);
	CHECK(program.textures[kNormalSlot].name == "normal");
	REQUIRE(program.parameters.size() > kNormalSlot);
	CHECK(program.parameters[kNormalSlot].name == "normalScale");
	CHECK(program.parameters[kNormalSlot].defaultValue.x == 1.0f);

	const ResolvedMaterial resolved = ResolveDefaults(program);
	CHECK(resolved.textures[kNormalSlot].empty());
	CHECK(resolved.fallbacks[kNormalSlot] == TextureFallback::FlatNormal);
}
