#include <jettison/scene/Components.h>

#include <cmath>
#include <numbers>

#include <jettison/math/Wave.h>

namespace Jettison::Scene
{
float LightLumensAt(const LightComponent &light, double time)
{
	if (!light.animation)
		return light.lumens;
	const LightAnimation &animation = *light.animation;
	const float at = Math::EvaluateWave(animation.wave, time / animation.period + animation.phase);
	return light.lumens * (animation.from + (animation.to - animation.from) * at);
}


float LightSolidAngle(const LightComponent &light)
{
	constexpr double kTurn = 2.0 * std::numbers::pi;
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
