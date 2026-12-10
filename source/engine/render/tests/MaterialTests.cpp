#include <jettison/geometry/Material.h>

#include <jettison/core/File.h>

#include <doctest/doctest.h>

#include <glm/glm.hpp>

#include <filesystem>
#include <string>

using namespace Jettison::Geometry;

// The shaders' own source, as C++: the coverage every masked pass computes.
namespace Glsl
{
using namespace glm;

// GLSL's qualifier, which C++ evaluates as written anyway.
#define precise
#include "alpha_test.glsl"
#undef precise
} // namespace Glsl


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
		const MaterialDefinition material = ReadMaterial(
		    Jettison::Core::ReadTextFile(cooked / entry.path().lexically_relative(content)), name);

		// The engine's programs, or a fixture of the test content's (the sixteen-slot one).
		auto programPath = assets / "shaders" / (material.program + ".program.yaml");
		if (!std::filesystem::is_regular_file(programPath))
			programPath = content / "shaders" / (material.program + ".program.yaml");
		REQUIRE(std::filesystem::is_regular_file(programPath));
		const ProgramDefinition program =
		    ReadProgram(Jettison::Core::ReadTextFile(programPath), material.program);
		const ResolvedMaterial resolved = ResolveMaterial(program, material, name);
		for (const std::string &texture : resolved.textures)
			if (!texture.empty())
				CHECK(
				    std::filesystem::is_regular_file(cooked / texture)); // A PNG's KTX 2 is the cook's.
		++materials;
	}
	CHECK(materials >= 3);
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
