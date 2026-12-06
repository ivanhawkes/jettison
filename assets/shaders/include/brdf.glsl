// The metallic-roughness BRDF of glTF 2.0 (the specification's appendix B): a GGX distribution,
// the height-correlated Smith visibility term, Schlick's Fresnel approximation, and a Lambertian
// diffuse lobe weighted by what the Fresnel term leaves; and the principled BSDF's lobes over it, as
// glTF's KHR_materials_* extensions give them (docs/rendering.md, "The principled lobes").
// Every lit program shades through this file, through lighting.glsl, and the image-based lighting is
// baked through it (brdf_lut.frag, prefilter.frag), so the split sum and the direct light agree on
// one model.
//
// It is written in the subset of GLSL that GLM also compiles as C++: no swizzles, no out
// parameters, no struct constructors, float literals with an f suffix. The render suite includes it
// in a C++ translation unit (BrdfTests.cpp) and checks it against reference values, so the test
// runs this source rather than a copy of it.

#ifndef JETTISON_BRDF_GLSL
#define JETTISON_BRDF_GLSL

const float kPi = 3.14159265f;

// A dielectric's reflectance at normal incidence: glTF's index of refraction of 1.5.
const float kDielectricF0 = 0.04f;

// The smoothest perceptual roughness a direct light is evaluated at. The sun subtends half a degree,
// so a lobe sharper than that shows nothing it does not; and GGX's peak at alpha = 0.0064 times the
// sun's intensity stays well inside the HDR target's half-float range, where a perfect mirror's
// would not.
const float kMinDirectRoughness = 0.08f;

// The smallest sheen roughness the Charlie distribution is evaluated at: its exponent, 1 / alpha,
// grows without bound towards a smooth sheen, and at this one is already about a hundred.
const float kMinSheenRoughness = 0.07f;

// The principled lobes, each one bit of the mask a program variant is built with
// (mesh.program.yaml's variants, in their order), so a material pays only for the lobes it uses.
const uint kLobeSpecular = 1u;
const uint kLobeClearcoat = 2u;
const uint kLobeSheen = 4u;
const uint kLobeAnisotropy = 8u;
const uint kLobeTransmission = 16u;

// Pre-integrated skin (docs/rendering.md, "Skin"), mesh.program.yaml's seventh variant: the bit after
// the wrinkles' (mesh.frag's kVariantWrinkles), which are no lobe.
const uint kLobeSkin = 64u;

// Hair (docs/metahuman-shading.md, "Hair cards"), mesh.program.yaml's twelfth variant, after the eye's,
// glTF's BLEND's, MASK's and doubleSided's bits, which are no lobes: the fibre's scattering about its
// tangent in place of every other lobe (HairScattering).
const uint kLobeHair = 2048u;

// The skin's diffusion profile is d'Eon and Luebke's sum of six Gaussians (GPU Gems 3, chapter 14),
// fitted to measured skin, its variances in square millimetres. Each colour's distances are measured in
// units of that colour's own radius, the profile's root-mean-square distance by colour,
// sqrt(sum of 2 w v): red scatters furthest, blue least, in nearly Blender's default subsurface radius's
// proportions (1, 0.2, 0.1).
const vec3 kSkinProfileRadius = vec3(1.663f, 0.369f, 0.223f);

// The most curvature the skin's lookup table holds, in units of the scattering radius: a surface as
// tight as the radius it scatters over, past which the light wraps as far as it will. The table's rows
// are its square root's, finer where faces' curvatures lie, a few hundredths of the radius.
const float kSkinMaxCurvature = 1.0f;

// How far along a ring of skin the diffusion is integrated, in scattering radii: three standard
// deviations of the profile's widest Gaussian in any colour's units (green's, of variance 1.99 mm²).
const float kSkinReach = 12.0f;

// What a surface is, in the material's terms: the glTF metallic-roughness parameters after the
// textures, with roughness perceptual (alpha is its square).
struct Surface
{
	vec3 baseColor;
	float metallic;
	float roughness;
};

// GGX (Trowbridge-Reitz) normal distribution.
float DistributionGgx(float nDotH, float alpha)
{
	float alpha2 = alpha * alpha;
	float denominator = nDotH * nDotH * (alpha2 - 1.0f) + 1.0f;
	return alpha2 / (kPi * denominator * denominator);
}

// The height-correlated Smith masking-shadowing term with the BRDF's 1 / (4 n.l n.v) folded in,
// which glTF calls V.
float VisibilitySmithGgx(float nDotL, float nDotV, float alpha)
{
	float alpha2 = alpha * alpha;
	float viewTerm = nDotL * sqrt(nDotV * nDotV * (1.0f - alpha2) + alpha2);
	float lightTerm = nDotV * sqrt(nDotL * nDotL * (1.0f - alpha2) + alpha2);
	float sum = viewTerm + lightTerm;
	return sum > 0.0f ? 0.5f / sum : 0.0f;
}

// Schlick's weight of the grazing reflectance (1) against the normal one.
float FresnelWeight(float vDotH)
{
	float m = clamp(1.0f - vDotH, 0.0f, 1.0f);
	float m2 = m * m;
	return m2 * m2 * m;
}

vec3 FresnelSchlick(vec3 f0, float vDotH)
{
	return f0 + (vec3(1.0f) - f0) * FresnelWeight(vDotH);
}

// What the principled lobes add to a surface (NoLobes for none), in the extensions' terms after the
// textures: roughnesses perceptual, directions unit vectors in render space.
struct Lobes
{
	// The lobes that are on (kLobe*).
	uint mask;

	// KHR_materials_specular and _ior: a dielectric's reflectance at normal incidence, by colour, and
	// at grazing (DielectricF0; the specular level).
	vec3 dielectricF0;
	float dielectricF90;

