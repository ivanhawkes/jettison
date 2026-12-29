// The lighting includes the shaders are built from, compiled here as C++: brdf.glsl and
// tonemap.glsl are written in the subset of GLSL that GLM also accepts, so these tests run the
// source every lit program shades with, not a copy of it that could drift.
//
// The reference values are the glTF 2.0 specification's appendix B formulas, and the KHR_materials_*
// extensions' for the principled lobes, evaluated independently, in double precision, and for the
// split sum and the sheen's albedo by plain quadrature over the light's hemisphere rather than by
// importance sampling: 800 by 800 midpoints in theta and phi, which is converged to better than 1e-4
// at every roughness tested. scripts/brdf-reference.py makes them.

#include <doctest/doctest.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <numbers>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/geometry/Material.h>
#include <jettison/geometry/Tangents.h>
#include <jettison/serialise/Archive.h>

namespace Glsl
{
using namespace glm;
#include "brdf.glsl"
#include "eye.glsl"
#include "gradient_tangent.glsl"
#include "tonemap.glsl"
} // namespace Glsl

using doctest::Approx;


TEST_CASE("BRDF: GGX, Smith and Schlick give the specification's values")
{
	CHECK(Glsl::DistributionGgx(1.0f, 0.25f) == Approx(5.092958).epsilon(1e-5));
	CHECK(Glsl::DistributionGgx(0.9f, 0.5f) == Approx(0.5165482).epsilon(1e-5));

	// Head-on, the visibility term is 1 / 4 at any roughness: G is 1, and the BRDF's denominator 4.
	for (const float alpha : {0.01f, 0.3f, 1.0f})
		CHECK(Glsl::VisibilitySmithGgx(1.0f, 1.0f, alpha) == Approx(0.25).epsilon(1e-6));
	CHECK(Glsl::VisibilitySmithGgx(0.5f, 0.8f, 0.3f) == Approx(0.5808705).epsilon(1e-5));

	const glm::vec3 f0{0.04f, 0.5f, 0.9f};
	CHECK(Glsl::FresnelSchlick(f0, 1.0f) == f0);
	const glm::vec3 grazing = Glsl::FresnelSchlick(f0, 0.0f);
	CHECK(grazing.x == Approx(1.0));
	CHECK(grazing.z == Approx(1.0));
	CHECK(Glsl::FresnelSchlick(glm::vec3{0.04f}, 0.5f).y == Approx(0.07).epsilon(1e-6));
}


TEST_CASE("BRDF: GGX is normalised, its projected area integrating to one")
{
	// D is isotropic, so the integral over half vectors is one-dimensional in theta.
	for (const float alpha : {0.1f, 0.5f, 1.0f})
	{
		CAPTURE(alpha);
		constexpr int kSteps = 20000;
		const double step = glm::half_pi<double>() / kSteps;
		double integral = 0.0;
		for (int index = 0; index < kSteps; ++index)
		{
			const double theta = (index + 0.5) * step;
			integral += Glsl::DistributionGgx(static_cast<float>(std::cos(theta)), alpha) *
			            std::cos(theta) * std::sin(theta) * step * glm::two_pi<double>();
		}
		CHECK(integral == Approx(1.0).epsilon(1e-3));
	}
}


TEST_CASE("BRDF: the metallic-roughness BRDF matches the specification at a reference configuration")
{
	// Base colour (0.8, 0.6, 0.4), metallic 0.25, roughness 0.5; the view and the light on either
	// side of the normal and off its plane.
	Glsl::Surface surface{};
	surface.baseColor = glm::vec3{0.8f, 0.6f, 0.4f};
	surface.metallic = 0.25f;
	surface.roughness = 0.5f;
	const glm::vec3 normal{0.0f, 0.0f, 1.0f};
	const glm::vec3 view = glm::normalize(glm::vec3{0.3f, 0.0f, 1.0f});
	const glm::vec3 light = glm::normalize(glm::vec3{-0.5f, 0.2f, 1.0f});
	const glm::vec3 reflected = Glsl::EvaluateBrdf(surface, normal, view, light);
	CHECK(reflected.x == Approx(0.3279330).epsilon(1e-4));
	CHECK(reflected.y == Approx(0.2587272).epsilon(1e-4));
	CHECK(reflected.z == Approx(0.1853177).epsilon(1e-4));

	// Nothing from behind the surface.
	CHECK(Glsl::EvaluateBrdf(surface, normal, view, -light) == glm::vec3{0.0f});

	// And reciprocal: the BRDF itself, the result over n.l, is the same with view and light swapped.
	const glm::vec3 swapped = Glsl::EvaluateBrdf(surface, normal, light, view);
	const glm::vec3 forward = reflected / glm::dot(normal, light);
	const glm::vec3 backward = swapped / glm::dot(normal, view);
	CHECK(forward.x == Approx(backward.x).epsilon(1e-4));
	CHECK(forward.z == Approx(backward.z).epsilon(1e-4));
}


TEST_CASE("BRDF: the split sum's lookup table integrates the specular lobe")
{
	constexpr unsigned kSamples = 1024;

	// A mirror reflects along one direction, so the scale and bias are Schlick's weights at n.v.
	const glm::vec2 mirror = Glsl::IntegrateSpecularBrdf(0.5f, 0.0f, kSamples);
	CHECK(mirror.x == Approx(0.96875).epsilon(1e-4));
	CHECK(mirror.y == Approx(0.03125).epsilon(1e-4));

	struct Reference
	{
		float nDotV;
		float roughness;
		double scale;
		double bias;
	};
	for (const Reference reference : {
	         Reference{0.5f, 0.5f, 0.8349166, 0.0223474},
	         Reference{0.25f, 0.75f, 0.7165086, 0.0279484},
	         Reference{0.9f, 0.3f, 0.9893175, 0.0001064},
	         Reference{0.7f, 1.0f, 0.3779877, 0.0009004},
	     })
	{
		CAPTURE(reference.nDotV);
		CAPTURE(reference.roughness);
		const glm::vec2 integrated =
		    Glsl::IntegrateSpecularBrdf(reference.nDotV, reference.roughness, kSamples);
		CHECK(integrated.x == Approx(reference.scale).epsilon(0.005));
		CHECK(integrated.y == Approx(reference.bias).epsilon(0.002).scale(1.0));
	}
}


TEST_CASE("BRDF: the samplers draw what the bake passes take them to")
{
	// The Hammersley set's second coordinate is the index's bits reversed.
	CHECK(Glsl::Hammersley(1u, 4u) == glm::vec2{0.25f, 0.5f});
	CHECK(Glsl::Hammersley(3u, 4u) == glm::vec2{0.75f, 0.75f});
	CHECK(Glsl::Hammersley(2u, 8u).y == 0.25f);
	for (unsigned index = 0; index < 64; ++index)
	{
		const glm::vec2 xi = Glsl::Hammersley(index, 64u);
		CHECK(glm::length(Glsl::ImportanceSampleGgx(xi, 0.4f)) == Approx(1.0).epsilon(1e-5));
		const glm::vec3 cosine = Glsl::ImportanceSampleCosine(xi);
		CHECK(glm::length(cosine) == Approx(1.0).epsilon(1e-5));
		CHECK(cosine.z >= 0.0f);
	}

	// A mirror's half vectors are the normal.
	CHECK(Glsl::ImportanceSampleGgx(glm::vec2{0.3f, 0.7f}, 0.0f).z == Approx(1.0));
}


