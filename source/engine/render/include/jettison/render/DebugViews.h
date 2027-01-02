#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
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
	SunShadow = 10,

	// Those of cost, which a pass of their own draws over the frame (cost.glsl's kCost*).
	Texels = 11,
	TexelsAMetre = 12,
	TexelsEver = 13,
	Triangles = 14,
	TrianglesAMetre = 15,
	Levels = 16,
	Overdraw = 17,
	ShadowCost = 18,

	// A surface's own values, by the lit programs' variants in the same pass.
	Albedo = 19,
	Roughness = 20,
	Metal = 21,
	Checker = 22
};

// Whether a view is one of those of cost (docs/rendering.md, "The views of cost").
constexpr bool IsCostView(DebugView view)
{
	return view >= DebugView::Texels;
}

// Whether a view is painted over the finished frame by a pass of its own, and not by the lit programs.
constexpr bool PaintsOver(DebugView view)
{
	return view == DebugView::Rays || IsCostView(view);
}

// What a view is of, as the Views panel groups them.
enum class ViewGroup
{
	Picture,
	Light,
	Cost,
	Surface,
	Motion
};

// A colour of a view or an overlay, linear as it is drawn, and what it says, in an artist's words;
// below 0 for a line that is of none.
struct ViewColour
{
	glm::vec3 colour{0.0f};
	std::string_view means;
};

// What a cost is held against: the amount that is right, and how many times that, or how small a share
// of it, the last colour each way stands for. Both are positive, and the span over 1.
struct CostMark
{
	float right{1.0f};
	float span{2.0f};
};

// What something costs: a thing of the scene, the scene, or what a scene may come to.
struct CostTotals
{
	// Of the whole of its textures' files, on the device.
	std::uint64_t textureBytes{0};
	std::uint64_t triangles{0};
	std::uint64_t draws{0};

	// What rays are traced against for it.
	std::uint64_t structureBytes{0};
};

// One of those, as the console and the panel have it.
struct CostKind
{
	std::string_view name;
	std::string_view title;
	std::uint64_t CostTotals::*pAmount{nullptr};

	// Bytes, said and marked in MiB, and not a count.
	bool bytes{false};
};
inline constexpr std::array<CostKind, 4> kCostKinds{
    {{"textures", "Textures", &CostTotals::textureBytes, true},
     {"triangles", "Triangles", &CostTotals::triangles},
     {"draws", "Draws", &CostTotals::draws},
     {"rays", "For rays", &CostTotals::structureBytes, true}}};

// What is marked in the views of a surface's own values as what no real surface has: a colour, linear,
// all of which is under the one or over the other, which a metal may be; and a metal, away from any
// edge, between these.
struct RealSurfaces
{
	float coal{0.02f};
	float snow{0.9f};
	float halfMetalFrom{0.2f};
	float halfMetalTo{0.8f};
};

// A game's own marks (App::Shell::SetCostMarks), or these, which are best guesses.
struct CostMarks
{
	// Across a pixel, of the whole of a texture's file.
	CostMark texels{1.0f, 4.0f};

	// Along a metre of a surface.
	CostMark texelsAMetre{512.0f, 2.0f};

	// The pixels a triangle covers as it is drawn: a quarter of this, and a card shades more pixels for
	// its edges than are seen.
	CostMark triangles{16.0f, 4.0f};

	// On a square metre of a surface, of the finest level there is.
	CostMark trianglesAMetre{500.0f, 4.0f};

	// At a pixel, what is seen there the first of them.
	CostMark overdraw{4.0f, 4.0f};

	RealSurfaces surfaces{};

	// What the whole of a scene may come to.
	CostTotals scene{
	    .textureBytes = std::uint64_t{2} << 30,
	    .triangles = 1'000'000'000,
	    .draws = 2'000,
	    .structureBytes = std::uint64_t{512} << 20};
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

	// Of a view held against a mark: that, and what the amount is of. Its key starts with a colour for
	// each of kCostSteps.
	CostMark CostMarks::*pMark{nullptr};
	std::string_view unit{};

