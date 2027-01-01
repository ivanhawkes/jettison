#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <span>

#include <jettison/math/Intersect.h>
#include <jettison/render/Camera.h>
#include <jettison/render/Mesh.h>
#include <jettison/render/Shadows.h>

namespace Jettison::Render
{
// What the frame leaves out before anything is recorded (docs/rendering.md, "The frame"): draws
// and lights outside the view, draws and lights behind a planet's horizon, and casters that cannot
// reach a shadow cascade's map; and which level of detail each draw takes. Everything here is in
// render space, metres from the camera, in double precision: a planet's centre is ten thousand
// kilometres off, and its horizon is tested against a platform a hundred metres away.

// A model's bounds through a transform into render space: the centre transformed, the radius scaled
// by the transform's largest axis, so a sphere stretched to a vehicle's length still holds it.
Math::DSphere TransformBounds(const ModelBounds &bounds, const glm::dmat4 &renderTransform);

// The transform's largest, middle and smallest scale along its own axes.
double MaxScale(const glm::dmat4 &transform);

double MiddleScale(const glm::dmat4 &transform);

double MinScale(const glm::dmat4 &transform);

// The view's planes in render space: the near plane and the four sides. There is no far plane; the
// projection's is at infinity (ReversedInfinitePerspective).
using Frustum = Math::DFrustum<5>;

Frustum ViewFrustum(const CameraView &camera, double aspect);

// A plane of render space's for places taken from another there.
inline glm::vec4 PlaneAbout(const glm::dvec4 &plane, const glm::dvec3 &from)
{
	return glm::vec4{glm::dvec4{glm::dvec3{plane}, plane.w + glm::dot(glm::dvec3{plane}, from)}};
}

// A planet as something that hides what is behind it: a sphere wholly inside the surface it draws,
// so whatever it hides is hidden by the mesh too.
struct HorizonOccluder
{
	Math::DSphere sphere;
};

// Whether the occluder hides the whole sphere from the camera, at the origin. It does when the sphere
// is inside the cone the occluder's silhouette makes and beyond the plane of its horizon: the visible
// cap of the occluder lies wholly in front of that plane, so every line of sight in the cone meets the
// occluder before it reaches the plane. A camera inside the occluder is hidden from nothing.
bool Occludes(const HorizonOccluder &occluder, const Math::DSphere &sphere);

// Whether a caster can draw into a cascade's map: its sphere reaches into the prism the map's square
// makes from its far side towards the sun, without end, since the shadow pass clamps the depth of a
// caster further sunwards than the map to the map's sun side, and it still shadows the map. The test
// is exact for the sphere: a planet beside the platform is left out unless some of it is sunwards of
// the map's far side over the square itself.
bool CastsInto(const ShadowCascade &cascade, const Math::DSphere &sphere);

// What a level of detail is chosen against: how many pixels an error at one metre's distance covers,
// at the centre of the view (the viewport's height over twice the tangent of half the vertical field
// of view), and how many it may cover.
struct LodSelection
{
	double pixelsPerRadian{1.0};
	double thresholdPixels{1.0};
	double nearPlane{0.1};

	// Where, in render space, distances are from: the camera, unless the culling is held still
	// elsewhere.
	glm::dvec3 from{0.0};
};

// Where what is drawn is chosen from while the culling is held still (docs/rendering.md, "The culling
// held still"): the camera as it stood, and the shape of its view.
struct HeldCulling
{
	CameraView camera;
	double aspect{1.0};
};

LodSelection MakeLodSelection(const CameraView &camera, double viewportHeight, double thresholdPixels);

// The pixels an error of `error` metres covers on the sphere's nearest point to the camera, or at
// the near plane for a camera inside it.
double ProjectedError(double error, const Math::DSphere &sphere, const LodSelection &selection);

// How large on the screen the leaves of a tree far off are, in pixels, where its parts take over from
// it whole, and where they begin to.
inline constexpr double kTreePartsWhole = 4.7;
inline constexpr double kTreePartsFrom = 3.5;

// How far a tree in the sphere has gone over from the one merged mesh it is far off, 0, to its parts,
// 1, by the size of that mesh's triangles in metres (docs/trees.md).
float TreePartsShare(double grain, const Math::DSphere &sphere, const LodSelection &selection);

// What a draw's streamed textures are wanted by (docs/rendering.md, "Streaming textures"): the most
// pixels a unit of its model covers anywhere in its bounds as the view draws it (TexelPixelsOf), 0
// outside the view; and as the finest cascade it casts into draws it (CascadeTexelPixels), 0 for none,
// which a masked material's shadow samples its base colour by (shadow_depth_masked.frag).
struct TexelPixels
{
	double view{0.0};
	double cast{0.0};
};

// The view's terms for TexelPixelsOf, made once a frame: its frustum and rotation, and the pixels a
// metre covers at a metre's depth, stretched as the frustum's corners stretch a surface square to the
// ray, the most anywhere in the view.
struct TexelView
{
	Frustum frustum;
	glm::dmat3 rotation{1.0};
	double pixelsAtMetre{0.0};
	double nearPlane{0.0};
};

TexelView MakeTexelView(const CameraView &camera, double width, double height);

// At the bounds' nearest depth, not nearer than the near plane, by its transform's largest scale, so a
// unit along the axis that stretches most is counted at its most; 0 outside the view. Or least, where
// that is more, which is found without testing the view.
double TexelPixelsOf(
    const TexelView &view, const Math::DSphere &bounds, double scale, double least = 0.0);

// The pixels a unit of a model covers in a cascade's map, by its transform's largest scale. A cascade
// is orthographic, so it is the same at any distance along the sun's direction, and a caster far
// sunwards of the map, which CastsInto keeps, is drawn into it as finely as one beside it.
double CascadeTexelPixels(const ShadowCascade &cascade, double scale);

// Whether a draw is too small to see: its breadth (a model's radius times its transform's middle
// scale, so a long thin stroke is as narrow as it is wide and a flat plate as wide as it is long),
// projected at the sphere's nearest point, covers less than the pixels. Something narrower than a
// pixel in two of its three directions draws nothing a viewer could tell from its absence, and on a
// software rasteriser each of its triangles still shades a whole block of pixels.
bool TooSmallToSee(
    double breadth, const Math::DSphere &sphere, const LodSelection &selection, double pixels);

// The pixels a level of detail's error may cover where it is drawn, unless the renderer is told
// otherwise (IRenderer::SetLodThreshold).
inline constexpr float kDefaultLodThreshold = 1.0f;

// How far past the threshold a draw's level is kept, as a factor either way: a quarter, so a camera
// that drifts a few percent nearer and back near a switch's distance does not swap the level each
// frame, and the error drawn never covers more than a pixel and a quarter at the default threshold.
inline constexpr double kLodHysteresis = 1.25;

// The coarsest level whose error, scaled by `scale` and projected, covers no more than the
// threshold; the finest when none does. The level the draw took last frame, when it has one, is kept
// while its own error covers no more than kLodHysteresis times the threshold and the next coarser
// level's covers more than the threshold over kLodHysteresis, so a draw near a switch's distance
// changes level once as it passes, not back and forth. A previous level the model does not have is
// none.
std::uint32_t SelectLod(
    std::span<const ModelLod> lods, double scale, const Math::DSphere &sphere,
    const LodSelection &selection, std::optional<std::uint32_t> previous = std::nullopt);
} // namespace Jettison::Render