TEST_CASE("Tonemap: PBR Neutral keeps colours below its knee and compresses what is above it")
{
	// Black stays black, and below the knee a colour is itself less the 0.04 offset.
	CHECK(Glsl::TonemapPbrNeutral(glm::vec3{0.0f}) == glm::vec3{0.0f});
	const glm::vec3 grey = Glsl::TonemapPbrNeutral(glm::vec3{0.5f});
	CHECK(grey.x == Approx(0.46));
	const glm::vec3 red = Glsl::TonemapPbrNeutral(glm::vec3{0.6f, 0.2f, 0.1f});
	CHECK(red.x == Approx(0.56));
	CHECK(red.y == Approx(0.16));
	CHECK(red.z == Approx(0.06));

	// Brighter is brighter, all the way up, and never past white.
	float last = 0.0f;
	for (float value = 0.01f; value < 10000.0f; value *= 1.5f)
	{
		CAPTURE(value);
		const glm::vec3 mapped = Glsl::TonemapPbrNeutral(glm::vec3{value});
		CHECK(mapped.x > last);
		CHECK(mapped.x < 1.0f);
		last = mapped.x;
	}
	CHECK(last > 0.999f);

	// A saturated highlight is pulled towards white rather than clipped to its hue.
	const glm::vec3 hot = Glsl::TonemapPbrNeutral(glm::vec3{40.0f, 4.0f, 0.4f});
	CHECK(hot.x < 1.0f);
	CHECK(hot.z > 0.1f);
}


TEST_CASE("BRDF: a lit particle's phase law is a Lambertian sphere's disc, averaged")
{
	// The sphere's visible disc, by brute force: each point of its viewer-facing hemisphere shows
	// albedo / pi times the irradiance it gets, max(n.l, 0) under light of irradiance one, weighted
	// by its projected area n.v, over the disc's area pi. In units of 1 / pi, the mean is the
	// integral of max(n.l, 0) n.v over the hemisphere, over pi.
	const auto bruteForce = [](double phase)
	{
		const glm::dvec3 toViewer{0.0, 0.0, 1.0};
		const glm::dvec3 toLight{std::sin(phase), 0.0, std::cos(phase)};
		constexpr int kSteps = 400;
		double sum = 0.0;
		for (int i = 0; i < kSteps; ++i)
			for (int j = 0; j < 2 * kSteps; ++j)
			{
				const double theta = (i + 0.5) / kSteps * glm::half_pi<double>();
				const double phi = (j + 0.5) / (2 * kSteps) * glm::two_pi<double>();
				const glm::dvec3 normal{
				    std::sin(theta) * std::cos(phi), std::sin(theta) * std::sin(phi), std::cos(theta)};
				const double area = std::sin(theta) * (glm::half_pi<double>() / kSteps) *
				                    (glm::two_pi<double>() / (2 * kSteps));
				sum += std::max(glm::dot(normal, toLight), 0.0) * glm::dot(normal, toViewer) * area;
			}
		return sum / glm::pi<double>();
	};
	CHECK(Glsl::LambertSpherePhase(1.0f) == Approx(2.0 / 3.0).epsilon(1e-5));
	CHECK(Glsl::LambertSpherePhase(-1.0f) == Approx(0.0).epsilon(1e-6));
	for (const double phase : {0.3, 1.0, 1.5707963, 2.4})
		CHECK(
		    Glsl::LambertSpherePhase(static_cast<float>(std::cos(phase))) ==
		    Approx(bruteForce(phase)).epsilon(1e-3));
}


namespace
{
// The reference configuration of the metallic-roughness case, with the lobes given.
glm::vec3 EvaluateReference(const Glsl::Lobes &lobes, bool behind = false)
{
	Glsl::Surface surface{};
	surface.baseColor = glm::vec3{0.8f, 0.6f, 0.4f};
	surface.metallic = 0.25f;
	surface.roughness = 0.5f;
	const glm::vec3 normal{0.0f, 0.0f, 1.0f};
	const glm::vec3 view = glm::normalize(glm::vec3{0.3f, 0.0f, 1.0f});
	const glm::vec3 light = glm::normalize(glm::vec3{-0.5f, 0.2f, 1.0f});
	return Glsl::EvaluatePrincipled(surface, lobes, normal, view, behind ? -light : light);
}


void CheckColour(const glm::vec3 &value, const glm::vec3 &reference)
{
	CHECK(value.x == Approx(reference.x).epsilon(1e-4));
	CHECK(value.y == Approx(reference.y).epsilon(1e-4));
	CHECK(value.z == Approx(reference.z).epsilon(1e-4));
}
} // namespace


TEST_CASE("BRDF: the IOR and the specular extension set a dielectric's reflectance")
{
	CHECK(Glsl::IorF0(1.5f) == Approx(0.04).epsilon(1e-6));
	CHECK(Glsl::IorF0(2.0f) == Approx(1.0 / 9.0).epsilon(1e-6));

	// The default lobes are the metallic-roughness model's to the bit.
	CHECK(Glsl::DielectricF0(1.5f, glm::vec3{1.0f}, 1.0f).y == Approx(0.04).epsilon(1e-6));
	CHECK(
	    EvaluateReference(Glsl::NoLobes()) ==
	    Glsl::EvaluateBrdf(
	        {glm::vec3{0.8f, 0.6f, 0.4f}, 0.25f, 0.5f}, glm::vec3{0.0f, 0.0f, 1.0f},
	        glm::normalize(glm::vec3{0.3f, 0.0f, 1.0f}), glm::normalize(glm::vec3{-0.5f, 0.2f, 1.0f})));

	// The tint is capped at one before the level scales it.
	CHECK(Glsl::DielectricF0(1.5f, glm::vec3{30.0f}, 0.5f).x == Approx(0.5));

	// IOR 1.8, the specular colour (1, 0.5, 0.25) at level 0.7.
	Glsl::Lobes lobes = Glsl::NoLobes();
	lobes.mask = Glsl::kLobeSpecular;
	lobes.dielectricF0 = Glsl::DielectricF0(1.8f, glm::vec3{1.0f, 0.5f, 0.25f}, 0.7f);
	lobes.dielectricF90 = 0.7f;
	CheckColour(EvaluateReference(lobes), {0.3368643, 0.2524121, 0.1702983});
}


TEST_CASE("BRDF: anisotropic GGX gives the extension's values, and GGX where it is isotropic")
{
	CHECK(
	    Glsl::DistributionGgxAnisotropic(0.9f, 0.3f, 0.2f, 0.6f, 0.25f) ==
	    Approx(0.7342789).epsilon(1e-5));
	CHECK(
	    Glsl::VisibilitySmithGgxAnisotropic(0.5f, 0.8f, 0.3f, -0.2f, 0.4f, 0.1f, 0.6f, 0.25f) ==
	    Approx(0.5848599).epsilon(1e-5));

	// The half vector (0.3, 0.2, n.h) at unit length, and the view and light on either side.
	const float nDotH = std::sqrt(1.0f - 0.13f);
	CHECK(
	    Glsl::DistributionGgxAnisotropic(nDotH, 0.3f, 0.2f, 0.4f, 0.4f) ==
	    Approx(Glsl::DistributionGgx(nDotH, 0.4f)).epsilon(1e-5));
	const float nDotV = std::sqrt(1.0f - 0.25f - 0.04f);
	const float nDotL = std::sqrt(1.0f - 0.01f - 0.36f);
	CHECK(
	    Glsl::VisibilitySmithGgxAnisotropic(nDotL, nDotV, 0.5f, 0.2f, -0.1f, 0.6f, 0.3f, 0.3f) ==
	    Approx(Glsl::VisibilitySmithGgx(nDotL, nDotV, 0.3f)).epsilon(1e-5));

	// Strength 0.6 along the tangent (1, 0, 0) at the reference configuration.
	Glsl::Lobes lobes = Glsl::NoLobes();
	lobes.mask = Glsl::kLobeAnisotropy;
	lobes.anisotropy = 0.6f;
	lobes.anisotropyDirection = glm::vec3{1.0f, 0.0f, 0.0f};
	CheckColour(EvaluateReference(lobes), {0.2373775, 0.1878575, 0.1341338});

	// The image-based lighting's bent normal: none at no strength.
	const glm::vec3 normal{0.0f, 0.0f, 1.0f};
	const glm::vec3 view = glm::normalize(glm::vec3{0.3f, 0.0f, 1.0f});
	const glm::vec3 bitangent{0.0f, 1.0f, 0.0f};
	const glm::vec3 bent = Glsl::AnisotropicBentNormal(normal, view, bitangent, 0.8f, 0.3f);
	CHECK(bent.x == Approx(0.2769996).epsilon(1e-4));
	CHECK(bent.y == Approx(0.0).scale(1.0));
	CHECK(bent.z == Approx(0.9608700).epsilon(1e-4));
	CHECK(
	    glm::length(Glsl::AnisotropicBentNormal(normal, view, bitangent, 0.0f, 0.3f) - normal) < 1e-6f);
}


