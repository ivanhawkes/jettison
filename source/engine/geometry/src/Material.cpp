#include <jettison/geometry/Material.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <functional>
#include <set>
#include <stdexcept>

#include <jettison/geometry/GltfFile.h>
#include <jettison/math/Flicker.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>

namespace Jettison::Geometry
{
namespace
{
// The parameters that are light a surface gives of itself, in every program.
constexpr std::array<std::string_view, 4> kGlows{"emissive", "emissiveStrength", "color", "night"};

// mesh's variant for a leaf, which light comes through.
constexpr std::string_view kThroughVariant = "through";

// The shaders' own source, as C++: where alpha_test.glsl's masked depth programs read a masked
// material's base colour and cutoff, and what a pipeline reads of its vertices.
namespace Glsl
{
using namespace glm;
#define JETTISON_ALPHA_TEST_LAYOUT
#include "alpha_test.glsl"
#undef JETTISON_ALPHA_TEST_LAYOUT
#include "vertex_reads.glsl"
#define JETTISON_PARTICLE_SHEET_LAYOUT
#include "particle_sheet.glsl"
#undef JETTISON_PARTICLE_SHEET_LAYOUT
} // namespace Glsl


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterEnum<TextureFallback>("Geometry.TextureFallback")
		    .Value<TextureFallback::White>("White")
		    .Value<TextureFallback::Black>("Black")
		    .Value<TextureFallback::FlatNormal>("FlatNormal");
		RegisterEnum<ProgramBlend>("Geometry.ProgramBlend")
		    .Value<ProgramBlend::Opaque>("Opaque")
		    .Value<ProgramBlend::Transparent>("Transparent")
		    .Value<ProgramBlend::Refractive>("Refractive")
		    .Value<ProgramBlend::Masked>("Masked");
		RegisterEnum<ProgramHit>("Geometry.ProgramHit")
		    .Value<ProgramHit::Plain>("Plain")
		    .Value<ProgramHit::Surface>("Surface")
		    .Value<ProgramHit::Triplanar>("Triplanar")
		    .Value<ProgramHit::Glow>("Glow")
		    .Value<ProgramHit::Ground>("Ground")
		    .Value<ProgramHit::Pane>("Pane");
		RegisterWave();
		RegisterType<ProgramParameter>("Geometry.ProgramParameter")
		    .Field<&ProgramParameter::name>("name", Attribute::Saved)
		    .Field<&ProgramParameter::defaultValue>("default", Attribute::Saved)
		    .Field<&ProgramParameter::components>("components", Attribute::Saved)
		    .Field<&ProgramParameter::range>("range", Attribute::Saved);
		RegisterType<ProgramTexture>("Geometry.ProgramTexture")
		    .Field<&ProgramTexture::name>("name", Attribute::Saved)
		    .Field<&ProgramTexture::fallback>("fallback", Attribute::Saved)
		    .Field<&ProgramTexture::repeats>("repeats", Attribute::Saved);
		RegisterType<ProgramVariant>("Geometry.ProgramVariant")
		    .Field<&ProgramVariant::name>("name", Attribute::Saved)
		    .Field<&ProgramVariant::parameters>("parameters", Attribute::Saved)
		    .Field<&ProgramVariant::textures>("textures", Attribute::Saved)
		    .Field<&ProgramVariant::blend>("blend", Attribute::Saved)
		    .Field<&ProgramVariant::doubleSided>("doubleSided", Attribute::Saved);
		RegisterType<ProgramDefinition>("Geometry.ProgramDefinition")
		    .Field<&ProgramDefinition::blend>("blend", Attribute::Saved)
		    .Field<&ProgramDefinition::fades>("fades", Attribute::Saved)
		    .Field<&ProgramDefinition::ownAir>("ownAir", Attribute::Saved)
		    .Field<&ProgramDefinition::restless>("restless", Attribute::Saved)
		    .Field<&ProgramDefinition::streams>("streams", Attribute::Saved)
		    .Field<&ProgramDefinition::doubleSided>("doubleSided", Attribute::Saved)
		    .Field<&ProgramDefinition::laysDepth>("laysDepth", Attribute::Saved)
		    .Field<&ProgramDefinition::particles>("particles", Attribute::Saved)
		    .Field<&ProgramDefinition::hit>("hit", Attribute::Saved)
		    .Field<&ProgramDefinition::parameters>("parameters", Attribute::Saved)
		    .Field<&ProgramDefinition::textures>("textures", Attribute::Saved)
		    .Field<&ProgramDefinition::variants>("variants", Attribute::Saved);
		RegisterType<MaterialParameter>("Geometry.MaterialParameter")
		    .Field<&MaterialParameter::name>("name", Attribute::Saved)
		    .Field<&MaterialParameter::value>("value", Attribute::Saved);
		RegisterType<MaterialTexture>("Geometry.MaterialTexture")
		    .Field<&MaterialTexture::slot>("slot", Attribute::Saved)
		    .Field<&MaterialTexture::path>("path", Attribute::Saved)
		    .Field<&MaterialTexture::screen>("screen", Attribute::Saved)
		    .Field<&MaterialTexture::uv>("uv", Attribute::Saved);
		RegisterType<AnimatedParameter>("Geometry.AnimatedParameter")
		    .Field<&AnimatedParameter::name>("name", Attribute::Saved)
		    .Field<&AnimatedParameter::wave>("wave", Attribute::Saved)
		    .Field<&AnimatedParameter::period>("period", Attribute::Saved)
		    .Field<&AnimatedParameter::phase>("phase", Attribute::Saved)
		    .Field<&AnimatedParameter::from>("from", Attribute::Saved)
		    .Field<&AnimatedParameter::to>("to", Attribute::Saved);
		RegisterType<HeatStop>("Geometry.HeatStop")
		    .Field<&HeatStop::at>("at", Attribute::Saved)
		    .Field<&HeatStop::color>("color", Attribute::Saved)
		    .Field<&HeatStop::kelvin>("kelvin", Attribute::Saved)
		    .Field<&HeatStop::nits>("nits", Attribute::Saved);
		RegisterType<MaterialDefinition>("Geometry.MaterialDefinition")
		    .Field<&MaterialDefinition::program>("program", Attribute::Saved)
		    .Field<&MaterialDefinition::parameters>("parameters", Attribute::Saved)
		    .Field<&MaterialDefinition::textures>("textures", Attribute::Saved)
		    .Field<&MaterialDefinition::animated>("animated", Attribute::Saved)
		    .Field<&MaterialDefinition::vertexColor>("vertexColor", Attribute::Saved)
		    .Field<&MaterialDefinition::heat>("heat", Attribute::Saved)
		    .Field<&MaterialDefinition::heatEnd>("heatEnd", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


[[noreturn]] void Refuse(std::string_view kind, std::string_view name, const std::string &what)
{
	throw Serialise::FormatError(std::string{kind} + " '" + std::string{name} + "': " + what);
}


// Names that are given twice, in a list of things that carry one.
template <typename T, typename Name>
void RefuseRepeats(
    const std::vector<T> &items, Name name, std::string_view kind, std::string_view file,
    std::string_view what)
{
	std::set<std::string_view> seen;
	for (const T &item : items)
		if (!seen.insert(std::invoke(name, item)).second)
			Refuse(
			    kind, file,
			    std::string{what} + " '" + std::string{std::invoke(name, item)} + "' is given twice");
}


// Whether a program's parameter takes a value: each component finite, and the ones it uses within its
// range, but for a component that is the default's.
bool Admits(const ProgramParameter &parameter, const glm::vec4 &value)
{
	for (glm::length_t component = 0; component < 4; ++component)
	{
		const float given = value[component];
		if (given == parameter.defaultValue[component])
			continue;
		const bool outside = parameter.range &&
		                     component < static_cast<glm::length_t>(parameter.components) &&
		                     (given < parameter.range->x || given > parameter.range->y);
		if (!std::isfinite(given) || outside)
			return false;
	}
	return true;
}


// The item of that name, or the list's size for none.
template <typename T> std::size_t IndexOf(const std::vector<T> &items, std::string_view wanted)
{
	return static_cast<std::size_t>(std::ranges::find(items, wanted, &T::name) - items.begin());
}
} // namespace


void RegisterMaterialTypes()
{
	RegisterTypes();
}


void RegisterWave()
{
	static const bool registered = []
	{
		Reflect::RegisterEnum<Math::Wave>("Math.Wave")
		    .Value<Math::Wave::Sine>("Sine")
		    .Value<Math::Wave::Triangle>("Triangle")
		    .Value<Math::Wave::Saw>("Saw")
		    .Value<Math::Wave::Square>("Square");
		return true;
	}();
	(void)registered;
}


glm::vec3 BlackBodyColor(float kelvin)
{
	// The CIE 1931 observer's curves as sums of Gaussians, each side of a peak its own width (Wyman,
	// Sloan and Shirley 2013, "Simple Analytic Approximations to the CIE XYZ Color Matching
	// Functions"), in nanometres.
	struct Lobe
	{
		double share, peak, below, above;
	};
	constexpr std::array<std::array<Lobe, 3>, 3> kObserver{{
	    {{{1.056, 599.8, 37.9, 31.0}, {0.362, 442.0, 16.0, 26.7}, {-0.065, 501.1, 20.4, 26.2}}},
	    {{{0.821, 568.8, 46.9, 40.5}, {0.286, 530.9, 16.3, 31.1}, {0.0, 1.0, 1.0, 1.0}}},
	    {{{1.217, 437.0, 11.8, 36.0}, {0.681, 459.0, 26.0, 13.8}, {0.0, 1.0, 1.0, 1.0}}},
	}};
	constexpr int kFirst = 380;
	constexpr int kLast = 780;
	constexpr int kStep = 5;

	// Planck's second constant, in nanometre kelvins.
	constexpr double kSecond = 1.438776877e7;
	glm::dvec3 xyz{0.0};
	for (int wave = kFirst; wave <= kLast; wave += kStep)
	{
		const double length = wave;
		const double radiance =
		    std::pow(length / kFirst, -5.0) / std::expm1(kSecond / (length * double{kelvin}));
		for (glm::length_t axis = 0; axis < 3; ++axis)
			for (const Lobe &lobe : kObserver.at(static_cast<std::size_t>(axis)))
			{
				const double away =
				    (length - lobe.peak) / (length < lobe.peak ? lobe.below : lobe.above);
				xyz[axis] += radiance * lobe.share * std::exp(-0.5 * away * away);
			}
	}

	// From XYZ to linear sRGB, a column for each of its axes (IEC 61966-2-1).
	const glm::dmat3 toDisplay{3.2406,  -0.9689, 0.0557, -1.5372, 1.8758,
	                           -0.2040, -0.4986, 0.0415, 1.0570};
	const glm::dvec3 color = glm::max(toDisplay * xyz, glm::dvec3{0.0});
	return glm::vec3{color / std::max({color.r, color.g, color.b})};
}


ProgramDefinition ReadProgram(std::string_view text, std::string_view name)
{
	RegisterTypes();
	auto program = Serialise::YamlArchive::Read<ProgramDefinition>(
	    text, Serialise::FormatVersion{kProgramFormatVersion});
	if (program.parameters.size() > kMaxMaterialParameters)
		Refuse(
		    "Program", name, "has more than " + std::to_string(kMaxMaterialParameters) + " parameters");
	if (program.textures.size() > kMaterialTextureSlots)
		Refuse(
		    "Program", name,
		    "has more than " + std::to_string(kMaterialTextureSlots) + " texture slots");
	RefuseRepeats(program.parameters, &ProgramParameter::name, "Program", name, "parameter");
	RefuseRepeats(program.textures, &ProgramTexture::name, "Program", name, "texture slot");
	for (const ProgramParameter &parameter : program.parameters)
	{
		if (parameter.components < 1 || parameter.components > kMaxParameterComponents)
			Refuse(
			    "Program", name,
			    "parameter '" + parameter.name + "' uses " + std::to_string(parameter.components) +
			        " components, not 1 to " + std::to_string(kMaxParameterComponents));
		if (!parameter.range)
			continue;
		if (!std::isfinite(parameter.range->x) || !std::isfinite(parameter.range->y) ||
		    parameter.range->x > parameter.range->y)
			Refuse(
			    "Program", name,
			    "parameter '" + parameter.name + "' has a range that is not finite or not ordered");
		for (glm::length_t component = 0; component < static_cast<glm::length_t>(parameter.components);
		     ++component)
		{
			// Written so a NaN default is outside.
			const float given = parameter.defaultValue[component];
			const bool inside = given >= parameter.range->x && given <= parameter.range->y;
			if (!inside)
				Refuse(
				    "Program", name,
				    "parameter '" + parameter.name + "' has a default outside its range");
		}
	}
	for (const ProgramTexture &texture : program.textures)
		if (!texture.repeats.empty() &&
		    IndexOf(program.parameters, texture.repeats) == program.parameters.size())
			Refuse(
			    "Program", name,
			    "texture slot '" + texture.name + "' repeats by no parameter of it, '" +
			        texture.repeats + "'");
	if (program.variants.size() > kMaxProgramVariants)
		Refuse("Program", name, "has more than " + std::to_string(kMaxProgramVariants) + " variants");
	RefuseRepeats(
	    program.variants, [](const ProgramVariant &v) -> std::string_view { return v.name; }, "Program",
	    name, "variant");
	for (const ProgramVariant &variant : program.variants)
	{
		for (const std::string &parameter : variant.parameters)
			if (IndexOf(program.parameters, parameter) == program.parameters.size())
				Refuse(
				    "Program", name,
				    "variant '" + variant.name + "' names no parameter of it, '" + parameter + "'");
		for (const std::string &texture : variant.textures)
			if (IndexOf(program.textures, texture) == program.textures.size())
				Refuse(
				    "Program", name,
				    "variant '" + variant.name + "' names no texture slot of it, '" + texture + "'");
	}

	const auto at = [](const auto &items, std::size_t index, std::string_view wanted)
	{ return index < items.size() && items[index].name == wanted; };
	if (program.particles && (!at(program.parameters, Glsl::kParticleSheet, "sheet") ||
	                          !at(program.parameters, Glsl::kParticleTurn, "turn") ||
	                          !at(program.parameters, Glsl::kParticleHeat, "heatSpread") ||
	                          !at(program.parameters, Glsl::kParticleVolume, "volume") ||
	                          !at(program.textures, Glsl::kParticleMaskTexture, "mask") ||
	                          !at(program.textures, Glsl::kParticleColorTexture, "color")))
		Refuse(
		    "Program", name,
		    "is a particle's picture, so it has the parameters 'sheet', 'turn', 'heatSpread' and "
		    "'volume' and the texture slots 'mask' and 'color' first, in that order "
		    "(particle_sheet.glsl)");

	// The masked depth programs, depth_prepass_masked and shadow_depth_masked, read a masked material's
	// base colour and cutoff where mesh lays them out; laid out otherwise, it would be cut out in its
	// own pass by one alpha and in theirs by another.
	if (CanBeMasked(program))
	{
		if (!at(program.textures, Glsl::kAlphaTestBaseColorTexture, "baseColor") ||
		    !at(program.parameters, Glsl::kAlphaTestBaseColor, "baseColor") ||
		    !at(program.parameters, Glsl::kAlphaTestCutoff, "alphaTest"))
			Refuse(
			    "Program", name,
			    std::format(
			        "is masked, so it lays out its texture slot {} as 'baseColor', its parameter {} as "
			        "'baseColor' and its parameter {} as 'alphaTest', as mesh does, which the masked "
			        "depth programs read (alpha_test.glsl)",
			        Glsl::kAlphaTestBaseColorTexture, Glsl::kAlphaTestBaseColor,
			        Glsl::kAlphaTestCutoff));
	}
	return program;
}


std::string WriteProgram(const ProgramDefinition &program)
{
	RegisterTypes();
	return Serialise::YamlArchive::Write(program, Serialise::FormatVersion{kProgramFormatVersion});
}


MaterialDefinition ReadMaterial(std::string_view text, std::string_view name)
{
	RegisterTypes();
	auto material = Serialise::YamlArchive::Read<MaterialDefinition>(
	    text, Serialise::FormatVersion{kMaterialFormatVersion});
	if (material.program.empty())
		Refuse("Material", name, "names no program");
	RefuseRepeats(
	    material.parameters, [](const MaterialParameter &p) -> std::string_view { return p.name; },
	    "Material", name, "parameter");
	RefuseRepeats(
	    material.textures, [](const MaterialTexture &t) -> std::string_view { return t.slot; },
	    "Material", name, "texture slot");
	RefuseRepeats(
	    material.animated, [](const AnimatedParameter &a) -> std::string_view { return a.name; },
	    "Material", name, "animated parameter");
	for (const AnimatedParameter &animated : material.animated)
		if (!std::isfinite(animated.period) || animated.period <= 0.0 || !std::isfinite(animated.phase))
			Refuse(
			    "Material", name,
			    "animated parameter '" + animated.name + "' needs a period above zero");
	for (const MaterialTexture &texture : material.textures)
	{
		if (texture.path.empty() && texture.screen.empty())
			Refuse("Material", name, "texture slot '" + texture.slot + "' names no file and no screen");
		if (!texture.path.empty() && !texture.screen.empty())
			Refuse("Material", name, "texture slot '" + texture.slot + "' names a file and a screen");
		if (!texture.screen.empty() && texture.slot != kScreenSlot)
			Refuse(
			    "Material", name,
			    "texture slot '" + texture.slot + "' names a screen, which only '" +
			        std::string{kScreenSlot} + "' can");
	}
	return material;
}


std::string WriteMaterial(const MaterialDefinition &material)
{
	RegisterTypes();
	return Serialise::YamlArchive::Write(material, Serialise::FormatVersion{kMaterialFormatVersion});
}


namespace
{
// A particle's sheet is whole frames, as many as it holds or fewer, and shows a picture, or a volume of
// heats, which has a height and is told what its heats look like. Its numbers are finite and in their
// range already.
void CheckSheet(
    const MaterialDefinition &definition, const ResolvedMaterial &material, std::string_view name)
{
	const glm::vec4 &sheet = material.parameters.at(Glsl::kParticleSheet);
	const auto whole = [](float value) { return value >= 1.0f && value == std::floor(value); };
	if (!whole(sheet.x) || !whole(sheet.y) || !whole(sheet.z) || sheet.z > sheet.x * sheet.y)
		Refuse(
		    "Material", name,
		    std::format(
		        "a sheet of {} by {} frames cannot play {}: each is a whole number from 1, and no "
		        "more than it holds",
		        sheet.x, sheet.y, sheet.z));
	if (material.textures.at(Glsl::kParticleMaskTexture).empty() &&
	    material.textures.at(Glsl::kParticleColorTexture).empty())
		Refuse(
		    "Material", name, "is a particle's picture and names neither a mask nor a color texture");
	if (std::ranges::any_of(
	        material.animations,
	        [](const ResolvedMaterial::Animation &animated)
	        {
		        return animated.parameter == Glsl::kParticleSheet ||
		               animated.parameter == Glsl::kParticleVolume;
	        }))
		Refuse("Material", name, "animates its sheet, which plays by itself");
	const glm::vec4 &volume = material.parameters.at(Glsl::kParticleVolume);
	if (volume.x == 0.0f && volume.y == 0.0f)
		return;
	if (!whole(volume.x) || !whole(volume.y) || !(volume.z > 0.0f && volume.z <= 1.0f) ||
	    !(volume.w > 0.0f))
		Refuse(
		    "Material", name,
		    std::format(
		        "a volume of {} by {} tiles a frame, {} high and {} deep: the tiles are whole numbers "
		        "from 1, the height above 0 and no more than 1, the depth above 0",
		        volume.x, volume.y, volume.z, volume.w));
	if (definition.heat.empty() || material.textures.at(Glsl::kParticleMaskTexture).empty())
		Refuse("Material", name, "is a volume, so it has a heat and a mask that holds it");
}


// The coolest and the hottest black body a stop names: below the first there is no light to see.
constexpr float kLeastKelvin = 800.0f;
constexpr float kMostKelvin = 40000.0f;

// The light of each of a ramp's even heats, between its stops by their light, and from none at no heat
// to the first's.
void AppendRamp(
    const std::vector<HeatStop> &stops, std::string_view field, std::string_view name,
    std::vector<glm::vec4> &ramp)
{
	const auto refuse = [&](const std::string &what)
	{ Refuse("Material", name, std::string{field} + " " + what); };
	if (stops.size() > kMostHeatStops)
		refuse(std::format("has {} stops, more than {}", stops.size(), kMostHeatStops));
	std::vector<std::pair<float, glm::vec3>> lights{{0.0f, glm::vec3{0.0f}}};
	for (const HeatStop &stop : stops)
	{
		// Written so a NaN is refused.
		if (!(stop.at >= 0.0f && stop.at <= 1.0f) ||
		    (&stop != stops.data() && stop.at <= lights.back().first))
			refuse(std::format("has a stop at {}: they rise from 0 to 1", stop.at));
		if (stop.color.has_value() == stop.kelvin.has_value())
			refuse(std::format("has a stop at {} that gives not one of a color and a kelvin", stop.at));
		if (stop.kelvin && !(*stop.kelvin >= kLeastKelvin && *stop.kelvin <= kMostKelvin))
			refuse(
			    std::format(
			        "has a stop of {} kelvin, not {} to {}", *stop.kelvin, kLeastKelvin, kMostKelvin));
		const glm::vec3 color = stop.color ? *stop.color : BlackBodyColor(*stop.kelvin);
		const auto light = [](float value) { return value >= 0.0f && std::isfinite(value); };
		if (!light(color.r) || !light(color.g) || !light(color.b) || !light(stop.nits))
			refuse(std::format("has a stop at {} whose color or nits are no light", stop.at));
		if (stop.at == 0.0f)
			lights.clear();
		lights.emplace_back(stop.at, color * stop.nits);
	}
	for (std::size_t step = 0; step < kHeatSteps; ++step)
	{
		const float at = static_cast<float>(step) / static_cast<float>(kHeatSteps - 1);
		const auto next = std::ranges::upper_bound(lights, at, {}, &std::pair<float, glm::vec3>::first);
		if (next == lights.begin() || next == lights.end())
		{
			ramp.emplace_back(next == lights.end() ? lights.back().second : next->second, 0.0f);
			continue;
		}
		const auto &[from, before] = *std::prev(next);
		ramp.emplace_back(glm::mix(before, next->second, (at - from) / (next->first - from)), 0.0f);
	}
}


// A particle's ramps, worked out for the shader, which is told that it has them.
void SetHeat(const MaterialDefinition &material, std::string_view name, ResolvedMaterial &resolved)
{
	if (material.heat.empty())
	{
		if (!material.heatEnd.empty())
			Refuse("Material", name, "has a heatEnd and no heat");
		return;
	}
	AppendRamp(material.heat, "heat", name, resolved.heat);
	AppendRamp(
	    material.heatEnd.empty() ? material.heat : material.heatEnd, "heatEnd", name, resolved.heat);
	resolved.parameters.at(Glsl::kParticleHeat).y = 1.0f;
}


void SetRepeats(const ProgramDefinition &program, ResolvedMaterial &resolved)
{
	for (std::size_t slot = 0; slot < program.textures.size(); ++slot)
		if (const std::string &repeats = program.textures[slot].repeats; !repeats.empty())
			resolved.repeats[slot] = resolved.parameters[IndexOf(program.parameters, repeats)].x;
}
} // namespace


ResolvedMaterial ResolveDefaults(const ProgramDefinition &program)
{
	ResolvedMaterial resolved;
	resolved.hit = program.hit;
	for (const ProgramParameter &parameter : program.parameters)
		resolved.parameters.push_back(parameter.defaultValue);
	for (std::size_t binding = 0; binding < program.textures.size(); ++binding)
		resolved.fallbacks[binding] = program.textures[binding].fallback;
	SetRepeats(program, resolved);
	return resolved;
}


glm::vec3 FlameColor(const MaterialDefinition &material, std::string_view name)
{
	if (material.heat.empty())
		Refuse("Material", name, "has no heat, so a light can take no colour from it");
	std::vector<glm::vec4> ramps;
	AppendRamp(material.heat, "heat", name, ramps);
	if (!material.heatEnd.empty())
		AppendRamp(material.heatEnd, "heatEnd", name, ramps);
	// A sheet holds less of a heat the higher it is, taken here as the square of how far it is below
	// the most. shortcut: a guess at every sheet; weigh by the sheet's own heats if a lamp's colour
	// ever looks off.
	glm::vec3 sum{0.0f};
	for (std::size_t step = 0; step < ramps.size(); ++step)
	{
		const float below =
		    1.0f - static_cast<float>(step % kHeatSteps) / static_cast<float>(kHeatSteps - 1);
		sum += glm::vec3{ramps[step]} * (below * below);
	}
	const float most = std::max({sum.r, sum.g, sum.b});
	if (!(most > 0.0f) || !std::isfinite(most))
		Refuse("Material", name, "gives no light, so a light can take no colour from it");
	return sum / most;
}


ResolvedMaterial ResolveMaterial(
    const ProgramDefinition &program, const MaterialDefinition &material, std::string_view name)
{
	ResolvedMaterial resolved = ResolveDefaults(program);
	const auto parameterIndex = [&](const std::string &wanted)
	{
		const std::size_t index = IndexOf(program.parameters, wanted);
		if (index == program.parameters.size())
			Refuse(
			    "Material", name,
			    "program '" + material.program + "' has no parameter '" + wanted + "'");
		return index;
	};
	const auto refuseOutside = [&](std::size_t index, const std::string &what)
	{
		Refuse(
		    "Material", name,
		    what + " '" + program.parameters[index].name +
		        "' is not finite or is outside its program's range");
	};
	for (const MaterialParameter &parameter : material.parameters)
	{
		const std::size_t index = parameterIndex(parameter.name);
		if (!Admits(program.parameters[index], parameter.value))
			refuseOutside(index, "parameter");
		resolved.parameters[index] = parameter.value;
	}
	for (const AnimatedParameter &animated : material.animated)
	{
		const std::size_t index = parameterIndex(animated.name);
		if (!Admits(program.parameters[index], animated.from) ||
		    !Admits(program.parameters[index], animated.to))
			refuseOutside(index, "animated parameter");
		resolved.animations.push_back(
		    {index, animated.wave, animated.period, animated.phase, animated.from, animated.to,
		     std::ranges::find(kGlows, animated.name) != kGlows.end(),
		     animated.name == "emissiveStrength"});
	}
	for (const MaterialTexture &texture : material.textures)
	{
		const std::size_t binding = IndexOf(program.textures, texture.slot);
		if (binding == program.textures.size())
			Refuse(
			    "Material", name,
			    "program '" + material.program + "' has no texture slot '" + texture.slot + "'");
		resolved.textures[binding] = texture.path;
		resolved.uvRoles[binding] = texture.uv;
		if (!texture.screen.empty())
		{
			resolved.screen = {texture.screen, binding, parameterIndex(std::string{kScreenSlot})};
			resolved.fallbacks[binding] = TextureFallback::Black;
		}
	}
	resolved.vertexColorRole = material.vertexColor;
	SetRepeats(program, resolved);
	if (program.particles)
	{
		CheckSheet(material, resolved, name);
		SetHeat(material, name, resolved);
	}
	else if (!material.heat.empty() || !material.heatEnd.empty())
		Refuse("Material", name, "has a heat, which only a particle's picture does");

	// A variant is used where a parameter of it moves from its default or a slot of it is filled.
	const auto moved = [&](const std::string &parameter)
	{
		const std::size_t index = IndexOf(program.parameters, parameter);
		return resolved.parameters[index] != program.parameters[index].defaultValue ||
		       std::ranges::any_of(
		           resolved.animations,
		           [&](const ResolvedMaterial::Animation &a) { return a.parameter == index; });
	};
	const auto filled = [&](const std::string &texture)
	{
		const std::size_t binding = IndexOf(program.textures, texture);
		return !resolved.textures[binding].empty() ||
		       (resolved.screen && resolved.screen->binding == binding);
	};
	for (std::size_t bit = 0; bit < program.variants.size(); ++bit)
		if (std::ranges::any_of(program.variants[bit].parameters, moved) ||
		    std::ranges::any_of(program.variants[bit].textures, filled))
		{
			resolved.variants |= 1u << bit;
			if (program.hit == ProgramHit::Surface && program.variants[bit].name == kThroughVariant)
				resolved.hit = ProgramHit::Leaf;
		}
	return resolved;
}


ProgramBlend BlendOf(const ProgramDefinition &program, std::uint32_t variants)
{
	// Each blend's precedence: Transparent over Refractive over Masked over Opaque.
	const auto rank = [](ProgramBlend blend)
	{
		switch (blend)
		{
			case ProgramBlend::Transparent: return 3;
			case ProgramBlend::Refractive: return 2;
			case ProgramBlend::Masked: return 1;
			case ProgramBlend::Opaque: break;
		}
		return 0;
	};
	ProgramBlend blend = program.blend;
	for (std::size_t bit = 0; bit < program.variants.size(); ++bit)
		if ((variants & (1u << bit)) != 0 && rank(program.variants[bit].blend) > rank(blend))
			blend = program.variants[bit].blend;
	return blend;
}


bool CanBeMasked(const ProgramDefinition &program)
{
	const auto masked = [](ProgramBlend blend) { return blend == ProgramBlend::Masked; };
	return masked(program.blend) ||
	       std::ranges::any_of(program.variants, masked, &ProgramVariant::blend);
}


bool DoubleSided(const ProgramDefinition &program, std::uint32_t variants)
{
	if (BlendOf(program, variants) == ProgramBlend::Refractive)
		return false;
	if (program.doubleSided)
		return true;
	for (std::size_t bit = 0; bit < program.variants.size(); ++bit)
		if ((variants & (1u << bit)) != 0 && program.variants[bit].doubleSided)
			return true;
	return false;
}


bool MayMirror(const ProgramDefinition &program, const ResolvedMaterial &material, float reach)
{
	const auto uses = [&](std::string_view name)
	{
		const auto found = std::ranges::find(program.variants, name, &ProgramVariant::name);
		return found != program.variants.end() &&
		       (material.variants & (1u << (found - program.variants.begin()))) != 0;
	};
	if (program.hit == ProgramHit::Ground || uses("hair") || (uses("skin") && !uses("eye")))
		return false;
	if (uses("clearcoat") ||
	    (program.hit != ProgramHit::Surface && program.hit != ProgramHit::Triplanar))
		return true;

	// Where both layouts have them, as reflections.glsl's kHitMetallicRoughness and kHitOrmTexture.
	constexpr std::size_t kMetallicRoughness = 2;
	constexpr std::size_t kOrmTexture = 2;
	const auto limit =
	    std::ranges::find(program.parameters, "reflectionRoughness", &ProgramParameter::name);
	if (limit == program.parameters.end() || !material.textures[kOrmTexture].empty() ||
	    material.fallbacks[kOrmTexture] != TextureFallback::White)
		return true;
	const auto limitIndex = static_cast<std::size_t>(limit - program.parameters.begin());
	for (const ResolvedMaterial::Animation &animation : material.animations)
		if (animation.parameter == kMetallicRoughness || animation.parameter == limitIndex)
			return true;
	return material.parameters[kMetallicRoughness].y < material.parameters[limitIndex].x * reach;
}


bool TintsLight(const ProgramDefinition &program, const ResolvedMaterial &material)
{
	const ProgramBlend blend = BlendOf(program, material.variants);
	if (blend != ProgramBlend::Transparent && blend != ProgramBlend::Refractive)
		return false;
	if (program.hit != ProgramHit::Surface)
		return program.hit == ProgramHit::Pane;

	// As mesh.frag's darkensOnly has it: its parameters kBaseColor and kSpecular, and nothing let
	// through.
	constexpr std::size_t kBaseColor = 0;
	constexpr std::size_t kSpecular = 6;
	return ReadsOpaqueCopy(program, material.variants) ||
	       glm::vec3{material.parameters[kBaseColor]} != glm::vec3{0.0f} ||
	       material.parameters[kSpecular].a != 0.0f;
}


std::uint32_t VertexReads(
    const ProgramDefinition &program, const ResolvedMaterial &material, const MaterialSets &sets)
{
	if (program.hit != ProgramHit::Surface && program.hit != ProgramHit::Triplanar)
		return Glsl::kReadsAll;

	// Where both layouts have them, as mesh.frag's kEmissive and kNormalTexture.
	constexpr std::size_t kEmissive = 1;
	constexpr std::size_t kNormalTexture = 3;
	std::uint32_t reads = Glsl::kReadsAll;
	if (!sets.color)
		reads &= ~Glsl::kReadsColour;
	if (std::ranges::all_of(
	        sets.slotSets, [](std::uint8_t set) { return set == 0 || set == MaterialSets::kNoSet; }))
		reads &= ~Glsl::kReadsSets;
	const glm::vec4 &emissive = material.parameters[kEmissive];
	if ((emissive.a == 0.0f || glm::vec3{emissive} == glm::vec3{0.0f}) &&
	    std::ranges::none_of(
	        material.animations, [](const ResolvedMaterial::Animation &animation)
	        { return animation.parameter == kEmissive; }))
		reads &= ~Glsl::kReadsGlow;

	// The variants that read none: any other may. A leaf's normal map finds its own.
	std::uint32_t lobes = material.variants;
	bool leaf = false;
	for (std::size_t bit = 0; bit < program.variants.size(); ++bit)
	{
		const std::string &name = program.variants[bit].name;
		const bool through = name == kThroughVariant;
		leaf = leaf || (through && (material.variants & (1u << bit)) != 0);
		if (through || name == "doubleSided")
			lobes &= ~(1u << bit);
	}
	if (lobes == 0 &&
	    (program.hit == ProgramHit::Triplanar || leaf || material.textures[kNormalTexture].empty()))
		reads &= ~Glsl::kReadsTangent;
	return reads;
}


bool ReadsOpaqueCopy(const ProgramDefinition &program, std::uint32_t variants)
{
	if (program.blend == ProgramBlend::Refractive)
		return true;
	for (std::size_t bit = 0; bit < program.variants.size(); ++bit)
		if ((variants & (1u << bit)) != 0 && program.variants[bit].blend == ProgramBlend::Refractive)
			return true;
	return false;
}


MaterialSets ResolveSets(
    const ResolvedMaterial &material, std::span<const std::string> texCoordRoles,
    std::span<const std::string> colorRoles, std::string_view name)
{
	// The set a role names, or none for the default role the mesh lacks.
	const auto find = [&](std::span<const std::string> roles, const std::string &named,
	                      std::string_view fallback,
	                      std::string_view kind) -> std::optional<std::uint32_t>
	{
		const std::string_view role = named.empty() ? fallback : std::string_view{named};
		const auto found = std::ranges::find(roles, role);
		if (found != roles.end())
			return static_cast<std::uint32_t>(found - roles.begin());
		if (named.empty())
			return std::nullopt;
		throw std::runtime_error(
		    "material '" + std::string{name} + "' reads the " + std::string{kind} + " set '" + named +
		    "', which the mesh lacks");
	};
	MaterialSets sets;
	for (std::size_t slot = 0; slot < kMaterialTextureSlots; ++slot)
	{
		if (material.textures[slot].empty() && (!material.screen || material.screen->binding != slot))
			continue;
		const auto set =
		    find(texCoordRoles, material.uvRoles[slot], kDefaultTexCoordRole, "texture coordinate");
		if (!set)
			continue;
		sets.slotSets[slot] = static_cast<std::uint8_t>(*set);
		sets.texCoordMask |= 1u << *set;
	}
	sets.color = find(colorRoles, material.vertexColorRole, kDefaultColorRole, "colour");
	if (const auto found = std::ranges::find(colorRoles, kThicknessRole); found != colorRoles.end())
		sets.thickness = static_cast<std::uint32_t>(found - colorRoles.begin());
	return sets;
}


void EvaluateParameters(
    const ResolvedMaterial &material, double time, std::vector<glm::vec4> &out, bool calm)
{
	const std::size_t first = out.size();
	out.insert(out.end(), material.parameters.begin(), material.parameters.end());
	const auto valueAt = [](const ResolvedMaterial::Animation &animation, double when)
	{
		return glm::mix(
		    animation.from, animation.to,
		    Math::EvaluateWave(animation.wave, when / animation.period + animation.phase));
	};
	const auto strength =
	    std::ranges::find(material.animations, true, &ResolvedMaterial::Animation::strength);
	bool folded = false;
	for (const ResolvedMaterial::Animation &animation : material.animations)
	{
		glm::vec4 &value = out[first + animation.parameter];
		if (!calm || !animation.glows)
		{
			value = valueAt(animation, time);
			continue;
		}
		if (animation.strength)
			continue;

		// A colour and its nits, and the strength where that moves too, eased as the one light they
		// make: eased apart, their product would flash twice as often (Math::Calmed).
		const bool fold = strength != material.animations.end();
		const glm::vec4 eased = Math::Calmed(
		    time,
		    [&](double when)
		    {
			    const glm::vec4 at = valueAt(animation, when);
			    const float nits = at.a * (fold ? valueAt(*strength, when).x : 1.0f);
			    return glm::vec4{glm::vec3{at} * nits, nits};
		    });
		value = eased.a != 0.0f ? glm::vec4{glm::vec3{eased} / eased.a, eased.a}
		                        : glm::vec4{glm::vec3{animation.from}, 0.0f};
		folded = folded || fold;
	}
	if (calm && strength != material.animations.end())
		out[first + strength->parameter].x =
		    folded ? 1.0f : Math::Calmed(time, [&](double when) { return valueAt(*strength, when).x; });
}
} // namespace Jettison::Geometry
