#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace Jettison::Render
{
// What a rougher surface mirrors by rays, blurred as its roughness says, and how well
// (docs/rendering.md, "Glossy reflections"): On has a ray for a quarter of the pixels each
// frame, High one for each, for a good card. In the order a screen lists them, with their names on the
// command line and in the settings (--glossy-reflections, render.glossyReflections).
enum class GlossyReflections : std::uint8_t
{
	Off,
	On,
	High
};
inline constexpr std::array<std::pair<std::string_view, GlossyReflections>, 3> kGlossyReflectionsNames{
    {{"high", GlossyReflections::High},
     {"on", GlossyReflections::On},
     {"off", GlossyReflections::Off}}};

// The optional paths the player allows (--no-meshlets, --no-ray-tracing, --no-opacity-micromaps,
// --no-mega-geometry, and the settings render.meshlets, render.rayTracing, render.opacityMicromaps and
// render.megaGeometry): false turns one off on a device that offers it, and the log says so. A path the
// device lacks is off whatever these say.
struct PathSettings
{
	bool meshlets{true};
	bool rayTracing{true};
	bool opacityMicromaps{true};
	bool megaGeometry{true};

	// The sun's shadows by a ray in place of the cascades, and the shadows of the local lights that
	// cast them, which are drawn no other way (--ray-shadows, --no-ray-shadows, the setting
	// render.rayShadows), on the ray-tracing path. Without a word either way they are on, except on a
	// CPU device, whose rays are slow (docs/rendering.md, "Sun shadows"). True draws them there too, so
	// the shell gives it for the command line's word alone, never for a setting's.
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

	// The sun's shadow by rays as wide at its edge as the sun's disc makes it (--soft-shadows,
	// --no-soft-shadows, the setting render.softShadows), on the ray-traced shadows' path
	// (docs/rendering.md, "Soft shadows"); and a ball light by its whole outline ("Light shapes").
	bool softShadows{false};

	// On the ray-traced reflections' path.
	GlossyReflections glossyReflections{GlossyReflections::Off};

	// The game UI's curves and slopes blended with what is behind them (--smooth-ui, --no-smooth-ui,
	// the setting render.smoothUi; docs/ui.md, "Edges"); empty for on, but on a CPU.
	std::optional<bool> smoothUi{};

	// The UI stencil's format forced (--ui-stencil s8, d24 or d32), so a run draws a fallback the
	// device would not choose; empty for the first the device has. Init fails for one it lacks.
	std::string uiStencil{};
};

// What keeps a path off: the player; that the device is a CPU and nothing asks for it there; what the
// device lacks; or that the path it is drawn on is off.
enum class PathOff
{
	None,
	Switched,
	Cpu,
	Device,
	RayTracing,
	RayShadows,
	RayReflections
};

// Whether a path runs, and when it does not, why, in the log's words and as a reason a screen can word.
struct PathState
{
	bool enabled{false};
	std::string why;
	PathOff off{PathOff::None};
};

struct RenderPaths
{
	// Mesh and task shaders drawing clusters of triangles; the indexed path without.
	PathState meshlets;

	// Ray queries over acceleration structures; the screen-space and cascaded effects without.
	PathState rayTracing;

	// The sun's and the local lights' shadows by rays, on the ray tracing path; the cascades and none
	// without.
	PathState rayShadows;

	// Ambient occlusion by rays, on the ray tracing path; from the screen's depth without.
	PathState rayOcclusion;

	// What smooth surfaces mirror by rays, on the ray-traced shadows' path, whose programs trace it;
	// the environment's cube without.
	PathState rayReflections;

	// The sun's shadow with the width of its disc, on the ray-traced shadows' path under temporal
	// anti-aliasing; its hard edge without.
	PathState softShadows;

	// What rougher surfaces mirror by rays, on the ray-traced reflections' path under temporal
	// anti-aliasing; the environment's cube without.
	PathState glossyReflections;
	GlossyReflections glossyLevel{GlossyReflections::Off};

	// What rays meet of a cut-out looked up by the device, in micromaps on the ray tracing path's
	// structures; its texture looked into at every crossing without, the same picture.
	PathState opacityMicromaps;

	// The debug views of cost (docs/rendering.md, "The views of cost"), which nothing else needs.
	PathState costViews;

	// Cluster acceleration structures, built on the ray tracing path's structures; plain
	// bottom-level structures without.
	PathState megaGeometry;

	// The game UI drawn at several samples a pixel; at one without, its curves in steps.
	PathState smoothUi;
};
} // namespace Jettison::Render
