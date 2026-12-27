#pragma once

namespace Jettison::Render
{
// assets/shaders/include/exposure.glsl compiled as C++ (docs/rendering.md, "Exposure"): what light is
// multiplied by at an exposure value, in the display's whites a nit.
float ExposureOf(float value);
} // namespace Jettison::Render
