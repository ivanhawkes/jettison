#pragma once

#include <optional>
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

	// The sun's shadows by a ray in place of the cascades, and the shadows of the local lights that
	// cast them, which are drawn no other way (--ray-shadows, --no-ray-shadows, the setting
	// render.rayShadows), on the ray-tracing path. Without a word either way they are on, except on a
	// CPU device, whose rays are slow (docs/rendering.md, "Sun shadows").
	std::optional<bool> rayShadows{};

	// Ambient occlusion by rays in place of the screen's depth, where ambient occlusion is on
	// (--ray-occlusion, --no-ray-occlusion, the setting render.rayOcclusion), on the ray-tracing path;
	// without a word either way as rayShadows is (docs/rendering-effects.md, "Ambient occlusion by
	// rays").
	std::optional<bool> rayOcclusion{};

	// What a smooth surface mirrors by a ray in place of the environment's cube (--ray-reflections,
	// --no-ray-reflections, the setting render.rayReflections), on the ray-traced shadows' path;
	// without a word either way as rayShadows is (docs/rendering.md, "Reflections by rays").
	std::optional<bool> rayReflections{};

	// The UI stencil's format forced (--ui-stencil s8, d24 or d32), so a run draws a fallback the
	// device would not choose; empty for the first the device has. Init fails for one it lacks.
	std::string uiStencil{};
};
} // namespace Jettison::Render