	// KHR_materials_clearcoat: the coat's share, its roughness and its normal.
	float clearcoat;
	float clearcoatRoughness;
	vec3 clearcoatNormal;

	// KHR_materials_sheen: its colour and roughness.
	vec3 sheenColor;
	float sheenRoughness;

	// KHR_materials_anisotropy: its strength, 0 to 1, and the direction in the surface along which
	// it is rougher, perpendicular to the normal.
	float anisotropy;
	vec3 anisotropyDirection;

	// KHR_materials_transmission and _volume: the share of the base's diffuse light the surface lets
	// through in its place; the IOR it is refracted by; what the volume leaves of light crossing it,
	// by colour (VolumeAttenuation); and the light from behind the surface along the refracted way
	// through, so attenuated (the opaque copy's, which the environment's share stands for).
	float transmission;
	float transmissionIor;
	vec3 transmittance;
	vec3 transmitted;

	// Pre-integrated skin: the share of the diffuse lobe that scatters, 0 to 1; the surface's curvature
	// times the scattering radius, by colour, at which the lookup table is read; the vertex's normal,
	// unmapped, and how far towards it each colour's normal is softened, red's furthest; and, set for
	// each light (lighting.glsl's SkinDiffusion), what the diffuse lobe takes in place of n.l, by colour.
	float skinWeight;
	// The widest of its scattering radii, in metres, what a thickness of it is measured in, and the
	// thickness behind the point, in metres, as the cook baked it, below 0 for none (J105).
	float skinRadius;
	float skinThickness;
	// The tint on the light it lets through, by colour, as a Subsurface Profile's Transmission Tint
	// Color, white for none (J105).
	vec3 skinTint;
	vec3 skinCurvature;
	vec3 skinNormal;
	vec3 skinSoftening;
	vec3 skinDiffusion;

	// Hair: the fibre's direction, root to tip, a unit vector; how strong its surface reflection (R)
	// is, 1 as a fibre's Fresnel term gives it; how strong the light through it from behind (TT) is, 1
	// as given; and the share of the light scattered among the strands that shows, 0 to 1.
	vec3 hairTangent;
	float hairSpecular;
	float hairBacklit;
	float hairScatter;

	// What the lighting looks up once a fragment (lighting.glsl): the specular lobe's
	// multiple-scattering compensation (EnergyCompensation), and the share of the light the sheen
	// leaves to what is under it, one less its colour's peak times its albedo (IntegrateSheenBrdf).
	vec3 energyCompensation;
	float sheenScaling;
};

Lobes NoLobes()
{
	Lobes lobes;
	lobes.mask = 0u;
	lobes.dielectricF0 = vec3(kDielectricF0);
	lobes.dielectricF90 = 1.0f;
	lobes.clearcoat = 0.0f;
	lobes.clearcoatRoughness = 0.0f;
	lobes.clearcoatNormal = vec3(0.0f, 0.0f, 1.0f);
	lobes.sheenColor = vec3(0.0f);
	lobes.sheenRoughness = 0.0f;
	lobes.anisotropy = 0.0f;
	lobes.anisotropyDirection = vec3(1.0f, 0.0f, 0.0f);
	lobes.transmission = 0.0f;
	lobes.transmissionIor = 1.5f;
	lobes.transmittance = vec3(1.0f);
	lobes.transmitted = vec3(0.0f);
	lobes.skinWeight = 0.0f;
	lobes.skinRadius = 0.0f;
	lobes.skinThickness = -1.0f;
	lobes.skinTint = vec3(1.0f);
	lobes.skinCurvature = vec3(0.0f);
	lobes.skinNormal = vec3(0.0f, 0.0f, 1.0f);
	lobes.skinSoftening = vec3(0.0f);
	lobes.skinDiffusion = vec3(0.0f);
	lobes.hairTangent = vec3(0.0f, 1.0f, 0.0f);
	lobes.hairSpecular = 1.0f;
	lobes.hairBacklit = 1.0f;
	lobes.hairScatter = 1.0f;
	lobes.energyCompensation = vec3(1.0f);
	lobes.sheenScaling = 1.0f;
	return lobes;
}

// KHR_materials_ior: a dielectric's reflectance at normal incidence, in air.
float IorF0(float ior)
{
	float ratio = (ior - 1.0f) / (ior + 1.0f);
	return ratio * ratio;
}

// KHR_materials_specular: the IOR's reflectance tinted by the specular colour, at most one, and
// scaled by the specular level, which is also the reflectance at grazing.
vec3 DielectricF0(float ior, vec3 specularColor, float specularLevel)
{
	return min(vec3(IorF0(ior)) * specularColor, vec3(1.0f)) * specularLevel;
}

// Schlick's approximation between a reflectance at normal incidence and one at grazing.
vec3 FresnelSchlick(vec3 f0, float f90, float vDotH)
{
	return f0 + (vec3(f90) - f0) * FresnelWeight(vDotH);
}

vec3 SpecularF0(Surface surface, Lobes lobes)
{
	return mix(lobes.dielectricF0, surface.baseColor, surface.metallic);
}

float SpecularF90(Surface surface, Lobes lobes)
{
	return mix(lobes.dielectricF90, 1.0f, surface.metallic);
}

vec3 SpecularColor(Surface surface)
{
	return mix(vec3(kDielectricF0), surface.baseColor, surface.metallic);
}

vec3 DiffuseColor(Surface surface)
{
	return surface.baseColor * (1.0f - surface.metallic);
}

// KHR_materials_anisotropy's GGX, its roughness alphaT along the tangent t and alphaB along the
// bitangent b, which is GGX where the two are one.
float DistributionGgxAnisotropic(float nDotH, float tDotH, float bDotH, float alphaT, float alphaB)
{
	float alpha2 = alphaT * alphaB;
	vec3 f = vec3(alphaB * tDotH, alphaT * bDotH, alpha2 * nDotH);
	float w2 = alpha2 / dot(f, f);
	return alpha2 * w2 * w2 / kPi;
}

