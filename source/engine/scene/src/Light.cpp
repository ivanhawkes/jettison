#include <jettison/scene/Components.h>

#include "FlickerFile.h"

#include <cmath>
#include <numbers>

#include <jettison/math/Flicker.h>
#include <jettison/math/Wave.h>
#include <jettison/reflect/Reflect.h>

namespace Jettison::Scene
{
void RegisterFlicker()
{
	static const bool registered = []
	{
		using namespace Reflect;
		using Math::Flicker;
		using Math::FlickerKind;
		RegisterEnum<FlickerKind>("Math.FlickerKind")
		    .Value<FlickerKind::Tube>("tube")
		    .Value<FlickerKind::Flame>("flame")
		    .Value<FlickerKind::Fault>("fault");
		RegisterType<Flicker>("Math.Flicker")
		    .Field<&Flicker::kind>("kind", Attribute::Saved | Attribute::Alone)
		    .Field<&Flicker::seed>("seed", Attribute::Saved)
		    .Field<&Flicker::start>("start", Attribute::Saved)
		    .Field<&Flicker::strikes>("strikes", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


bool IsFlicker(const Math::Flicker &flicker)
{
	return std::isfinite(flicker.start) && flicker.strikes >= 0 &&
	       flicker.strikes <= Math::kMostStrikes;
}


namespace
{
float ShareAt(const LightAnimation &animation, double time)
{
	const float at =
	    animation.flicker
	        ? Math::EvaluateFlicker(*animation.flicker, time)
	        : Math::EvaluateWave(animation.wave, time / animation.period + animation.phase);
	return animation.from + (animation.to - animation.from) * at;
}


float ShareAt(const LightAnimation &animation, const LightMoment &moment)
{
	const auto shareAt = [&](double time) { return ShareAt(animation, time); };
	return moment.calm ? Math::Calmed(moment.time, shareAt) : shareAt(moment.time);
}
} // namespace


LightOutput LightOutputAt(
    const LightComponent &light, const LightLevelComponent *pLevel, const LightMoment &moment)
{
	LightOutput output{0.0f, pLevel != nullptr ? pLevel->color.value_or(light.color) : light.color};
	if (!light.active && pLevel == nullptr)
		return output;
	const bool turns = pLevel != nullptr && pLevel->turns;
	if (moment.calm && (light.animation || turns))
	{
		// What is emitted, and the share of the lumens beside it, eased once: the factors eased apart
		// and multiplied would flash twice as often (Math::Calmed). The moments are asked for in order.
		std::size_t turn = 0;
		const glm::vec4 eased = Math::Calmed(
		    moment.time,
		    [&](double time)
		    {
			    SequenceLightLevel level{1.0f, output.color};
			    if (turns)
				    level = (*pLevel->turns)[turn++];
			    else if (pLevel != nullptr)
				    level.brightness = pLevel->brightness;
			    const float share =
			        level.brightness * (light.animation ? ShareAt(*light.animation, time) : 1.0f);
			    return glm::vec4{level.color.value_or(light.color) * share, share};
		    });
		output.share = eased.w;
		if (output.share != 0.0f)
			output.color = glm::vec3{eased} / output.share;
		return output;
	}
	output.share = pLevel != nullptr ? pLevel->brightness : 1.0f;
	if (light.animation)
		output.share *= ShareAt(*light.animation, moment);
	return output;
}


float FogDensityAt(const FogComponent &fog, const FogLevelComponent *pLevel, const LightMoment &moment)
{
	const float share = fog.animation ? ShareAt(*fog.animation, moment) : 1.0f;
	return fog.density * share * (pLevel != nullptr ? pLevel->share : 1.0f);
}


float LightLumensAt(const LightComponent &light, double time)
{
	return light.animation ? light.lumens * ShareAt(*light.animation, time) : light.lumens;
}


float LightSolidAngle(const LightComponent &light)
{
	constexpr double kTurn = 2.0 * std::numbers::pi;

	// Of one brightness from wherever it is seen, a panel is as bright as the cosine to its middle, and
	// a tube, its ends left out, as the sine to its length.
	if (light.shape == LightShape::Panel)
		return std::numbers::pi_v<float>;
	if (light.shape == LightShape::Tube)
		return std::numbers::pi_v<float> * std::numbers::pi_v<float>;
	if (light.type != LightType::Spot)
		return static_cast<float>(2.0 * kTurn);

	// The falloff is the square of the share of the way, in cosines, from the outer angle to the inner
	// (clusters.glsl's SpotAttenuation), and a ring of the cone's solid angle is its step in cosine: so
	// all of what is inside the inner, and a third of what is between. One less a cosine is taken as
	// twice a squared sine, which keeps its digits for a narrow cone.
	const auto cap = [](float angle)
	{
		const double sine = std::sin(double{angle} * 0.5);
		return 2.0 * sine * sine;
	};
	const double inner = cap(light.innerConeAngle);
	const double outer = cap(light.outerConeAngle);
	return static_cast<float>(kTurn * (inner + (outer - inner) / 3.0));
}
} // namespace Jettison::Scene