TEST_CASE("BRDF: the sheen's Charlie distribution and visibility give the extension's values")
{
	CHECK(Glsl::DistributionCharlie(0.3f, 0.5f) == Approx(0.7907773).epsilon(1e-5));
	CHECK(Glsl::DistributionCharlie(0.8f, 1.0f) == Approx(0.2864789).epsilon(1e-5));
	CHECK(Glsl::VisibilitySheen(0.5f, 0.8f, 0.5f) == Approx(0.2245635).epsilon(1e-4));
	CHECK(Glsl::VisibilitySheen(0.2f, 0.3f, 0.9f) == Approx(0.7743228).epsilon(1e-4));

	// Normalised, its projected area integrating to one, as GGX's does.
	for (const float roughness : {0.3f, 0.6f, 1.0f})
	{
		CAPTURE(roughness);
		constexpr int kSteps = 20000;
		const double step = glm::half_pi<double>() / kSteps;
		double integral = 0.0;
		for (int index = 0; index < kSteps; ++index)
		{
			const double theta = (index + 0.5) * step;
			integral += Glsl::DistributionCharlie(static_cast<float>(std::cos(theta)), roughness) *
			            std::cos(theta) * std::sin(theta) * step * glm::two_pi<double>();
		}
		CHECK(integral == Approx(1.0).epsilon(1e-3));
	}

	// The colour (0.9, 0.3, 0.5) at roughness 0.4, over a base it leaves 0.8 of.
	Glsl::Lobes lobes = Glsl::NoLobes();
	lobes.mask = Glsl::kLobeSheen;
	lobes.sheenColor = glm::vec3{0.9f, 0.3f, 0.5f};
	lobes.sheenRoughness = 0.4f;
	lobes.sheenScaling = 0.8f;
	CheckColour(EvaluateReference(lobes), {0.2623469, 0.2069820, 0.1482544});

	// Its albedo, the lookup table's third channel, against the quadrature.
	constexpr unsigned kSamples = 1024;
	for (const auto [nDotV, roughness, albedo] :
	     {std::tuple{0.5f, 0.5f, 0.1878542}, std::tuple{0.9f, 0.3f, 0.0054804},
	      std::tuple{0.2f, 1.0f, 0.5727959}, std::tuple{0.7f, 0.8f, 0.2203656}})
	{
		CAPTURE(nDotV);
		CAPTURE(roughness);
		CHECK(
		    Glsl::IntegrateSheenBrdf(nDotV, roughness, kSamples) ==
		    Approx(albedo).epsilon(0.005).scale(1.0));
	}
}


TEST_CASE("BRDF: the clear coat lies over the base by its Fresnel term at its own normal")
{
	// A coat of 0.8 at roughness 0.2, its normal tilted from the base's.
	Glsl::Lobes lobes = Glsl::NoLobes();
	lobes.mask = Glsl::kLobeClearcoat;
	lobes.clearcoat = 0.8f;
	lobes.clearcoatRoughness = 0.2f;
	lobes.clearcoatNormal = glm::normalize(glm::vec3{0.1f, 0.0f, 1.0f});
	CheckColour(EvaluateReference(lobes), {0.3196571, 0.2526659, 0.1816055});
	CHECK(EvaluateReference(lobes, true) == glm::vec3{0.0f});

	// No coat is the base.
	lobes.clearcoat = 0.0f;
	CheckColour(EvaluateReference(lobes), {0.3279330, 0.2587272, 0.1853177});
}


TEST_CASE("BRDF: multiple scattering is compensated, a white mirror keeping all its light")
{
	constexpr unsigned kSamples = 1024;

	// The compensation scales the specular lobe alone.
	Glsl::Lobes lobes = Glsl::NoLobes();
	lobes.energyCompensation = glm::vec3{1.1f, 1.2f, 1.3f};
	CheckColour(EvaluateReference(lobes), {0.3477785, 0.2897898, 0.2189690});

	// A white metal at roughness 1 loses well over half its light to single scattering, and the
	// compensation gives it back; a smooth one loses none, and is not changed.
	for (const auto [nDotV, roughness] : {std::pair{0.7f, 1.0f}, std::pair{0.3f, 0.6f}})
	{
		CAPTURE(nDotV);
		const glm::vec2 split = Glsl::IntegrateSpecularBrdf(nDotV, roughness, kSamples);
		const float albedo = split.x + split.y;
		CHECK(albedo < 0.9f);
		const glm::vec3 white = Glsl::EnergyCompensation(glm::vec3{1.0f}, albedo);
		CHECK(albedo * white.x == Approx(1.0).epsilon(1e-6));
	}
	const glm::vec2 mirror = Glsl::IntegrateSpecularBrdf(0.5f, 0.0f, kSamples);
	CHECK(Glsl::EnergyCompensation(glm::vec3{1.0f}, mirror.x + mirror.y).x == Approx(1.0));

	// A dielectric's is small: a few percent at the roughest.
	const glm::vec2 rough = Glsl::IntegrateSpecularBrdf(0.7f, 1.0f, kSamples);
	CHECK(Glsl::EnergyCompensation(glm::vec3{0.04f}, rough.x + rough.y).x < 1.1f);
}