// Its height-correlated Smith visibility term, with the BRDF's 1 / (4 n.l n.v) folded in.
float VisibilitySmithGgxAnisotropic(
    float nDotL, float nDotV, float tDotV, float bDotV, float tDotL, float bDotL, float alphaT,
    float alphaB)
{
	float viewTerm = nDotL * length(vec3(alphaT * tDotV, alphaB * bDotV, nDotV));
	float lightTerm = nDotV * length(vec3(alphaT * tDotL, alphaB * bDotL, nDotL));
	float sum = viewTerm + lightTerm;
	return sum > 0.0f ? 0.5f / sum : 0.0f;
}

// KHR_materials_sheen's distribution, the "Charlie" sheen of Estevez and Kulla ("Production
// Friendly Microfacet Sheen BRDF", 2017): microfibres standing out of the surface, so it peaks
// where the half vector lies in the surface's plane.
float DistributionCharlie(float nDotH, float roughness)
{
	float alpha = max(roughness, kMinSheenRoughness);
	alpha = alpha * alpha;
	float inverse = 1.0f / alpha;
	float sin2 = max(1.0f - nDotH * nDotH, 0.0f);
	return (2.0f + inverse) * pow(sin2, inverse * 0.5f) / (2.0f * kPi);
}

// Estevez and Kulla's fit of the sheen's shadowing exponent, between its coefficients at alpha 0
// and alpha 1 (the extension's informative appendix).
float SheenLambdaFit(float x, float alpha)
{
	float smoothness = (1.0f - alpha) * (1.0f - alpha);
	float a = mix(21.5473f, 25.3245f, smoothness);
	float b = mix(3.82987f, 3.32435f, smoothness);
	float c = mix(0.19823f, 0.16801f, smoothness);
	float d = mix(-1.97760f, -1.27393f, smoothness);
	float e = mix(-4.32054f, -4.85967f, smoothness);
	return a / (1.0f + b * pow(x, c)) + d * x + e;
}

float SheenLambda(float cosTheta, float alpha)
{
	if (abs(cosTheta) < 0.5f)
		return exp(SheenLambdaFit(cosTheta, alpha));
	return exp(2.0f * SheenLambdaFit(0.5f, alpha) - SheenLambdaFit(1.0f - cosTheta, alpha));
}

// The sheen's visibility term, its shadowing with 1 / (4 n.l n.v) folded in, at most one.
float VisibilitySheen(float nDotL, float nDotV, float roughness)
{
	float alpha = max(roughness, kMinSheenRoughness);
	alpha = alpha * alpha;
	float denominator =
	    (1.0f + SheenLambda(nDotV, alpha) + SheenLambda(nDotL, alpha)) * (4.0f * nDotV * nDotL);
	return denominator > 0.0f ? min(1.0f / denominator, 1.0f) : 1.0f;
}

// KHR_materials_transmission's roughness for the light let through, a perceptual roughness or an
// alpha, as the glTF Sample Viewer scales it: none at an IOR of one, where nothing bends, rising to
// the surface's own at 1.5 and above.
float TransmissionRoughness(float roughness, float ior)
{
	return roughness * clamp(ior * 2.0f - 2.0f, 0.0f, 1.0f);
}

// KHR_materials_volume's attenuation by Beer's law: the share of light, by colour, left after a
// distance through the volume, the attenuation colour being what is left after the attenuation
// distance; all of it with no distance, and at an infinite attenuation distance, the default.
vec3 VolumeAttenuation(vec3 attenuationColor, float attenuationDistance, float distance)
{
	float depths = distance / attenuationDistance;
	if (!(depths > 0.0f))
		return vec3(1.0f);
	return pow(attenuationColor, vec3(depths));
}

// KHR_materials_volume's way through the volume from where the view enters it, as the glTF Sample
// Viewer takes it: the view refracted into the surface at the IOR, as long as the volume is thick,
// and not bent again on its way out. A thin surface, of thickness zero, is left where it is entered.
vec3 VolumeTransmissionRay(vec3 n, vec3 v, float thickness, float ior)
{
	return normalize(refract(-v, n, 1.0f / ior)) * thickness;
}

// KHR_materials_transmission's specular BTDF times the cosine of the light's angle: the light from
// behind the surface let through towards v, per unit of irradiance along l. GGX about the light
// mirrored through the surface, as the glTF Sample Viewer evaluates it, at the alpha given, so a smooth
// surface lets through what is straight behind it. n, v and l are unit vectors, v and l pointing away
// from the surface; zero for a light in front of it.
float TransmissionBtdf(vec3 n, vec3 v, vec3 l, float alpha)
{
	float nDotL = -dot(n, l);
	if (nDotL <= 0.0f)
		return 0.0f;
	vec3 mirrored = l + n * (2.0f * nDotL);
	vec3 h = normalize(mirrored + v);
	float nDotV = max(dot(n, v), 0.0001f);
	return DistributionGgx(max(dot(n, h), 0.0f), alpha) * VisibilitySmithGgx(nDotL, nDotV, alpha) *
	       nDotL;
}

// Multiple-scattering compensation (Turquin, "Practical multiple scattering compensation for
// microfacet models", 2019): the GGX lobe is single scattering, and loses the light that bounces
// between microfacets on its way out, more the rougher; scaled by this, it gives that light back,
// all of it for a white mirror. albedo is the lobe's directional albedo under a Fresnel term of
// one, the split sum's scale and bias added.
vec3 EnergyCompensation(vec3 f0, float albedo)
{
	return vec3(1.0f) + f0 * (1.0f / albedo - 1.0f);
}

