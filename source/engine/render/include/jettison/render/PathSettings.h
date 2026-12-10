#pragma once

#include <string>

namespace Jettison::Render
{
// The optional paths the player allows (--no-meshlets, --no-ray-tracing, --no-mega-geometry, and the
// settings render.meshlets, render.rayTracing and render.megaGeometry): false turns one off on a
// device that offers it, and the log says so. A path the device lacks is off whatever these say.
struct PathSettings
{
	bool meshlets{true};
	bool rayTracing{true};
	bool megaGeometry{true};

	// The UI stencil's format forced (--ui-stencil s8, d24 or d32), so a run draws a fallback the
	// device would not choose; empty for the first the device has. Init fails for one it lacks.
	std::string uiStencil{};
};
} // namespace Jettison::Render