TEST_CASE("BRDF: the default program's variants are the lobes, in brdf.glsl's bits, then the wrinkles")
{
	const Jettison::Geometry::ProgramDefinition program = Jettison::Geometry::ReadProgram(
	    Jettison::Core::ReadTextFile(
	        std::filesystem::path{JETTISON_ASSET_SOURCE_DIR} / "shaders" / "mesh.program.yaml"),
	    "mesh");
	REQUIRE(program.variants.size() == 13);
	const auto bit = [&](std::size_t variant) { return 1u << variant; };
	CHECK(program.variants[0].name == "specular");
	CHECK(bit(0) == Glsl::kLobeSpecular);
	CHECK(program.variants[1].name == "clearcoat");
	CHECK(bit(1) == Glsl::kLobeClearcoat);
	CHECK(program.variants[2].name == "sheen");
	CHECK(bit(2) == Glsl::kLobeSheen);
	CHECK(program.variants[3].name == "anisotropy");
	CHECK(bit(3) == Glsl::kLobeAnisotropy);
	CHECK(program.variants[4].name == "transmission");
	CHECK(bit(4) == Glsl::kLobeTransmission);

	// Transmission alone makes a material refractive, drawn over the opaque copy.
	using Jettison::Geometry::ProgramBlend;
	CHECK(Jettison::Geometry::BlendOf(program, 0) == ProgramBlend::Opaque);
	CHECK(Jettison::Geometry::BlendOf(program, Glsl::kLobeSheen) == ProgramBlend::Opaque);
	CHECK(
	    Jettison::Geometry::BlendOf(program, Glsl::kLobeTransmission | Glsl::kLobeClearcoat) ==
	    ProgramBlend::Refractive);

	// Then the wrinkles, mesh.frag's kVariantWrinkles, at the slots and parameter it reads them by.
	CHECK(program.variants[5].name == "wrinkles");
	CHECK(program.textures.at(14).name == "wrinkle0");
	CHECK(program.textures.at(17).name == "wrinkleMask0");
	CHECK(program.textures.at(26).name == "wrinkleMask9");
	CHECK(program.textures.at(27).name == "wrinkleColor0");
	CHECK(program.textures.size() == 32);
	CHECK(program.parameters.at(13).name == "wrinkleMapMasks");

	// The field's meaning changed (masks to maps, to mask bits to a map), so its old name is no longer
	// the program's: a material still giving it is refused rather than read as the new encoding.
	Jettison::Geometry::MaterialDefinition oldKey;
	oldKey.program = "mesh";
	oldKey.parameters.push_back({"wrinkleMasks", glm::vec4{1.0f}});
	using Jettison::Serialise::FormatError;
	CHECK_THROWS_AS(Jettison::Geometry::ResolveMaterial(program, oldKey, "old-key"), FormatError);

	// Then pre-integrated skin, a lobe again, by mesh.frag's kSkin parameter.
	CHECK(program.variants[6].name == "skin");
	CHECK(bit(6) == Glsl::kLobeSkin);
	CHECK(program.parameters.at(14).name == "skin");
	CHECK(Jettison::Geometry::BlendOf(program, Glsl::kLobeSkin) == ProgramBlend::Opaque);

	// Then the eye, mesh.frag's kVariantEye, by its kIris and kLimbus parameters, and glTF's BLEND, its
	// kVariantAlphaBlend, which alone makes a material transparent.
	CHECK(program.variants[7].name == "eye");
	CHECK(program.parameters.at(15).name == "iris");
	CHECK(program.parameters.at(16).name == "limbus");
	CHECK(program.variants[8].name == "alphaBlend");
	CHECK(Jettison::Geometry::BlendOf(program, bit(7)) == ProgramBlend::Opaque);
	CHECK(Jettison::Geometry::BlendOf(program, bit(8) | Glsl::kLobeSkin) == ProgramBlend::Transparent);

	// Blended and letting light through, it blends, and still reads the opaque copy.
	using Jettison::Geometry::ReadsOpaqueCopy;
	CHECK(
	    Jettison::Geometry::BlendOf(program, bit(8) | Glsl::kLobeTransmission) ==
	    ProgramBlend::Transparent);
	CHECK(ReadsOpaqueCopy(program, bit(8) | Glsl::kLobeTransmission));
	CHECK(ReadsOpaqueCopy(program, Glsl::kLobeTransmission));
	CHECK_FALSE(ReadsOpaqueCopy(program, bit(8)));
	CHECK_FALSE(ReadsOpaqueCopy(program, 0));

	// Then glTF's MASK, mesh.frag's kVariantAlphaTest, by alpha_test.glsl's kAlphaTestCutoff, which
	// makes a material masked, but under BLEND or transmission, whose alpha covers it already; and its
	// doubleSided, kVariantDoubleSided, which draws the back faces, but a refractive material's.
	CHECK(program.variants[9].name == "alphaTest");
	CHECK(program.parameters.at(18).name == "alphaTest");
	CHECK(program.parameters.at(0).name == "baseColor");
	CHECK(program.textures.at(0).name == "baseColor");
	CHECK(Jettison::Geometry::BlendOf(program, bit(9)) == ProgramBlend::Masked);
	CHECK(Jettison::Geometry::BlendOf(program, bit(9) | bit(8)) == ProgramBlend::Transparent);
	CHECK(
	    Jettison::Geometry::BlendOf(program, bit(9) | Glsl::kLobeTransmission) ==
	    ProgramBlend::Refractive);
	using Jettison::Geometry::DoubleSided;
	CHECK(program.variants[10].name == "doubleSided");
	CHECK_FALSE(DoubleSided(program, 0));
	CHECK_FALSE(DoubleSided(program, bit(8)));
	CHECK(DoubleSided(program, bit(10)));
	CHECK(DoubleSided(program, bit(10) | bit(8) | bit(9)));
	CHECK_FALSE(DoubleSided(program, bit(10) | Glsl::kLobeTransmission));

	// Then hair, a lobe again, by mesh.frag's kHair parameter and kHairTangentTexture slot; masked and
	// double-sided as its cards are, it is still drawn with the opaque surfaces.
	CHECK(program.variants[11].name == "hair");
	CHECK(bit(11) == Glsl::kLobeHair);
	CHECK(program.parameters.at(21).name == "hair");
	CHECK(program.textures.at(30).name == "hairTangent");
	CHECK(program.parameters.at(22).name == "skinLobes");
	CHECK(program.textures.at(31).name == "skin");
	CHECK(Jettison::Geometry::BlendOf(program, Glsl::kLobeHair) == ProgramBlend::Opaque);
	CHECK(
	    Jettison::Geometry::BlendOf(program, Glsl::kLobeHair | bit(9) | bit(10)) ==
	    ProgramBlend::Masked);

	// Last, a leaf's light through it, mesh.frag's kVariantThrough, by its kThrough parameter.
	CHECK(program.variants[12].name == "through");
	CHECK(program.parameters.at(26).name == "through");
	CHECK(program.parameters.at(28).name == "throughColor");
	CHECK(Jettison::Geometry::BlendOf(program, bit(12)) == ProgramBlend::Opaque);
}