// The principled BSDF times the cosine of the light's angle, with the lobes their mask turns on,
// layered as the extensions' informative mixing has it: the base (the metallic-roughness model, its
// specular lobe's reflectance the specular extension's and its distribution anisotropic GGX where
// anisotropy is on, compensated for multiple scattering), under the sheen, which leaves the base the
// share sheenScaling gives, under the coat, which takes a share of the light by its Fresnel term at
// its own normal and reflects it by its own GGX lobe. Where transmission is on, the base's diffuse
// lobe gives that share to the light it lets through from behind (TransmissionBtdf), by what the
// Fresnel term and the volume leave of it; where skin is on, the diffuse lobe's cosine is the skin's
// (Lobes::skinDiffusion), which reaches past the terminator. The layers weigh the base alike on either
// side of the terminator. n, v and l are unit vectors, v and l pointing away from the surface; zero for
// a light behind it but what the surface lets through and what the skin carries round.
vec3 HairScattering(Surface surface, Lobes lobes, vec3 v, vec3 l);

vec3 EvaluatePrincipled(Surface surface, Lobes lobes, vec3 n, vec3 v, vec3 l)
{
	if ((lobes.mask & kLobeHair) != 0u)
		return HairScattering(surface, lobes, v, l);
	vec3 h = normalize(l + v);
	float nDotL = dot(n, l);
	float nDotV = max(dot(n, v), 0.0001f);
	float nDotH = max(dot(n, h), 0.0f);
	vec3 diffuseColor = DiffuseColor(surface);
	if ((lobes.mask & kLobeTransmission) != 0u)
		diffuseColor = diffuseColor * (1.0f - lobes.transmission);
	vec3 base = vec3(0.0f);
	if (nDotL > 0.0f)
	{
		float vDotH = max(dot(v, h), 0.0f);
		float roughness = max(surface.roughness, kMinDirectRoughness);
		float alpha = roughness * roughness;
		float specularTerm = 0.0f;
		if ((lobes.mask & kLobeAnisotropy) != 0u)
		{
			vec3 t = lobes.anisotropyDirection;
			vec3 b = cross(n, t);
			float alphaT = mix(alpha, 1.0f, lobes.anisotropy * lobes.anisotropy);
			specularTerm =
			    DistributionGgxAnisotropic(nDotH, dot(t, h), dot(b, h), alphaT, alpha) *
			    VisibilitySmithGgxAnisotropic(
			        nDotL, nDotV, dot(t, v), dot(b, v), dot(t, l), dot(b, l), alphaT, alpha);
		}
		else
			specularTerm = DistributionGgx(nDotH, alpha) * VisibilitySmithGgx(nDotL, nDotV, alpha);

		vec3 fresnel =
		    FresnelSchlick(SpecularF0(surface, lobes), SpecularF90(surface, lobes), vDotH);
		vec3 diffuse = (vec3(1.0f) - fresnel) * diffuseColor / kPi;
		vec3 specular = fresnel * lobes.energyCompensation * specularTerm;
		vec3 diffuseCosine = vec3(nDotL);
		if ((lobes.mask & kLobeSkin) != 0u)
			diffuseCosine = lobes.skinDiffusion;
		base = diffuse * diffuseCosine + specular * nDotL;
	}
	else if ((lobes.mask & kLobeSkin) != 0u)
	{
		// Past the terminator, the light the skin carries round from the lit side still shows.
		vec3 fresnel = FresnelSchlick(
		    SpecularF0(surface, lobes), SpecularF90(surface, lobes), max(dot(v, h), 0.0f));
		base = (vec3(1.0f) - fresnel) * diffuseColor / kPi * lobes.skinDiffusion;
	}
	if ((lobes.mask & kLobeTransmission) != 0u && nDotL < 0.0f)
	{
		float roughness = max(surface.roughness, kMinDirectRoughness);
		float alpha = max(
		    TransmissionRoughness(roughness * roughness, lobes.transmissionIor),
		    kMinDirectRoughness * kMinDirectRoughness);
		vec3 mirrored = l - n * (2.0f * nDotL);
		vec3 fresnel = FresnelSchlick(
		    SpecularF0(surface, lobes), SpecularF90(surface, lobes),
		    max(dot(v, normalize(mirrored + v)), 0.0f));
		base = base + (vec3(1.0f) - fresnel) * DiffuseColor(surface) * lobes.transmittance *
		                  (lobes.transmission * TransmissionBtdf(n, v, l, alpha));
	}
	if ((lobes.mask & kLobeSheen) != 0u)
	{
		float sheen = 0.0f;
		if (nDotL > 0.0f)
			sheen = DistributionCharlie(nDotH, lobes.sheenRoughness) *
			        VisibilitySheen(nDotL, nDotV, lobes.sheenRoughness) * nDotL;
		base = base * lobes.sheenScaling + lobes.sheenColor * sheen;
	}
	if ((lobes.mask & kLobeClearcoat) == 0u)
		return base;

	vec3 coatNormal = lobes.clearcoatNormal;
	float coatWeight = lobes.clearcoat *
	                   (kDielectricF0 + (1.0f - kDielectricF0) * FresnelWeight(dot(coatNormal, v)));
	float coat = 0.0f;
	float coatDotL = dot(coatNormal, l);
	if (coatDotL > 0.0f)
	{
		float roughness = max(lobes.clearcoatRoughness, kMinDirectRoughness);
		float alpha = roughness * roughness;
		coat = DistributionGgx(max(dot(coatNormal, h), 0.0f), alpha) *
		       VisibilitySmithGgx(coatDotL, max(dot(coatNormal, v), 0.0001f), alpha) * coatDotL;
	}
	return base * (1.0f - coatWeight) + vec3(coat * coatWeight);
}

// The metallic-roughness BRDF times the cosine of the light's angle: the radiance reflected towards
// v per unit of irradiance arriving along l, perpendicular to it. n, v and l are unit vectors, v
// and l pointing away from the surface. Zero for a light behind the surface.
vec3 EvaluateBrdf(Surface surface, vec3 n, vec3 v, vec3 l)
{
	return EvaluatePrincipled(surface, NoLobes(), n, v, l);
}

