#include <jettison/render/Exposure.h>

#include <glm/glm.hpp>

#include <jettison/render/FrameData.h>

namespace Jettison::Render
{
// The shaders' own source, as C++: exposure.glsl is written in the subset of GLSL that GLM accepts.
namespace Glsl
{
using namespace glm;
#include "exposure.glsl"
} // namespace Glsl

static_assert(kMeterBins == Glsl::kMeterBins);
static_assert(kMeterStride == Glsl::kMeterStride);


float ExposureOf(float value)
{
	return Glsl::ExposureOf(value);
}
} // namespace Jettison::Render