TEST_CASE("BRDF: transmission lets through the light behind, by the IOR and the volume")
{
	// The roughness let through: none at an IOR of one, the surface's from 1.5.
	CHECK(Glsl::TransmissionRoughness(0.5f, 1.5f) == Approx(0.5));
	CHECK(Glsl::TransmissionRoughness(0.5f, 1.25f) == Approx(0.25));
	CHECK(Glsl::TransmissionRoughness(0.5f, 1.0f) == 0.0f);
	CHECK(Glsl::TransmissionRoughness(0.4f, 2.0f) == Approx(0.4));

	// Beer's law: (0.8, 0.5, 0.2) left after half a metre, over a quarter of one; all of it over no
	// way at all, and at the default infinite attenuation distance.
	CheckColour(
	    Glsl::VolumeAttenuation(glm::vec3{0.8f, 0.5f, 0.2f}, 0.5f, 0.25f),
	    {0.8944272, 0.7071068, 0.4472136});
	CHECK(Glsl::VolumeAttenuation(glm::vec3{0.8f, 0.5f, 0.2f}, 0.5f, 0.0f) == glm::vec3{1.0f});
	CHECK(
	    Glsl::VolumeAttenuation(glm::vec3{0.0f}, std::numeric_limits<float>::infinity(), 2.0f) ==
	    glm::vec3{1.0f});

	// The way through two metres of a volume of IOR 1.5, by Snell's law; none through a thin one.
	const glm::vec3 normal{0.0f, 0.0f, 1.0f};
	const glm::vec3 view = glm::normalize(glm::vec3{0.3f, 0.0f, 1.0f});
	const glm::vec3 ray = Glsl::VolumeTransmissionRay(normal, view, 2.0f, 1.5f);
	CHECK(ray.x == Approx(-0.3831305).epsilon(1e-5));
	CHECK(ray.y == Approx(0.0).scale(1.0));
	CHECK(ray.z == Approx(-1.9629598).epsilon(1e-5));
	CHECK(glm::length(Glsl::VolumeTransmissionRay(normal, view, 0.0f, 1.5f)) == 0.0f);

	// The BTDF, for light from behind; none for light in front.
	CHECK(
	    Glsl::TransmissionBtdf(normal, view, glm::normalize(glm::vec3{0.5f, -0.2f, -1.0f}), 0.25f) ==
	    Approx(0.1345792).epsilon(1e-4));
	CHECK(
	    Glsl::TransmissionBtdf(normal, view, glm::normalize(glm::vec3{0.2f, 0.1f, -1.0f}), 0.04f) ==
	    Approx(0.0341691).epsilon(1e-4));
	CHECK(
	    Glsl::TransmissionBtdf(normal, view, glm::normalize(glm::vec3{-0.5f, 0.2f, 1.0f}), 0.25f) ==
	    0.0f);

	// GGX mirrored through the surface, it lets through of light from everywhere behind what GGX
	// reflects of light from everywhere in front under a Fresnel term of one: the split sum's albedo.
	constexpr unsigned kSamples = 1024;
	for (const auto [nDotV, roughness] : {std::pair{0.75f, 0.5f}, std::pair{0.4f, 0.8f}})
	{
		CAPTURE(nDotV);
		CAPTURE(roughness);
		const glm::vec3 v{std::sqrt(1.0f - nDotV * nDotV), 0.0f, nDotV};
		constexpr int kSteps = 400;
		const double dTheta = glm::half_pi<double>() / kSteps;
		const double dPhi = glm::two_pi<double>() / (2 * kSteps);
		double through = 0.0;
		for (int i = 0; i < kSteps; ++i)
			for (int j = 0; j < 2 * kSteps; ++j)
			{
				const double theta = (i + 0.5) * dTheta;
				const double phi = (j + 0.5) * dPhi;
				const glm::vec3 l{
				    static_cast<float>(std::sin(theta) * std::cos(phi)),
				    static_cast<float>(std::sin(theta) * std::sin(phi)),
				    static_cast<float>(-std::cos(theta))};
				through += Glsl::TransmissionBtdf(normal, v, l, roughness * roughness) *
				           std::sin(theta) * dTheta * dPhi;
			}
		const glm::vec2 split = Glsl::IntegrateSpecularBrdf(nDotV, roughness, kSamples);
		CHECK(through == Approx(split.x + split.y).epsilon(0.01));
	}

	// In the BSDF, transmission 0.6 at IOR 1.5 through a volume that leaves (0.9, 0.7, 0.5): the
	// base's diffuse lobe gives its share to what is let through; then the same at IOR 1.2, which
	// lets it through sharper and away from this view.
	Glsl::Lobes lobes = Glsl::NoLobes();
	lobes.mask = Glsl::kLobeTransmission;
	lobes.transmission = 0.6f;
	lobes.transmissionIor = 1.5f;
	lobes.transmittance = glm::vec3{0.9f, 0.7f, 0.5f};
	CheckColour(EvaluateReference(lobes), {0.2502461, 0.1966786, 0.1414296});
	CheckColour(EvaluateReference(lobes, true), {0.0335748, 0.0208571, 0.0105375});
	lobes.transmissionIor = 1.2f;
	CheckColour(EvaluateReference(lobes, true), {0.0091039, 0.0056554, 0.0028573});

	// None is the base, which lets nothing through.
	lobes.transmission = 0.0f;
	CheckColour(EvaluateReference(lobes), {0.3279330, 0.2587272, 0.1853177});
	CHECK(EvaluateReference(lobes, true) == glm::vec3{0.0f});
}

TEST_CASE("BRDF: pre-integrated skin's diffusion is the profile's mean of the cosine round a ring")
{
	// Each colour's radius is its profile's root-mean-square distance in the plane.
	CHECK(Glsl::kSkinProfileRadius.x == Approx(1.6630503).epsilon(1e-4));
	CHECK(Glsl::kSkinProfileRadius.y == Approx(0.3691325).epsilon(1e-3));
	CHECK(Glsl::kSkinProfileRadius.z == Approx(0.2225857).epsilon(1e-3));

	// With no curvature it is n.l, clamped.
	constexpr unsigned kSamples = 256;
	CHECK(Glsl::IntegrateSkinDiffusion(0.6f, 0.0f, kSamples) == glm::vec3{0.6f});
	CHECK(Glsl::IntegrateSkinDiffusion(-0.3f, 0.0f, kSamples) == glm::vec3{0.0f});

	// At the lookup table's sample count, by its cubic spacing, against midpoints along the ring.
	struct Reference
	{
		float nDotL;
		float curvature;
		glm::dvec3 diffusion;
	};
	for (const Reference reference : {
	         Reference{0.5f, 0.05f, {0.4996871, 0.4996876, 0.4996872}},
	         Reference{0.0f, 0.1f, {0.0214348, 0.0223419, 0.0237995}},
	         Reference{-0.2f, 0.3f, {0.0210524, 0.0191307, 0.0184798}},
	         Reference{0.8f, 1.0f, {0.6609739, 0.6669248, 0.6550934}},
	         Reference{-0.6f, 0.6f, {0.0271472, 0.0240187, 0.0215572}},
	     })
	{
		CAPTURE(reference.nDotL);
		CAPTURE(reference.curvature);
		const glm::vec3 diffusion =
		    Glsl::IntegrateSkinDiffusion(reference.nDotL, reference.curvature, kSamples);
		CHECK(diffusion.x == Approx(reference.diffusion.x).epsilon(0.002).scale(1.0));
		CHECK(diffusion.y == Approx(reference.diffusion.y).epsilon(0.002).scale(1.0));
		CHECK(diffusion.z == Approx(reference.diffusion.z).epsilon(0.002).scale(1.0));
	}

	// In the BSDF, the diffuse lobe takes the diffusion in place of n.l, in front of the surface and
	// past the terminator, where nothing else is left, weighed by Burley's diffuse.
	Glsl::Lobes lobes = Glsl::NoLobes();
	lobes.mask = Glsl::kLobeSkin;
	lobes.skinDiffusion = glm::vec3{0.9f, 0.7f, 0.6f};
	CheckColour(EvaluateReference(lobes), {0.3703437, 0.2555814, 0.1694672});
	lobes.skinDiffusion = glm::vec3{0.2f, 0.05f, 0.01f};
	CheckColour(EvaluateReference(lobes, true), {0.0245069, 0.0045950, 0.0006127});

	// Its specular lobe is GGX's where its two are alike or the second has no share, and the two's
	// distributions mixed by it else, under the visibility at their mean roughness.
	const float alpha = 0.5f * 0.5f;
	const float one = Glsl::DistributionGgx(0.9f, alpha) * Glsl::VisibilitySmithGgx(0.7f, 0.6f, alpha);
	CHECK(Glsl::SkinSpecular(0.9f, 0.7f, 0.6f, 0.5f, glm::vec2{1.0f, 1.0f}, 0.5f) == Approx(one));
	CHECK(Glsl::SkinSpecular(0.9f, 0.7f, 0.6f, 0.5f, glm::vec2{1.0f, 2.0f}, 0.0f) == Approx(one));
	const float mixed =
	    0.5f * (Glsl::DistributionGgx(0.9f, 0.4f * 0.4f) + Glsl::DistributionGgx(0.9f, 0.6f * 0.6f)) *
	    Glsl::VisibilitySmithGgx(0.7f, 0.6f, alpha);
	CHECK(Glsl::SkinSpecular(0.9f, 0.7f, 0.6f, 0.5f, glm::vec2{0.8f, 1.2f}, 0.5f) == Approx(mixed));

	// Its pores hide none of the highlight face on, and all of it edge-on.
	CHECK(Glsl::SkinPoreMasking(1.0f) == Approx(1.0f));
	CHECK(Glsl::SkinPoreMasking(0.1f) == Approx(0.2 / (0.1 + std::sqrt(0.04 + 0.96 * 0.01))));
	CHECK(Glsl::SkinPoreMasking(0.0f) == 0.0f);
	CHECK(Glsl::SkinPoreMasking(-0.5f) == 0.0f);
}