// The environment's light on the base, by the split sum, from what the lighting looks up for it
// (lighting.glsl's EnvironmentLighting): the irradiance over pi along the normal, the specular lobe's
// prefiltered radiance along its reflection, the lookup table's scale and bias at n.v and the
// roughness, and the ambient access of the diffuse lobe and of the specular one. The specular lobe
// reflects its reflectance, compensated for multiple scattering; the diffuse lobe takes what a
// dielectric's specular lobe, compensated alike, leaves of the light, as the direct light's Fresnel
// term leaves it its share (the glTF Sample Viewer's dielectric mix), so a white dielectric under white
// light gives back that light and no more, however much of it the specular lobe takes. Where
// transmission is on, the light let through from behind (Lobes::transmitted) takes its share of the
// diffuse lobe's place, by what the dielectric leaves of it too, undimmed: the access is of what is
// behind. The dielectric's compensation is the surface's, which a partial metal's overstates a little:
// its own, a reciprocal more a fragment, cost 0.03 ms of a 1920 x 1080 opaque pass on the 5060 Ti.
vec3 EnvironmentBase(
    Surface surface, Lobes lobes, vec3 irradiance, vec3 prefiltered, vec2 scaleBias,
    float diffuseAccess, float specularAccess)
{
	vec3 reflectance =
	    SpecularF0(surface, lobes) * scaleBias.x + vec3(SpecularF90(surface, lobes) * scaleBias.y);
	vec3 dielectric = (lobes.dielectricF0 * scaleBias.x + vec3(lobes.dielectricF90 * scaleBias.y)) *
	                  lobes.energyCompensation;
	vec3 left = max(vec3(1.0f) - dielectric, vec3(0.0f));
	vec3 diffuse = irradiance * DiffuseColor(surface) * left;
	vec3 radiance =
	    diffuse * diffuseAccess + prefiltered * reflectance * lobes.energyCompensation * specularAccess;
	if ((lobes.mask & kLobeTransmission) != 0u)
		radiance = radiance +
		           (lobes.transmitted * DiffuseColor(surface) * left - diffuse * diffuseAccess) *
		               lobes.transmission;
	return radiance;
}

// The normal the image-based lighting reflects the view about for an anisotropic surface (the glTF
// Sample Viewer's, after Revie's "Implementing Fur Using Deferred Shading"): bent from the normal
// towards the one the anisotropy's bitangent and the view make, more the stronger and the smoother
// the surface, so the reflection stretches across the direction as the highlight does.
vec3 AnisotropicBentNormal(vec3 n, vec3 v, vec3 bitangent, float anisotropy, float roughness)
{
	vec3 anisotropicTangent = cross(bitangent, v);
	vec3 anisotropicNormal = cross(anisotropicTangent, bitangent);
	float bend = 1.0f - anisotropy * (1.0f - roughness);
	float bend2 = bend * bend;
	vec3 bent = mix(anisotropicNormal, n, bend2 * bend2);
	return dot(bent, bent) > 0.0f ? normalize(bent) : n;
}

// The skin's diffusion profile at a distance in millimetres, by colour: d'Eon and Luebke's six
// Gaussians by their weights in red, green and blue, each its marginal along one line through the
// plane, normalised over that line, since a ring is lit the same along the axis it curves about.
vec3 SkinGaussian(float variance, vec3 distance2)
{
	return exp(-distance2 / (2.0f * variance)) / sqrt(2.0f * kPi * variance);
}

vec3 SkinProfile(vec3 distance)
{
	vec3 d2 = distance * distance;
	return vec3(0.233f, 0.455f, 0.649f) * SkinGaussian(0.0064f, d2) +
	       vec3(0.100f, 0.336f, 0.344f) * SkinGaussian(0.0484f, d2) +
	       vec3(0.118f, 0.198f, 0.0f) * SkinGaussian(0.187f, d2) +
	       vec3(0.113f, 0.007f, 0.007f) * SkinGaussian(0.567f, d2) +
	       vec3(0.358f, 0.004f, 0.0f) * SkinGaussian(1.99f, d2) +
	       vec3(0.078f, 0.0f, 0.0f) * SkinGaussian(7.41f, d2);
}

// The share of the light a thickness of skin lets through, by colour (J105): d'Eon and Luebke's
// transmittance through a thin slab (GPU Gems 3, chapter 14.4.5), the profile's six Gaussians by their
// weights, unnormalised, so all of it at no thickness, as Jimenez et al. read it through a shadow map
// ("Real-Time Realistic Skin Translucency", 2010). The thickness is in units of the skin's widest
// scattering radius, which kSkinProfileRadius's red, the profile's widest, takes to its millimetres.
vec3 SkinTransmittance(float thickness)
{
	float millimetres = thickness * kSkinProfileRadius.x;
	vec3 d2 = vec3(millimetres * millimetres);
	return vec3(0.233f, 0.455f, 0.649f) * exp(-d2 / 0.0064f) +
	       vec3(0.100f, 0.336f, 0.344f) * exp(-d2 / 0.0484f) +
	       vec3(0.118f, 0.198f, 0.0f) * exp(-d2 / 0.187f) +
	       vec3(0.113f, 0.007f, 0.007f) * exp(-d2 / 0.567f) +
	       vec3(0.358f, 0.004f, 0.0f) * exp(-d2 / 1.99f) +
	       vec3(0.078f, 0.0f, 0.0f) * exp(-d2 / 7.41f);
}

// How many times further light carries through skin than its scattering radius gives (J105): set
// by Betty beside Unreal's backlight (2026-12-06), her ears glowing and the light wrapping onto her
// neck and shoulders as there; the profile alone at her radius drew a few millimetres of ear black,
// and at 60 or more her neck too red.
const float kSkinThroughReach = 30.0f;

