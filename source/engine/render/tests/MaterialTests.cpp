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

	// Soft coverage is the alpha times its gain, whatever the pixel; the prepass lays what is all but
	// whole, and the fringe is blended.
	CHECK(Glsl::SoftCoverageOf(0.0f, 2.0f) == 0.0f);
	CHECK(Glsl::SoftCoverageOf(0.2f, 2.0f) == doctest::Approx(0.4));
	CHECK(Glsl::SoftCoverageOf(0.6f, 2.0f) == 1.0f);
	constexpr glm::vec2 kSoft{0.33f, 2.0f};
	constexpr float kNear = 0.0005f;
	CHECK(Glsl::LaidCoverage(1.0f, kSoft, kNear) == 1.0f);
	CHECK(Glsl::LaidCoverage(0.9f, kSoft, kNear) == 0.0f);
	CHECK(Glsl::LaidCoverage(0.4f, {0.5f, 0.0f}, kNear) == 0.4f);
	CHECK(Glsl::FringeCoverage(0.9f, 0.0f, kNear) == doctest::Approx(0.9));
	CHECK(Glsl::FringeCoverage(0.96f, 0.0f, kNear) == 0.0f);
	CHECK(Glsl::FringeCoverage(0.04f, 0.05f, kNear) == 0.0f);

	// Far off, what is half there is laid, and there is no fringe: a draw of it alone is left out.
	const float half = (Glsl::kFringeFades + Glsl::kFringeEnds) / 2.0f;
	CHECK(Glsl::FringeCoverage(0.4f, 0.0f, half) == doctest::Approx(0.2));
	CHECK(Glsl::LaidCoverage(0.51f, kSoft, Glsl::kFringeEnds) == 1.0f);
	CHECK(Glsl::FringeCoverage(0.49f, 0.0f, Glsl::kFringeEnds) == 0.0f);

	// A strand thinner than a ray stops its share of it; what a cutoff cuts out stops all or none.
	CHECK(Glsl::StoppedShare(0.02f, kSoft) == 0.0f);
	CHECK(Glsl::StoppedShare(0.2375f, kSoft) == doctest::Approx(0.5));
	CHECK(Glsl::StoppedShare(0.46f, kSoft) == 1.0f);
	CHECK(Glsl::StoppedShare(0.49f, {0.5f, 0.0f}) == 0.0f);
	CHECK(Glsl::StoppedShare(0.5f, {0.5f, 0.0f}) == 1.0f);
}