TEST_CASE("BRDF: the light inside skin comes out where it is lit, and through it by its thickness")
{
	// The slab transmittance (d'Eon and Luebke): all of it at no thickness, then falling, red the
	// furthest; at one radius, the profile's own millimetres at its widest.
	CheckColour(Glsl::SkinTransmittance(0.0f), {1.0, 1.0, 1.0});
	CheckColour(Glsl::SkinTransmittance(0.5f), {0.3602849, 0.0098027, 0.0020681});
	CheckColour(Glsl::SkinTransmittance(1.0f), {0.1437574, 0.0010500, 0.0000533});

	// Seen square on, a light straight behind skin one radius thick scatters forward to the viewer, at
	// g = 0.5 a phase of 0.5 x 0.75 / 0.5^2; one in front, back to the viewer, 0.5 x 0.75 / 1.5^2, with
	// none of it lost: by the tint, the colour and the share that scatters.
	Glsl::Surface surface{glm::vec3{0.8f, 0.6f, 0.5f}, 0.0f, 0.5f};
	Glsl::Lobes lobes = Glsl::NoLobes();
	lobes.mask = Glsl::kLobeSkin;
	lobes.skinWeight = 0.5f;
	lobes.skinRadius = 0.002f;
	lobes.skinThickness = 0.002f;
	lobes.skinTint = glm::vec3{0.1f, 0.03f, 0.0f};
	const glm::vec3 n{0.0f, 0.0f, 1.0f};
	lobes.skinNormal = n;
	const glm::vec3 share = lobes.skinTint * surface.baseColor * 0.5f;
	const glm::vec3 behind = Glsl::SkinThrough(surface, lobes, n, -n);
	CHECK(behind.x == Approx(share.x * 1.5f * 0.1437574f));
	CHECK(behind.y == Approx(share.y * 1.5f * 0.0010500f).epsilon(1e-3));
	CHECK(behind.z == 0.0f);
	const glm::vec3 front = Glsl::SkinThrough(surface, lobes, n, n);
	CHECK(front.x == Approx(share.x / 6.0f));
	CHECK(front.y == Approx(share.y / 6.0f));

	// None at the terminator, none through skin with no thickness baked or too thick, though a lit one
	// keeps its own; none with no radius, and none without skin.
	const glm::vec3 edge{1.0f, 0.0f, 0.0f};
	CHECK(Glsl::SkinThrough(surface, lobes, n, edge) == glm::vec3{0.0f});
	Glsl::Lobes unbaked = lobes;
	unbaked.skinThickness = -1.0f;
	CHECK(Glsl::SkinThrough(surface, unbaked, n, -n) == glm::vec3{0.0f});
	CHECK(Glsl::SkinThrough(surface, unbaked, n, n) == front);
	Glsl::Lobes thick = lobes;
	thick.skinThickness = 0.01f;
	CHECK(Glsl::SkinThrough(surface, thick, n, -n) == glm::vec3{0.0f});
	Glsl::Lobes noRadius = lobes;
	noRadius.skinRadius = 0.0f;
	CHECK(Glsl::SkinThrough(surface, noRadius, n, n) == glm::vec3{0.0f});
	CHECK(Glsl::SkinThrough(surface, Glsl::NoLobes(), n, n) == glm::vec3{0.0f});

	// A ball's rim with the light behind it and no thickness baked glows past the terminator by how far
	// it has dropped, and its shadow is looked up past the ball's chord; not with the light to one
	// side.
	Glsl::Lobes ball = unbaked;
	ball.skinCurvature = glm::vec3{0.04f, 0.01f, 0.01f};
	const glm::vec3 up{0.0f, 1.0f, 0.0f};
	const glm::vec3 grazing{0.0f, std::sqrt(0.99f), -0.1f};
	const float below = Glsl::kSkinRimFalloff * 0.5f * 0.01f / 0.04f;
	CHECK(Glsl::SkinBelowLight(ball, -0.1f) == Approx(below));
	CHECK(Glsl::SkinThrough(surface, ball, -grazing, grazing).x > 0.0f);
	CHECK(Glsl::SkinCrossed(ball, -grazing, grazing) == Approx(2.0f * 0.1f * 0.002f / 0.04f));
	CHECK(Glsl::SkinThrough(surface, ball, up, grazing) == glm::vec3{0.0f});
	CHECK(Glsl::SkinCrossed(ball, up, grazing) == -1.0f);
}


TEST_CASE("BRDF: a leaf lets through a share of the light behind it, as even as what it sends back")
{
	const Glsl::Surface leaf{glm::vec3{0.2f, 0.4f, 0.1f}, 0.0f, 0.5f};
	const glm::vec3 through{0.6f, 0.5f, 0.2f};
	const glm::vec3 up{0.0f, 1.0f, 0.0f};
	const glm::vec3 slanted = glm::normalize(glm::vec3{1.0f, -1.0f, 0.0f});
	CheckColour(
	    Glsl::EvaluateThrough(leaf, through, up, -up),
	    glm::vec3{0.12f, 0.2f, 0.02f} / std::numbers::pi_v<float>);
	CheckColour(
	    Glsl::EvaluateThrough(leaf, through, up, slanted),
	    glm::vec3{0.12f, 0.2f, 0.02f} / std::numbers::pi_v<float> / std::numbers::sqrt2_v<float>);

	// None of the light on its front.
	CHECK(Glsl::EvaluateThrough(leaf, through, up, up) == glm::vec3{0.0f});
	CHECK(Glsl::EvaluateThrough(leaf, through, up, -slanted) == glm::vec3{0.0f});
}


TEST_CASE("BRDF: the layers weigh the base alike on either side of the terminator")
{
	// Skin with transmission 0.6, past the terminator: transmission takes its share of what the skin
	// carries round, as it does of the diffuse lobe in front, and at one leaves only what it lets
	// through.
	Glsl::Lobes lobes = Glsl::NoLobes();
	lobes.mask = Glsl::kLobeSkin | Glsl::kLobeTransmission;
	lobes.transmission = 0.6f;
	lobes.transmissionIor = 1.5f;
	lobes.transmittance = glm::vec3{0.9f, 0.7f, 0.5f};
	lobes.skinDiffusion = glm::vec3{0.2f, 0.05f, 0.01f};
	CheckColour(EvaluateReference(lobes, true), {0.0433776, 0.0226951, 0.0107826});
	lobes.skinDiffusion = glm::vec3{0.9f, 0.7f, 0.6f};
	CheckColour(EvaluateReference(lobes), {0.2672104, 0.1954203, 0.1350895});
	lobes.transmission = 1.0f;
	lobes.skinDiffusion = glm::vec3{0.2f, 0.05f, 0.01f};
	Glsl::Lobes through = lobes;
	through.mask = Glsl::kLobeTransmission;
	CheckColour(EvaluateReference(lobes, true), EvaluateReference(through, true));

	// The sheen leaves what is let through, and what the skin carries round, the share it leaves the
	// base in front.
	Glsl::Lobes velvet = Glsl::NoLobes();
	velvet.mask = Glsl::kLobeSheen | Glsl::kLobeTransmission;
	velvet.transmission = 0.6f;
	velvet.transmissionIor = 1.5f;
	velvet.transmittance = glm::vec3{0.9f, 0.7f, 0.5f};
	velvet.sheenColor = glm::vec3{0.9f, 0.3f, 0.5f};
	velvet.sheenRoughness = 0.4f;
	velvet.sheenScaling = 0.8f;
	CheckColour(EvaluateReference(velvet, true), {0.0268598, 0.0166857, 0.0084300});
	velvet.mask = Glsl::kLobeSheen | Glsl::kLobeSkin;
	velvet.skinDiffusion = glm::vec3{0.2f, 0.05f, 0.01f};
	CheckColour(EvaluateReference(velvet, true), {0.0196055, 0.0036760, 0.0004901});
}