	// Whether a smaller amount is the one that costs more.
	bool lessCostsMore{false};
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

// The colours of a cost, from much less than is right to much more, and that of what none is known of:
// what cost.frag is given to paint with.
inline constexpr std::size_t kCostSteps = 5;
inline constexpr glm::vec3 kUnmeasuredColour{0.06f, 0.06f, 0.08f};
inline constexpr std::array<glm::vec3, kCostSteps> kCostColours{
    {{0.02f, 0.08f, 0.9f},
     {0.0f, 0.5f, 0.6f},
     {0.05f, 0.6f, 0.08f},
     {0.9f, 0.55f, 0.0f},
     {0.9f, 0.03f, 0.02f}}};
inline constexpr std::array<ViewColour, 6> kTexelsKey{
    {{kCostColours[0], "blurred from here"},
     {kCostColours[1], ""},
     {kCostColours[2], "right"},
     {kCostColours[3], ""},
     {kCostColours[4], "finer than the screen can show from here, as all that is far off is"},
     {kUnmeasuredColour, "No texture, or not measured: sky, water, plants, smoke, far trees"}}};
inline constexpr std::array<ViewColour, 6> kTexelsAMetreKey{
    {{kCostColours[0], "coarser than the rest"},
     {kCostColours[1], ""},
     {kCostColours[2], "right"},
     {kCostColours[3], ""},
     {kCostColours[4], "finer than the rest"},
     {kUnmeasuredColour, "No texture, or not measured: sky, water, plants, smoke, far trees"}}};
inline constexpr std::array<ViewColour, 4> kTexelsEverKey{
    {{kCostColours[2], "All of it has been wanted in this run"},
     {kCostColours[3], "Twice as wide as anything has wanted: three quarters is waste"},
     {kCostColours[4], "Four times as wide, or more"},
     {kUnmeasuredColour, "Not known: no texture, or one too small to load in parts"}}};

inline constexpr std::array<ViewColour, 6> kTrianglesKey{
    {{kCostColours[0], "large and cheap"},
     {kCostColours[1], ""},
     {kCostColours[2], "right"},
     {kCostColours[3], ""},
     {kCostColours[4], "too small to see, and dear to draw"},
     {kUnmeasuredColour, "Not measured: sky, water, plants, smoke, far trees"}}};
inline constexpr std::array<ViewColour, 6> kTrianglesAMetreKey{
    {{kCostColours[0], "plainer than the rest"},
     {kCostColours[1], ""},
     {kCostColours[2], "right"},
     {kCostColours[3], ""},
     {kCostColours[4], "finer than the rest"},
     {kUnmeasuredColour, "Not measured: sky, water, plants, smoke, far trees"}}};

// The colour of what has one level of detail alone. The finest level of what has more is in the dearest
// of a cost's colours, and each coarser one in the next, as far as there are any.
inline constexpr glm::vec3 kOneLevelColour{0.85f, 0.85f, 0.85f};
inline constexpr std::array<ViewColour, 7> kLevelsKey{
    {{kCostColours[4], "The finest level, as from near"},
     {kCostColours[3], "The second"},
     {kCostColours[2], "The third"},
     {kCostColours[1], "The fourth"},
     {kCostColours[0], "The fifth, and any coarser"},
     {kOneLevelColour, "One level alone: as dear from far off as from near"},
     {kUnmeasuredColour, "Not shown: sky, water, plants, smoke, far trees"}}};
inline constexpr glm::vec3 kNoColour{-1.0f};
inline constexpr std::array<ViewColour, 8> kOverdrawKey{
    {{kCostColours[0], "nothing before what is seen"},
     {kCostColours[1], ""},
     {kCostColours[2], "right, where a thing needs them"},
     {kCostColours[3], ""},
     {kCostColours[4], "too many"},
     {kNoColour, "Plain: most of them cut out, as leaves and fences. Striped: see-through, as glass."},
     {kNoColour, "Dotted: smoke, fire and sparks"},
     {kNoColour, "Not counted: grass and other plants of the ground, and solid things behind others"}}};
inline constexpr std::array<ViewColour, 7> kShadowCostKey{
    {{kCostColours[4], "It moved, or it bends, as people do and trees in the wind"},
     {kCostColours[3], "It stood still, and the sun moved"},
     {kCostColours[0], "Neither moved, and its shadow was drawn again all the same"},
     {kUnmeasuredColour, "In none of the sun's maps, or not measured: glass, plants, smoke, sky"},
     {kNoColour, "Dots: lamps' shadows traced here, a ray for each"},
     {{0.0f, 0.9f, 0.9f}, "One"},
     {{1.0f, 0.05f, 0.0f}, "Four, the most; green is two and yellow three"}}};

// surface_view.glsl's kFaultColour, and checker.glsl's.
inline constexpr glm::vec3 kFaultColour{1.0f, 0.0f, 1.0f};
inline constexpr std::array<ViewColour, 4> kAlbedoKey{
    {{kNoColour, "The colour each material has, with no light on it"},
     {kFaultColour, "Striped: blacker than coal, or whiter than snow. Nothing real is."},
     {kNoColour, "It still draws as it is: what it is meant to be is yours to say."},
     {kUnmeasuredColour,
      "Not shown: windows, water, grass, smoke, sky, far trees, and what only glows"}}};
inline constexpr std::array<ViewColour, 4> kRoughnessKey{
    {{{0.0f, 0.0f, 0.0f}, "0, as smooth as a mirror"},
     {{0.214f, 0.214f, 0.214f}, "0.5"},
     {{1.0f, 1.0f, 1.0f}, "1, as rough as chalk"},
     {kUnmeasuredColour,
      "Not shown: windows, water, grass, smoke, sky, far trees, and what only glows"}}};
inline constexpr std::array<ViewColour, 4> kMetalKey{
    {{{0.0f, 0.0f, 0.0f}, "No metal"},
     {{1.0f, 1.0f, 1.0f}, "Bare metal"},
     {kFaultColour, "Striped: half a metal, and no edge or dirt there to be why. Nothing real is."},
     {kUnmeasuredColour,
      "Not shown: windows, water, grass, smoke, sky, far trees, and what only glows"}}};
inline constexpr std::array<ViewColour, 5> kCheckerKey{
    {{{0.8f, 0.77f, 0.68f}, "A square is 128 texels: 25 cm at 512 texels a metre"},
     {{0.06f, 0.1f, 0.25f}, "An arrow points to the top of the texture"},
     {kNoColour, "Not square: stretched. Other squares than its neighbour's: other texels a metre."},
     {{0.18f, 0.18f, 0.18f}, "It has no texture"},
     {kUnmeasuredColour,
      "Not shown: decals, windows, water, grass, smoke, sky, far trees, and what only glows"}}};

// The amount each of the colours stands for.
inline std::array<float, kCostSteps> CostSteps(const CostMark &mark, bool lessCostsMore = false)
{
	// Halfway, by doublings.
	const float half = std::sqrt(mark.span);
	std::array<float, kCostSteps> steps{
	    mark.right / mark.span, mark.right / half, mark.right, mark.right * half,
	    mark.right * mark.span};
	if (lessCostsMore)
		std::ranges::reverse(steps);
	return steps;
}

// The views there are, in the order they are stepped through: the one list that the Views panel, the
// debug key, the console's "view" and a run's --view read (App::ViewList).
inline constexpr std::array<DebugViewInfo, 23> kDebugViews{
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
     {"texels", DebugView::Texels, ViewGroup::Cost, "Texels, from here",
      "How many texels of its finest texture lie across each pixel. Walk up to a thing before you "
      "judge it: from far off everything has too many.",
      kTexelsKey, &RenderPaths::costViews, &CostMarks::texels, "texels a pixel"},
     {"texels-metre", DebugView::TexelsAMetre, ViewGroup::Cost, "Texels, in the world",
      "How many texels of its finest texture lie along a metre of each surface, wherever you stand. "
      "Things that are seen together should match.",
      kTexelsAMetreKey, &RenderPaths::costViews, &CostMarks::texelsAMetre, "texels a metre"},
     {"texels-ever", DebugView::TexelsEver, ViewGroup::Cost, "Texels, ever wanted",
      "Which textures are larger than anything in this run has needed. Walk all over the place "
      "first, and close to things.",
      kTexelsEverKey, &RenderPaths::costViews},
     {"triangles", DebugView::Triangles, ViewGroup::Cost, "Triangles, as drawn",
      "How many pixels each triangle covers, at the level of detail that is drawn from here.",
      kTrianglesKey, &RenderPaths::costViews, &CostMarks::triangles, "pixels a triangle", true},
     {"triangles-metre", DebugView::TrianglesAMetre, ViewGroup::Cost, "Triangles, in the world",
      "How many triangles each thing has on a square metre, at its finest level of detail, wherever "
      "you stand.",
      kTrianglesAMetreKey, &RenderPaths::costViews, &CostMarks::trianglesAMetre,
      "triangles a square metre"},
     {"levels", DebugView::Levels, ViewGroup::Cost, "Levels of detail",
      "Which level of detail each thing is drawn at from here. Walk away from a thing: its colour "
      "should "
      "change, and what stays white has nothing coarser to change to.",
      kLevelsKey, &RenderPaths::costViews},
     {"overdraw", DebugView::Overdraw, ViewGroup::Cost, "Layers at each place",
      "How many layers are worked out at each pixel: what is seen there, and one more for each card, "
      "pane or puff of smoke before it, holes and all.",
      kOverdrawKey, &RenderPaths::costViews, &CostMarks::overdraw, "deep"},
     {"shadow-cost", DebugView::ShadowCost, ViewGroup::Cost, "Shadows, what they cost",
      "Why each thing is drawn again into the sun's shadow maps, and how many lamps' shadows each "
      "place takes. Where the sun's shadows are by rays, the maps are drawn for this view alone.",
      kShadowCostKey, &RenderPaths::costViews},
     {"albedo", DebugView::Albedo, ViewGroup::Surface, "Colour",
      "The colour of each material with no light on it, after its layers and decals.", kAlbedoKey,
      &RenderPaths::costViews},
     {"roughness", DebugView::Roughness, ViewGroup::Surface, "Roughness",
      "How rough each material is, after its layers and decals.", kRoughnessKey,
      &RenderPaths::costViews},
     {"metal", DebugView::Metal, ViewGroup::Surface, "Metal",
      "Which materials are metal, after their layers and decals.", kMetalKey, &RenderPaths::costViews},
     {"checker", DebugView::Checker, ViewGroup::Surface, "Checker",
      "Squares in place of each texture, laid as it is laid: to see one that is stretched, turned, or "
      "at another size than its neighbour's.",
      kCheckerKey, &RenderPaths::costViews},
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