// How thick skin may be, in reach-scaled radii, and still let light through: past four the profile
// lets through under a three-thousandth of red, so thicker skin costs nothing further, the shadow
// lookup the light let through takes above all.
const float kSkinThroughFurthest = 4.0f;

// The light skin lets through from a light behind it, along l, to the side n faces, per unit of the
// light's irradiance (J105): what its thickness behind the point lets through (SkinTransmittance), out
// of the surface as from a Lambertian one by what the Fresnel term leaves at the normal, as the skin's
// diffusion is, and by the square of how far the surface faces away from the light, so none at the
// terminator, where the diffusion carries the light round, and little near it, where the thickness
// baked along the normal is less than the light's way through (a red band beside a key light's
// terminator, 2026-12-06); at the share of the diffuse lobe that scatters. None for skin
// with no thickness baked or no radius, facing the light, or too thick to let any through.
vec3 SkinThrough(Surface surface, Lobes lobes, vec3 n, vec3 l)
{
	float behind = -dot(n, l);
	if ((lobes.mask & kLobeSkin) == 0u || behind <= 0.0f || lobes.skinThickness < 0.0f ||
	    lobes.skinRadius <= 0.0f)
		return vec3(0.0f);
	float radii = lobes.skinThickness / (lobes.skinRadius * kSkinThroughReach);
	if (radii > kSkinThroughFurthest)
		return vec3(0.0f);
	vec3 fresnel = FresnelSchlick(SpecularF0(surface, lobes), SpecularF90(surface, lobes), 1.0f);
	return SkinTransmittance(radii) * lobes.skinTint *
	       (vec3(1.0f) - fresnel) *
	       DiffuseColor(surface) * (lobes.skinWeight * behind * behind / kPi);
}

// Pre-integrated skin's diffusion (Penner and Borshukov, "Pre-Integrated Skin Shading", GPU Pro 2,
// 2011): the light a ring of skin scatters out at a point whose normal makes n.l with the light, by
// colour, the profile's mean of the clamped cosine along the ring, which the lookup table holds
// (skin_lut.frag). The ring's curvature is in units of the scattering radius (each colour's radius over
// the ring's); at none it is n.l, clamped. Midpoints of a cubic in the angle along the ring, dense at
// the point, where the profile's narrowest Gaussians are, and sparse where its widest tail off.
vec3 IntegrateSkinDiffusion(float nDotL, float curvature, uint sampleCount)
{
	if (!(curvature > 0.0f))
		return vec3(max(nDotL, 0.0f));
	float theta = acos(clamp(nDotL, -1.0f, 1.0f));
	float reach = min(kPi, kSkinReach * curvature);
	vec3 lit = vec3(0.0f);
	vec3 total = vec3(0.0f);
	for (uint index = 0u; index < sampleCount; ++index)
	{
		float t = (float(index) + 0.5f) / float(sampleCount) * 2.0f - 1.0f;
		float x = reach * t * t * t;

		// The chord from the point to the ring's point x along it, in scattering radii, and the cubic's
		// stretch at it, 3 t², which weighs the midpoint by the angle it stands for.
		float chord = 2.0f * abs(sin(x * 0.5f)) / curvature;
		vec3 weight = SkinProfile(kSkinProfileRadius * chord) * (t * t);
		lit = lit + weight * max(cos(theta + x), 0.0f);
		total = total + weight;
	}
	return lit / total;
}

// A small Lambertian sphere of albedo one, as a lit particle is taken to be: the mean radiance of its
// visible disc, in units of the irradiance on it over pi, seen at a phase angle whose cosine is
// given, the angle at the sphere between the directions to the light and to the viewer. Lambert's
// law for a sphere, (2/3)(sin a + (pi - a) cos a) / pi: two thirds lit from behind the viewer, as
// the full Moon is, and nothing lit from straight behind the sphere.
float LambertSpherePhase(float cosPhase)
{
	float c = clamp(cosPhase, -1.0f, 1.0f);
	float phase = acos(c);
	return 2.0f / 3.0f * (sqrt(max(1.0f - c * c, 0.0f)) + (kPi - phase) * c) / kPi;
}

// The i-th of n points of the Hammersley set: i / n, and i's bits reversed as a binary fraction.
vec2 Hammersley(uint index, uint count)
{
	uint bits = index;
	bits = (bits << 16u) | (bits >> 16u);
	bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
	bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
	bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
	bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
	return vec2(float(index) / float(count), float(bits) * 2.3283064365386963e-10f);
}

// A half vector drawn with density D(h) (n.h), in the frame where the normal is +z.
vec3 ImportanceSampleGgx(vec2 xi, float alpha)
{
	float phi = 2.0f * kPi * xi.x;
	float cosTheta = sqrt((1.0f - xi.y) / (1.0f + (alpha * alpha - 1.0f) * xi.y));
	float sinTheta = sqrt(max(1.0f - cosTheta * cosTheta, 0.0f));
	return vec3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
}

// A direction drawn with density cos(theta) / pi, in the frame where the normal is +z.
vec3 ImportanceSampleCosine(vec2 xi)
{
	float phi = 2.0f * kPi * xi.x;
	float sinTheta = sqrt(xi.y);
	return vec3(sinTheta * cos(phi), sinTheta * sin(phi), sqrt(max(1.0f - xi.y, 0.0f)));
}