TEST_CASE("BRDF: the environment's base gives back white light whatever its specular lobe takes")
{
	// A white dielectric under a white environment, at no reflectance (specular level 0), at IOR 1.5's
	// and at the most a tint reaches: the specular lobe takes its compensated reflectance and the
	// diffuse lobe, or the light let through, the rest, so it sends back all the light and no more.
	constexpr unsigned kSamples = 1024;
	Glsl::Surface white{};
	white.baseColor = glm::vec3{1.0f};
	white.metallic = 0.0f;
	white.roughness = 0.5f;
	const glm::vec2 split = Glsl::IntegrateSpecularBrdf(0.5f, white.roughness, kSamples);
	for (const auto [f0, f90] :
	     {std::pair{glm::vec3{0.0f}, 0.0f}, std::pair{glm::vec3{0.04f}, 1.0f},
	      std::pair{Glsl::DielectricF0(1.5f, glm::vec3{30.0f}, 1.0f), 1.0f}})
	{
		CAPTURE(f0.x);
		Glsl::Lobes lobes = Glsl::NoLobes();
		lobes.mask = Glsl::kLobeSpecular;
		lobes.dielectricF0 = f0;
		lobes.dielectricF90 = f90;
		lobes.energyCompensation =
		    Glsl::EnergyCompensation(Glsl::SpecularF0(white, lobes), split.x + split.y);
		const glm::vec3 light{1.0f};
		CheckColour(Glsl::EnvironmentBase(white, lobes, light, light, split, 1.0f, 1.0f), light);
		lobes.mask |= Glsl::kLobeTransmission;
		lobes.transmission = 1.0f;
		lobes.transmitted = light;
		CheckColour(Glsl::EnvironmentBase(white, lobes, light, light, split, 1.0f, 1.0f), light);
	}

	// The reference configuration's surface at n.v 0.5 (the split sum's reference values), under
	// coloured light and ambient access, and with transmission 0.6.
	Glsl::Surface surface{};
	surface.baseColor = glm::vec3{0.8f, 0.6f, 0.4f};
	surface.metallic = 0.25f;
	surface.roughness = 0.5f;
	const glm::vec2 scaleBias{0.8349166f, 0.0223474f};
	Glsl::Lobes lobes = Glsl::NoLobes();
	lobes.energyCompensation =
	    Glsl::EnergyCompensation(Glsl::SpecularF0(surface, lobes), scaleBias.x + scaleBias.y);
	const glm::vec3 irradiance{0.3f, 0.4f, 0.5f};
	const glm::vec3 prefiltered{0.9f, 0.7f, 0.6f};
	CheckColour(
	    Glsl::EnvironmentBase(surface, lobes, irradiance, prefiltered, scaleBias, 0.7f, 0.9f),
	    {0.2990035, 0.2307837, 0.1712288});
	lobes.mask = Glsl::kLobeTransmission;
	lobes.transmission = 0.6f;
	lobes.transmitted = glm::vec3{0.2f, 0.5f, 0.3f};
	CheckColour(
	    Glsl::EnvironmentBase(surface, lobes, irradiance, prefiltered, scaleBias, 0.7f, 0.9f),
	    {0.2956118, 0.2867732, 0.1627413});
}


TEST_CASE("BRDF: the eye's iris is read through the cornea by parallax, and darkened at its rim")
{
	// The view from the side, refracted at the cornea's IOR of 1.376, meets the iris 3 mm down on the
	// far side of the point; from a slant over a tilted surface, the way lies in the surface's plane.
	const glm::vec3 normal{0.0f, 0.0f, 1.0f};
	const glm::vec3 way =
	    Glsl::IrisParallax(normal, glm::normalize(glm::vec3{0.3f, 0.0f, 1.0f}), 0.003f, 1.376f);
	constexpr float kMillimetres = 1000.0f;
	CheckColour(way * kMillimetres, {-0.6406092, 0.0, 0.0});
	const glm::vec3 tilted = glm::normalize(glm::vec3{0.2f, -0.1f, 1.0f});
	const glm::vec3 slanted =
	    Glsl::IrisParallax(tilted, glm::normalize(glm::vec3{-0.6f, 0.3f, 1.0f}), 0.002f, 1.376f);
	CheckColour(slanted * kMillimetres, {1.0819710, -0.5409855, -0.2704928});
	CHECK(glm::dot(slanted, tilted) == Approx(0.0).scale(1.0));

	// Seen square on, or with no height, the iris is where it is painted.
	CHECK(glm::length(Glsl::IrisParallax(normal, normal, 0.003f, 1.376f)) == 0.0f);
	CHECK(
	    glm::length(
	        Glsl::IrisParallax(normal, glm::normalize(glm::vec3{0.3f, 0.0f, 1.0f}), 0.0f, 1.376f)) ==
	    0.0f);

	// The cornea's height is a dome over the iris, none past its rim or with no iris.
	CHECK(Glsl::CorneaHeight(0.1f, 0.25f, 0.003f) == Approx(0.00252));
	CHECK(Glsl::CorneaHeight(0.3f, 0.25f, 0.003f) == 0.0f);
	CHECK(Glsl::CorneaHeight(0.1f, 0.0f, 0.003f) == 0.0f);

	// The limbal ring is darkest at the rim, eased to nothing a width away, and absent with no width.
	CHECK(Glsl::LimbalDarkening(0.25f, 0.25f, 0.03f, 0.6f) == Approx(0.4));
	CHECK(Glsl::LimbalDarkening(0.24f, 0.25f, 0.03f, 0.6f) == Approx(0.5555556));
	CHECK(Glsl::LimbalDarkening(0.3f, 0.25f, 0.03f, 0.6f) == 1.0f);
	CHECK(Glsl::LimbalDarkening(0.25f, 0.25f, 0.0f, 0.6f) == 1.0f);

	// Under the dome, the iris is lit as a dish: at its centre as the cornea is, and at its rim leaning
	// in by the dish's slope where the cornea leans out by the dome's.
	const glm::vec3 up{0.0f, 0.0f, 1.0f};
	CHECK(Glsl::IrisNormal(up, glm::vec3{0.0f}, 0.4f) == up);
	const glm::vec3 rim =
	    Glsl::IrisNormal(glm::vec3{0.8f, 0.0f, 1.0f}, glm::vec3{1.0f, 0.0f, 0.0f}, 0.4f);
	CHECK(rim.x / rim.z == Approx(-Glsl::kIrisDish));
}

