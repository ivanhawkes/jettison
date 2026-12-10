#include <jettison/scene/Components.h>

#include <jettison/math/Wave.h>

namespace Jettison::Scene
{
float LightIntensityAt(const LightComponent &light, double time)
{
	if (!light.animation)
		return light.intensity;
	const LightAnimation &animation = *light.animation;
	const float at = Math::EvaluateWave(animation.wave, time / animation.period + animation.phase);
	return light.intensity * (animation.from + (animation.to - animation.from) * at);
}
} // namespace Jettison::Scene