// The split sum's second factor (Karis, "Real Shading in Unreal Engine 4", 2013): the specular
// lobe's reflectance under uniform white light, as a scale and a bias on F0, so the environment's
// specular term is prefiltered radiance times (F0 * x + y). Integrated over GGX's half vectors with
// a Hammersley set, at the perceptual roughness given, with no floor: the bake reaches a mirror.
vec2 IntegrateSpecularBrdf(float nDotV, float roughness, uint sampleCount)
{
	vec3 v = vec3(sqrt(max(1.0f - nDotV * nDotV, 0.0f)), 0.0f, nDotV);
	float alpha = roughness * roughness;
	float scale = 0.0f;
	float bias = 0.0f;
	for (uint index = 0u; index < sampleCount; ++index)
	{
		vec3 h = ImportanceSampleGgx(Hammersley(index, sampleCount), alpha);
		float vDotH = dot(v, h);
		vec3 l = h * (2.0f * vDotH) - v;
		float nDotL = l.z;
		float nDotH = h.z;
		if (nDotL > 0.0f && vDotH > 0.0f && nDotH > 0.0f)
		{
			// The estimator for f cos / pdf with pdf(l) = D (n.h) / (4 v.h): D cancels.
			float weight = VisibilitySmithGgx(nDotL, nDotV, alpha) * 4.0f * nDotL * vDotH / nDotH;
			float fresnel = FresnelWeight(vDotH);
			scale += (1.0f - fresnel) * weight;
			bias += fresnel * weight;
		}
	}
	return vec2(scale, bias) / float(sampleCount);
}

// The sheen's directional albedo, the share of white light from every direction it reflects
// towards v, by n.v and sheen roughness: the lookup table's third channel beside the split sum's
// two (brdf_lut.frag), which scales the environment's sheen and sets what the sheen leaves the base.
// Integrated over cosine-weighted light directions with a Hammersley set.
float IntegrateSheenBrdf(float nDotV, float roughness, uint sampleCount)
{
	vec3 v = vec3(sqrt(max(1.0f - nDotV * nDotV, 0.0f)), 0.0f, nDotV);
	float albedo = 0.0f;
	for (uint index = 0u; index < sampleCount; ++index)
	{
		vec3 l = ImportanceSampleCosine(Hammersley(index, sampleCount));
		vec3 h = normalize(l + v);
		float nDotL = l.z;

		// The estimator for f cos / pdf with pdf(l) = cos / pi.
		if (nDotL > 0.0f)
			albedo += DistributionCharlie(h.z, roughness) *
			          VisibilitySheen(nDotL, nDotV, roughness) * kPi;
	}
	return albedo / float(sampleCount);
}

// Hair (docs/metahuman-shading.md, "Hair cards"): Marschner et al.'s fibre ("Light Scattering from
// Human Hair Fibers", 2003), as Karis fits it for real time ("Physically Based Hair Shading in Unreal",
// 2016). Light meets a fibre at an angle to its tangent and leaves round a cone about it; three paths
// show: R, reflected off the surface, white; TT, through the fibre and out of its far side, coloured
// by what it absorbs, bright when the light is behind; TRT, in, reflected off the far wall and out,
// coloured, a second highlight. Each is a lobe along the fibre (longitudinal, a Gaussian in the half
// angle) times one round it (azimuthal). A Kajiya-Kay term stands for the light scattered among the
// strands. No n.l: a fibre has no surface normal, and the cosine of the light's angle to the fibre
// is not weighed in (Karis's form).

// The index of refraction of a fibre's keratin (Marschner et al.).
const float kHairIor = 1.55f;

// How far the cuticle's scales tilt the fibre's surface, in radians: the R lobe peaks this far
// towards the root, TT half as far and TRT three halves as far towards the tip (Marschner et al.'s
// relations; their measured tilt is 5 to 10 degrees, Karis's a little under).
const float kHairCuticleTilt = 0.07f;

// The roughness a direct light's lobes are evaluated at least at, so the narrowest, TT's, half the
// roughness's square in radians, stays wider than a pixel's worth of angle and finite.
const float kHairMinRoughness = 0.15f;

// Karis's fits (2016) for the azimuthal lobes: the IOR a ray sees in the fibre's cross-section at a
// longitudinal angle (Bravais's, as a fit: a / cos + b cos), where TT leaves round the fibre, and the
// spread of TT and TRT round it.
const float kHairBravaisA = 1.19f;
const float kHairBravaisB = 0.36f;
const float kHairTtExitBase = 0.6f;
const float kHairTtExitSlope = 0.8f;
const float kHairTtSpread = 3.65f;
const float kHairTtSpreadBias = 3.98f;
const float kHairTrtSpread = 17.0f;
const float kHairTrtSpreadBias = 16.78f;
const float kHairTrtPath = 0.8f;

// A normalised Gaussian of standard deviation width at x.
float HairGaussian(float width, float x)
{
	return exp(-0.5f * x * x / (width * width)) / (sqrt(2.0f * kPi) * width);
}

// A fibre's Fresnel term at the cosine given.
float HairFresnel(float cosine)
{
	float f0 = IorF0(kHairIor);
	return f0 + (1.0f - f0) * FresnelWeight(cosine);
}

// What light keeps of its colour through one fibre, about TT's at normal incidence: the square root of
// the hair's colour, which, for dark hair, is far brighter than the colour itself.
vec3 HairThroughFibre(Surface surface)
{
	return sqrt(clamp(surface.baseColor, vec3(0.0f), vec3(1.0f)));
}