TEST_CASE("BRDF: hair scatters about its fibre as scripts/brdf-reference.py's Marschner and Karis do")
{
	const Glsl::Surface surface{glm::vec3{0.5f, 0.3f, 0.1f}, 0.0f, 0.4f};
	Glsl::Lobes lobes = Glsl::NoLobes();
	lobes.mask = Glsl::kLobeHair;
	lobes.hairTangent = glm::vec3{0.0f, 1.0f, 0.0f};
	const glm::vec3 v = glm::normalize(glm::vec3{0.2f, 0.1f, 1.0f});

	// In front of the fibre, behind it, where TT shows, and across it.
	const auto check = [&](glm::vec3 l, glm::dvec3 expected)
	{
		const glm::vec3 scattered = Glsl::HairScattering(surface, lobes, v, glm::normalize(l));
		CHECK(scattered.x == Approx(expected.x).epsilon(1e-4));
		CHECK(scattered.y == Approx(expected.y).epsilon(1e-4));
		CHECK(scattered.z == Approx(expected.z).epsilon(1e-4));
	};
	check({0.3f, 0.5f, 0.8f}, {0.1542560, 0.0935676, 0.0320626});
	check({-0.1f, 0.3f, -1.0f}, {0.2129168, 0.1636903, 0.0934715});
	check({1.0f, -0.2f, 0.1f}, {0.1779506, 0.1152862, 0.0524901});

	// The surface's lobes give way to the fibre's: the principled evaluation is hair's alone.
	const glm::vec3 l = glm::normalize(glm::vec3{0.3f, 0.5f, 0.8f});
	CHECK(
	    Glsl::EvaluatePrincipled(surface, lobes, glm::vec3{0.0f, 0.0f, 1.0f}, v, l) ==
	    Glsl::HairScattering(surface, lobes, v, l));

	// R, the white reflection, peaks towards the root: a light that far below the mirror direction
	// shows more of it than one as far above.
	const Glsl::Surface black{glm::vec3{0.0f}, 0.0f, 0.4f};
	Glsl::Lobes reflection = lobes;
	reflection.hairScatter = 0.0f;
	const glm::vec3 head{0.0f, 0.0f, 1.0f};
	const glm::vec3 rootward = Glsl::HairScattering(
	    black, reflection, head, glm::vec3{0.0f, std::sin(-0.14f), std::cos(-0.14f)});
	const glm::vec3 tipward = Glsl::HairScattering(
	    black, reflection, head, glm::vec3{0.0f, std::sin(0.14f), std::cos(0.14f)});
	CHECK(rootward.x == Approx(0.0205521).epsilon(1e-4));
	CHECK(tipward.x == Approx(0.0096655).epsilon(1e-4));

	// Dark hair with the light straight behind it: R, narrower there than its peak's least width, is
	// dimmed, and the blackest colour still lets a little through.
	const Glsl::Surface dark{glm::vec3{0.0137f, 0.0003f, 0.0f}, 0.0f, 0.4f};
	const glm::vec3 backlit =
	    Glsl::HairScattering(dark, lobes, head, glm::normalize(glm::vec3{0.02f, 0.0f, -1.0f}));
	CHECK(backlit.x == Approx(0.4073195).epsilon(1e-3));
	CHECK(backlit.y == Approx(0.0803819).epsilon(1e-3));
	CHECK(backlit.z == Approx(0.0563804).epsilon(1e-3));

	// Among the strands, a light straight behind the strand comes through it a fibre's
	// colour, the square root of the hair's; one on the viewer's side comes back the hair's own.
	const glm::vec3 through = Glsl::HairMultipleScattering(surface, lobes, head, -head);
	const glm::vec3 back = Glsl::HairMultipleScattering(surface, lobes, head, head);
	for (int channel = 0; channel < 3; ++channel)
	{
		CHECK(through[channel] == Approx(std::sqrt(surface.baseColor[channel]) / glm::pi<float>()));
		CHECK(back[channel] == Approx(surface.baseColor[channel] / glm::pi<float>()));
	}
	CHECK(Glsl::HairThroughFibre(surface).x == Approx(std::sqrt(0.5f)));

	// In full shadow the light among the strands comes through what casts it a fibre's colour a
	// fibre crossed: all of it touching the caster, a fibre's at one fibre deep or where the depth is
	// not known, and next to none through a head's depth of them.
	const glm::vec3 side{1.0f, 0.0f, 0.0f};
	const glm::vec3 scattered = Glsl::HairMultipleScattering(surface, lobes, head, side);
	const glm::vec3 fibre = Glsl::HairThroughFibre(surface);
	const auto shadowed = [&](float past)
	{ return Glsl::HairScatteringShadowed(surface, lobes, head, side, 0.0f, past); };
	for (int channel = 0; channel < 3; ++channel)
	{
		CHECK(shadowed(0.0f)[channel] == Approx(scattered[channel]));
		CHECK(
		    shadowed(Glsl::kHairFibreSpacing)[channel] == Approx(scattered[channel] * fibre[channel]));
		CHECK(shadowed(-1.0f)[channel] == Approx(scattered[channel] * fibre[channel]));
		CHECK(shadowed(0.15f)[channel] < 1e-6f);
	}

	// A black fibre with no reflection and nothing scattered among the strands sends next to nothing
	// back.
	reflection.hairSpecular = 0.0f;
	CHECK(Glsl::HairScattering(black, reflection, v, l).x < 1e-3f);
}


TEST_CASE("Normal maps: a set the vertices carry no tangent for takes the frame the cook would make")
{
	// A square facing +Z, its second set turned a quarter against its first; the cook's tangents
	// (MikkTSpace, Geometry::GenerateTangents) made on each set in turn are what the gradient frame of
	// that set is held to, sign included.
	const std::vector<glm::vec3> positions{{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}};
	const std::vector<glm::vec3> normals(4, glm::vec3{0, 0, 1});
	const std::vector<std::uint32_t> indices{0, 1, 2, 0, 2, 3};
	for (const std::vector<glm::vec2> &set :
	     {std::vector<glm::vec2>{{0, 1}, {1, 1}, {1, 0}, {0, 0}},
	      std::vector<glm::vec2>{{0, 0}, {0, 1}, {1, 1}, {1, 0}},
	      std::vector<glm::vec2>{{1, 0}, {0, 0}, {0, 1}, {1, 1}},
	      std::vector<glm::vec2>{{0, 0}, {1, 0}, {2, 1}, {1, 1}},
	      std::vector<glm::vec2>{{0, 0}, {-1, 0}, {-2, 1}, {-1, 1}}})
	{
		const Jettison::Geometry::TangentMesh cooked =
		    Jettison::Geometry::GenerateTangents(positions, normals, set, indices);
		const glm::vec4 want = cooked.tangents.front();

		// A pixel's steps along the screen's axes, the square's own, with y up and, as Vulkan's, down.
		for (const float down : {1.0f, -1.0f})
		{
			CAPTURE(down);
			const glm::vec3 dpdx = positions[1] - positions[0];
			const glm::vec3 dpdy = down * (positions[3] - positions[0]);
			const glm::vec4 got = Glsl::GradientTangent(
			    normals[0], dpdx, dpdy, set[1] - set[0], down * (set[3] - set[0]));
			CHECK(got.x == Approx(want.x).epsilon(1e-5));
			CHECK(got.y == Approx(want.y).epsilon(1e-5));
			CHECK(got.z == Approx(want.z).epsilon(1e-5));
			CHECK(got.w == want.w);
		}
	}
	CHECK(Glsl::GradientTangent({0, 0, 1}, {1, 0, 0}, {0, 1, 0}, {0, 0}, {0, 0}) == glm::vec4{0.0f});
}
