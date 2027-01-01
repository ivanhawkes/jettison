#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

#include <glm/vec3.hpp>

#include <jettison/render/PathSettings.h>

namespace Jettison::Render
{
// What the surfaces are painted with in place of their light (docs/rendering.md, "The debug views"):
// debug_view.glsl's kDebugView*, which Renderer.cpp holds to these values.
enum class DebugView : std::uint32_t
{
	Shaded = 0,
	ClusterHeat = 1,
	ShadowCascades = 2,
	AmbientAccess = 3,
	Normals = 4,
	Wrinkles = 5,
	Linear = 6,
	Rays = 7,
	ShadowRays = 8,
	Motion = 9,
	SunShadow = 10
};

// What a view is of, as the Views panel groups them.
enum class ViewGroup
{
	Picture,
	Light,
	Cost,
	Surface,
	Motion
};

// A colour of a view or an overlay, linear as it is drawn, and what it says, in an artist's words.
struct ViewColour
{
	glm::vec3 colour{0.0f};
	std::string_view means;
};

struct DebugViewInfo
{
	// What the console and a run's option take.
	std::string_view name;
	DebugView view{DebugView::Shaded};
	ViewGroup group{ViewGroup::Picture};

	// As the Views panel has it, for an artist who has read no document.
	std::string_view title;
	std::string_view shows;
	std::span<const ViewColour> key;

	// The optional path without which there is nothing to show; null for none.
	const PathState RenderPaths::*pNeeds{nullptr};
};

// The keys' colours are those of the shaders' (lighting.glsl's HeatColor and CascadeColor,
// rays_view.frag's kMissColor).
inline constexpr std::array<ViewColour, 5> kLampsKey{
    {{{0.01f, 0.01f, 0.08f}, "None"},
     {{0.0f, 0.2f, 1.0f}, "One"},
     {{0.1f, 0.9f, 0.1f}, "Eight"},
     {{1.0f, 0.05f, 0.0f}, "Sixteen: each is worked out at every pixel"},
     {{1.0f, 0.0f, 1.0f}, "More than sixteen"}}};
inline constexpr std::array<ViewColour, 5> kShadowRaysKey{
    {{{0.01f, 0.01f, 0.08f}, "None"},
     {{0.0f, 0.9f, 0.9f}, "One"},
     {{0.1f, 0.9f, 0.1f}, "Two"},
     {{1.0f, 0.9f, 0.0f}, "Three"},
     {{1.0f, 0.05f, 0.0f}, "Four, the most a pixel takes"}}};
inline constexpr std::array<ViewColour, 6> kCascadesKey{
    {{{0.2f, 0.9f, 1.0f}, "The closest map, the sharpest"},
     {{1.0f, 0.25f, 0.2f}, "The first map"},
     {{0.25f, 1.0f, 0.25f}, "The second"},
     {{0.3f, 0.45f, 1.0f}, "The third"},
     {{1.0f, 0.9f, 0.2f}, "The fourth, the coarsest"},
     {{0.35f, 0.35f, 0.35f}, "Past them all: no shadow"}}};
inline constexpr std::array<ViewColour, 2> kOcclusionKey{
    {{{1.0f, 1.0f, 1.0f}, "All the light from around reaches it"}, {{0.0f, 0.0f, 0.0f}, "None does"}}};
inline constexpr std::array<ViewColour, 2> kSunShadowKey{
    {{{1.0f, 1.0f, 1.0f}, "In the sun"}, {{0.0f, 0.0f, 0.0f}, "In shadow"}}};
inline constexpr std::array<ViewColour, 3> kNormalsKey{
    {{{1.0f, 0.5f, 0.5f}, "Faces along X"},
     {{0.5f, 1.0f, 0.5f}, "Faces up"},
     {{0.5f, 0.5f, 1.0f}, "Faces along Z"}}};
inline constexpr std::array<ViewColour, 4> kWrinklesKey{
    {{{1.0f, 0.0f, 0.0f}, "The first wrinkle map"},
     {{0.0f, 1.0f, 0.0f}, "The second"},
     {{0.0f, 0.0f, 1.0f}, "The third"},
     {{0.0f, 0.0f, 0.0f}, "No wrinkles here now"}}};
inline constexpr std::array<ViewColour, 1> kRaysKey{{{{0.01f, 0.02f, 0.05f}, "A ray meets nothing"}}};
inline constexpr std::array<ViewColour, 3> kMotionKey{
    {{{0.5f, 0.5f, 0.0f}, "Still on the screen"},
     {{1.0f, 0.5f, 0.0f}, "Moving right"},
     {{0.5f, 1.0f, 0.0f}, "Moving down"}}};

// The views there are, in the order they are stepped through: the one list that the Views panel, the
// debug key, the console's "view" and a run's --view read (App::ViewList).
inline constexpr std::array<DebugViewInfo, 11> kDebugViews{
    {{"shaded", DebugView::Shaded, ViewGroup::Picture, "Shaded", "The picture as it is played.", {}},
     {"linear",
      DebugView::Linear,
      ViewGroup::Picture,
      "No tone mapping",
      "The light as it is worked out, cut off at white, to hold against another program's picture.",
      {}},
     {"clusters", DebugView::ClusterHeat, ViewGroup::Light, "Lamps at each place",
      "How many lamps reach each part of the view.", kLampsKey},
     {"shadow-rays", DebugView::ShadowRays, ViewGroup::Light, "Lamps' shadow rays",
      "How many lamps' shadows are traced at each pixel.", kShadowRaysKey, &RenderPaths::rayShadows},
     {"cascades", DebugView::ShadowCascades, ViewGroup::Light, "Sun's shadow maps",
      "Which of the sun's shadow maps each place reads.", kCascadesKey},
     {"sun-shadow", DebugView::SunShadow, ViewGroup::Light, "Sun and shadow",
      "How much of the sun reaches each place, whatever shades it.", kSunShadowKey},
     {"occlusion", DebugView::AmbientAccess, ViewGroup::Light, "Light from around",
      "How much of the light from all around each place is open to.", kOcclusionKey},
     {"normals", DebugView::Normals, ViewGroup::Surface, "Normals",
      "Which way each surface faces, with its normal map.", kNormalsKey},
     {"wrinkles", DebugView::Wrinkles, ViewGroup::Surface, "Wrinkles",
      "How strongly each wrinkle map shows on a face. What has none is as it is played.", kWrinklesKey},
     {"rays", DebugView::Rays, ViewGroup::Surface, "What rays meet",
      "The world as shadows and reflections by rays see it. A thing missing here casts no such "
      "shadow and is in no mirror.",
      kRaysKey, &RenderPaths::rayTracing},
     {"motion", DebugView::Motion, ViewGroup::Motion, "Motion",
      "How far each pixel moved since the last frame, an eighth of the colour to a pixel.",
      kMotionKey}}};

constexpr const DebugViewInfo &InfoOf(DebugView view)
{
	for (const DebugViewInfo &info : kDebugViews)
		if (info.view == view)
			return info;
	return kDebugViews.front();
}
} // namespace Jettison::Render