// What a fibre along t sends towards v of a light along l by the three paths, per unit of the light's
// irradiance, by colour: R + TT + TRT. The surface's base colour is the hair's colour (Chiang et al.'s,
// from its melanin), which TT and TRT are tinted by as through the fibre; its roughness widens the
// lobes.
vec3 HairSingleScattering(Surface surface, Lobes lobes, vec3 v, vec3 l)
{
	vec3 t = lobes.hairTangent;
	float sinLight = clamp(dot(t, l), -1.0f, 1.0f);
	float sinView = clamp(dot(t, v), -1.0f, 1.0f);
	float thetaLight = asin(sinLight);
	float thetaView = asin(sinView);
	float halfAngle = 0.5f * (thetaLight + thetaView);
	float cosDifference = max(cos(0.5f * (thetaView - thetaLight)), 0.0001f);

	// The angle round the fibre between the light and the view, each projected across it.
	vec3 lightAcross = l - t * sinLight;
	vec3 viewAcross = v - t * sinView;
	float across = sqrt(dot(lightAcross, lightAcross) * dot(viewAcross, viewAcross));
	float cosPhi = across > 0.0001f ? clamp(dot(lightAcross, viewAcross) / across, -1.0f, 1.0f) : 1.0f;
	float cosHalfPhi = sqrt(clamp(0.5f + 0.5f * cosPhi, 0.0f, 1.0f));

	float roughness = max(surface.roughness, kHairMinRoughness);
	float width = roughness * roughness;
	vec3 colour = clamp(surface.baseColor, vec3(0.0f), vec3(1.0f));

	// R: off the surface, white, round the fibre as wide as the mirror's half-angle allows.
	float longitudinalR = HairGaussian(width, halfAngle + kHairCuticleTilt);
	float azimuthalR =
	    0.25f * cosHalfPhi * HairFresnel(sqrt(clamp(0.5f + 0.5f * dot(l, v), 0.0f, 1.0f)));
	vec3 scattering = vec3(lobes.hairSpecular * longitudinalR * azimuthalR);

	// TT: through the fibre, leaving round it where the cross-section's refraction sends it.
	float longitudinalTt = HairGaussian(0.5f * width, halfAngle - 0.5f * kHairCuticleTilt);
	float ior = kHairBravaisA / cosDifference + kHairBravaisB * cosDifference;
	float inverseIor = 1.0f / ior;
	float exit = cosHalfPhi * (1.0f + inverseIor * (kHairTtExitBase - kHairTtExitSlope * cosPhi));
	float exit2 = min(exit * exit, 1.0f);
	float fresnelTt = HairFresnel(cosDifference * sqrt(1.0f - exit2));
	float pathTt = sqrt(max(1.0f - exit2 * inverseIor * inverseIor, 0.0f)) / (2.0f * cosDifference);
	vec3 throughTt = pow(colour, vec3(pathTt));
	float spreadTt = exp(-kHairTtSpread * cosPhi - kHairTtSpreadBias);
	scattering = scattering + throughTt * (lobes.hairBacklit * longitudinalTt *
	                                       (1.0f - fresnelTt) * (1.0f - fresnelTt) * spreadTt);

	// TRT: in, off the far wall and out, about a half-angle's cosine of the way round.
	float longitudinalTrt = HairGaussian(2.0f * width, halfAngle - 1.5f * kHairCuticleTilt);
	float fresnelTrt = HairFresnel(0.5f * cosDifference);
	vec3 throughTrt = pow(colour, vec3(kHairTrtPath / cosDifference));
	float spreadTrt = exp(kHairTrtSpread * cosPhi - kHairTrtSpreadBias);
	scattering = scattering + throughTrt * (longitudinalTrt * (1.0f - fresnelTrt) *
	                                        (1.0f - fresnelTrt) * fresnelTrt * spreadTrt);

	return scattering;
}

// The light scattered among the strands, after Zinke et al.'s dual scattering (2008): Kajiya and Kay's
// diffuse, the sine of the light's angle to the fibre, of a colour by the side the light comes from.
// From the viewer's side of the strand it comes back after many passes, the hair's colour (Chiang et
// al.'s albedo of a mass of fibres); from behind the strand it comes through, forward, each pass about
// a fibre's (HairThroughFibre), so dark hair glows its own hue with a light behind it.
vec3 HairMultipleScattering(Surface surface, Lobes lobes, vec3 v, vec3 l)
{
	vec3 t = lobes.hairTangent;
	float sinLight = clamp(dot(t, l), -1.0f, 1.0f);
	vec3 across = v - t * dot(t, v);
	vec3 facing = dot(across, across) > 1e-8f ? normalize(across) : v;
	float behind = clamp(-dot(facing, l), 0.0f, 1.0f);
	vec3 colour =
	    mix(clamp(surface.baseColor, vec3(0.0f), vec3(1.0f)), HairThroughFibre(surface), behind);
	float kajiya = sqrt(max(1.0f - sinLight * sinLight, 0.0f));
	return colour * (lobes.hairScatter * kajiya / kPi);
}

// How deep into hair a fibre lies a metre further from the light, on average: a mass of 70 micron
// fibres a twentieth of whose volume is hair (loose hair, a best guess) crosses about one a millimetre
// (n = depth x share x 4 / (pi x diameter)).
const float kHairFibreSpacing = 0.001f;

// Both, for a light the shadow maps let the share shadow of through: the three paths shadowed so, and
// the light scattered among the strands with, besides, what comes through the hair that stops the
// rest, forward, a fibre's (HairThroughFibre) for each fibre crossed (Zinke et al.'s global
// transmittance): `past`, the depth in metres from the nearest caster towards the light, counts them,
// and one is assumed where it is unknown (negative). Near the hair's edge a strand behind a few others
// so glows its hue; behind a head, which is many fibres' depth, it does not.
vec3 HairScatteringShadowed(Surface surface, Lobes lobes, vec3 v, vec3 l, float shadow, float past)
{
	float fibres = past < 0.0f ? 1.0f : past / kHairFibreSpacing;
	vec3 leak = vec3(shadow) + (1.0f - shadow) * pow(HairThroughFibre(surface), vec3(fibres));
	return HairSingleScattering(surface, lobes, v, l) * shadow +
	       HairMultipleScattering(surface, lobes, v, l) * leak;
}

// Both: what a fibre sends towards v of a light along l.
vec3 HairScattering(Surface surface, Lobes lobes, vec3 v, vec3 l)
{
	return HairSingleScattering(surface, lobes, v, l) + HairMultipleScattering(surface, lobes, v, l);
}

#endif
