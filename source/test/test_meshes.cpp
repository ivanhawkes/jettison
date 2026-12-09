#include <fastgltf/core.hpp>
#include <glm/ext/vector_uint4_sized.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <map>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/math/Integer.h>

// jettison_test_meshes <directory>: the dense test meshes, written as GLB files under <directory>, the
// test content's tree the cook reads (docs/dense-geometry-and-ray-tracing.md, "The cook"): four
// asteroids, displaced icospheres, and a station's kit of a corridor, a junction, a panel, a hab and a
// truss, the last two dense and many-parted, to show meshlets at their best. Each has positions,
// texture coordinates and a material, and no normals, which the cook makes (but the material ball's
// below, whose normals are the sphere's own); the panel
// has a second set, its trim, which its cook settings name (station-panel.glb.yaml). Beside them, the
// characters' jointed figure: three meshes, two skins and a clip, and a face of ARKit's 52 shapes and a
// clip of their weights (docs/characters.md), a window of an opaque frame and a glass pane in one
// mesh, the material balls' sphere, an eye with its lids and its blended overlays, a blended sheet
// whose colour set's alpha fades across it, and a tuft of alpha-tested hair cards. The same
// bytes every run, in every build type: nothing random and nothing timed, and no contraction into FMAs
// (source/test/CMakeLists.txt).

using namespace Jettison;

namespace
{
constexpr Core::Category kMeshes{"test-meshes"};

constexpr float kPi = std::numbers::pi_v<float>;

constexpr float kTau = 2.0f * kPi;

// Each subdivision splits every triangle in four, from the icosahedron's twenty.
constexpr int kLargeAsteroidSubdivisions = 6;

constexpr int kSmallAsteroidSubdivisions = 5;

// Lumps over the whole body, and finer relief over them, as fractions of the radius.
constexpr float kLumpAmplitude = 0.18f;

constexpr glm::vec3 kLumpFrequency{3.0f, 5.0f, 2.0f};

constexpr float kReliefAmplitude = 0.03f;

constexpr glm::vec3 kReliefFrequency{17.0f, 23.0f, 19.0f};

// A crater's rim, beyond its bowl: its height as a fraction of the bowl's depth, and its width as a
// fraction of the bowl's radius.
constexpr float kCraterRimHeight = 0.3f;

constexpr float kCraterRimWidth = 0.5f;

struct Crater
{
	glm::vec3 direction;

	// The bowl's angular radius, in radians, and its depth, a fraction of the asteroid's radius.
	float radius;
	float depth;
};

constexpr std::array kCraters{
    Crater{{0.6f, 0.7f, 0.2f}, 0.45f, 0.08f}, Crater{{-0.5f, 0.1f, 0.8f}, 0.3f, 0.06f},
    Crater{{0.1f, -0.9f, -0.3f}, 0.6f, 0.1f}, Crater{{-0.7f, -0.4f, -0.5f}, 0.2f, 0.04f}};

struct Asteroid
{
	std::string_view path;
	int subdivisions;

	// Metres, and the body's scale along each axis, so neither is a sphere.
	float radius;
	glm::vec3 stretch;

	// Moves the lumps, so the two bodies differ in shape as well as size.
	float phase;
};

// 81,920 and 20,480 triangles, so the cook's levels of detail have detail to take away.
constexpr std::array kAsteroids{
    Asteroid{
        "models/asteroids/asteroid-large.glb",
        kLargeAsteroidSubdivisions,
        40.0f,
        {1.0f, 0.8f, 1.3f},
        0.0f},
    Asteroid{
        "models/asteroids/asteroid-small.glb",
        kSmallAsteroidSubdivisions,
        12.0f,
        {1.2f, 0.9f, 0.9f},
        1.7f},

    // The asteroid field's other rocks (scene/field.yaml): a long shard and a squat chunk.
    Asteroid{
        "models/asteroids/asteroid-shard.glb",
        kSmallAsteroidSubdivisions,
        9.0f,
        {1.7f, 0.6f, 0.8f},
        2.9f},
    Asteroid{
        "models/asteroids/asteroid-chunk.glb",
        kSmallAsteroidSubdivisions,
        7.0f,
        {1.0f, 1.1f, 0.85f},
        4.6f}};

// The station's kit, in metres: a corridor is a ribbed hull round an inner wall, open at both ends,
// which a junction crosses with a second; a panel is a plate of tiles parted by grooves. Their
// surfaces are cut finer than their shapes need, so the cook's levels have flat runs to merge.
constexpr std::string_view kCorridorPath = "models/station/station-corridor.glb";

constexpr std::string_view kJunctionPath = "models/station/station-junction.glb";

constexpr std::string_view kPanelPath = "models/station/station-panel.glb";

constexpr float kCorridorRadius = 1.5f;

constexpr float kCorridorLength = 6.0f;

constexpr float kWallThickness = 0.2f;

constexpr float kRibSpacing = 1.0f;

constexpr float kRibWidth = 0.2f;

constexpr float kRibHeight = 0.12f;

constexpr int kTubeSegmentsAround = 48;

constexpr int kTubeSegmentsAlong = 96;

constexpr float kPanelSize = 4.0f;

constexpr int kPanelCells = 128;

constexpr int kPanelTiles = 4;

// The panel's trim set repeats across it twice where its unique set spans it once, so it is plain which
// set a texture is read through.
constexpr float kPanelTrimRepeats = 2.0f;

constexpr float kPanelGrooveWidth = 0.06f;

constexpr float kPanelGrooveDepth = 0.04f;

// The hab, a pressurised module about Y with a docking port at its foot and its top: a cylinder of
// plates parted by seams and girdled by hoops, domed at each end, with pipes along it on brackets
// and equipment boxes over it. Cut to about 8 cm everywhere, so the cook's finest level holds every
// seam and its coarser cuts flatten them as the hab draws smaller: 229,000 triangles of hull of its
// 257,000, the meshlets' showcase in the station kit's scene (scene/kit.yaml).
constexpr std::string_view kHabPath = "models/station/station-hab.glb";

constexpr float kHabRadius = 4.0f;

// The cylinder's half length, and each dome's height past it.
constexpr float kHabHalfLength = 12.0f;

constexpr float kHabDomeHeight = 1.7f;

constexpr float kPortRadius = 1.0f;

constexpr float kPortLength = 0.8f;

// How far a port's flange stands out from it, and its width, where it meets the dome.
constexpr float kPortFlange = 0.35f;

constexpr float kPortFlangeWidth = 0.25f;

constexpr int kHabSegmentsAround = 256;

constexpr int kHabRings = 448;

// The points of the profile's polyline along each dome.
constexpr int kHabDomeSteps = 24;

constexpr int kHabPlatesAround = 16;

constexpr float kHabPlateLength = 2.0f;

constexpr float kHabSeamWidth = 0.12f;

constexpr float kHabSeamDepth = 0.04f;

// How far a plate's middle stands proud of its edges.
constexpr float kHabPlateBulge = 0.03f;

constexpr float kHabHoopSpacing = 6.0f;

constexpr float kHabHoopWidth = 0.4f;

constexpr float kHabHoopHeight = 0.15f;

// The pipes run the cylinder's length, evenly round it between the plates' seams, their centres
// standing off the hull, held by a bracket every kHabBracketSpacing.
constexpr int kHabPipes = 4;

constexpr float kHabPipeRadius = 0.14f;

constexpr float kHabPipeStandoff = 0.35f;

constexpr float kHabBracketSpacing = 3.0f;

constexpr glm::vec3 kHabBracketSize{0.12f, 0.36f, 0.3f};

constexpr int kPipeSides = 20;

constexpr int kPipeRings = 160;

// The equipment boxes: how many are tried, the range of each side's length (along the hull's curve,
// out from it and along it), and how far from the pipes each stays, as a share of a turn (75 cm),
// where a try too near one is dropped.
constexpr int kHabBoxes = 240;

constexpr glm::vec3 kHabBoxSmallest{0.3f, 0.15f, 0.3f};

constexpr glm::vec3 kHabBoxLargest{1.1f, 0.55f, 1.4f};

constexpr float kHabBoxPipeClearance = 0.03f;

// The truss, a square lattice girder along Y from its foot: four longerons, a square of struts at
// each bay's ends and a diagonal across each face of each bay, every joint a node block. Thin parts
// a meshlet each, which the cone and the planes cull, and which the coarser cuts merge.
constexpr std::string_view kTrussPath = "models/station/station-truss.glb";

constexpr float kTrussLength = 16.0f;

constexpr float kTrussWidth = 1.6f;

constexpr int kTrussBays = 10;

constexpr float kLongeronRadius = 0.08f;

constexpr float kStrutRadius = 0.045f;

constexpr int kLongeronSides = 16;

constexpr int kLongeronRings = 96;

constexpr int kStrutSides = 10;

constexpr int kStrutRings = 6;

constexpr float kTrussNode = 0.22f;

// The golden ratio's fraction, which spreads a sequence evenly over [0, 1).
constexpr float kGoldenFraction = 0.618033988f;

// The jointed figure (docs/characters.md, "Test content"), nearly 2 m tall, facing +Z: a body skinned
// to its hips and chest, a head skinned to its neck by a skin of its own, and a visor that a child node
// of the neck carries with no skin, three meshes over one hierarchy, with a clip that leans the chest
// and nods the head.
constexpr std::string_view kFigurePath = "models/characters/figure.glb";

// Metres: the hips above the figure's foot, and each joint above the one before.
constexpr float kHipsHeight = 0.95f;

constexpr float kChestRise = 0.4f;

constexpr float kNeckRise = 0.3f;

// The body's lathe, from the figure's foot to its neck, at its widest; the waist, where the body passes
// from the hips' joint to the chest's, and how far below and above it the two are blended.
constexpr float kBodyBottom = 0.0f;

constexpr float kBodyTop = 1.66f;

constexpr float kBodyRadius = 0.21f;

constexpr float kWaistHeight = 1.15f;

constexpr float kWaistBlend = 0.12f;

// The share of its radius the body loses at the waist.
constexpr float kWaistNarrowing = 0.1f;

constexpr int kBodySegmentsAround = 64;

constexpr int kBodySegmentsAlong = 96;

// The head, its centre above the neck's joint.
constexpr int kHeadSubdivisions = 4;

constexpr float kHeadRadius = 0.15f;

constexpr float kHeadRise = 0.16f;

// The visor's size, and its node's place from the neck's.
constexpr glm::vec3 kVisorSize{0.22f, 0.07f, 0.06f};

constexpr glm::vec3 kVisorPlace{0.0f, 0.18f, 0.15f};

// The clip: a key every half second of two, the chest's lean about Z and the neck's nod about X, in
// radians.
constexpr std::string_view kFigureClip = "Sway";

constexpr std::array kSwayTimes{0.0f, 0.5f, 1.0f, 1.5f, 2.0f};

constexpr std::array kChestLean{0.0f, 0.3f, 0.0f, -0.3f, 0.0f};

constexpr std::array kNeckNod{0.0f, -0.25f, 0.0f, 0.25f, 0.0f};

// The figure of authored levels of detail (docs/characters.md, "J77. Authored levels of detail"): the
// body alone, three times over, as body_lod0 to body_lod2, each level a node, mesh and skin of its own
// over one hierarchy, with fewer vertices, joints and shapes than the one before: the lathe's segments
// around and along, the joints its skin holds (the hips, then the chest, then the neck) and the shapes
// it morphs by.
constexpr std::string_view kFigureLevelsPath = "models/characters/figure-levels.glb";

struct FigureLevel
{
	int segmentsAround;
	int segmentsAlong;
	std::size_t joints;
	std::size_t shapes;
};

constexpr std::array<FigureLevel, 3> kFigureLevels{{{64, 96, 3, 2}, {32, 48, 2, 1}, {16, 24, 1, 0}}};

// Where the body's weight passes from the chest to the neck, and how far below and above it.
constexpr float kCollarHeight = 1.5f;

constexpr float kCollarBlend = 0.1f;

// The shapes, in the order a level takes the first of: breathing swells the chest outward, and leaning
// carries the body above the waist forward. Metres.
constexpr std::array<std::string_view, 2> kLevelShapes{"breathe", "lean"};

constexpr float kBreatheDepth = 0.03f;

constexpr float kBreatheCentre = 1.35f;

constexpr float kBreatheReach = 0.25f;

constexpr float kLeanDepth = 0.06f;

// The weights of the shapes at the clip's keys, in the order of kLevelShapes.
constexpr std::array kBreatheWeights{0.0f, 1.0f, 0.0f, 1.0f, 0.0f};

constexpr std::array kLeanWeights{0.0f, 0.5f, 1.0f, 0.5f, 0.0f};

constexpr std::size_t kWordBytes = 4;

// The glTF material: its name, which binds the test content's library material of that name
// (materials/), and its own values, which a reader of the cooked file does not take.
struct Surface
{
	const char *material;
	glm::vec4 colour;
	float metallic;
	float roughness;

	// Its alphaMode, which the cook carries into the library material (BLEND as alphaBlend, MASK as
	// alphaTest at the cutoff), and whether its back faces are drawn (doubleSided).
	fastgltf::AlphaMode alphaMode{fastgltf::AlphaMode::Opaque};
	float alphaCutoff{0.5f};
	bool doubleSided{false};
};

constexpr Surface kRock{"asteroid-rock", {0.42f, 0.38f, 0.34f, 1.0f}, 0.0f, 0.9f};

constexpr Surface kHull{"station-hull", {0.7f, 0.72f, 0.75f, 1.0f}, 0.6f, 0.45f};

constexpr Surface kCloth{"figure-cloth", {0.22f, 0.32f, 0.5f, 1.0f}, 0.0f, 0.7f};

constexpr Surface kSkin{"figure-skin", {0.78f, 0.58f, 0.46f, 1.0f}, 0.0f, 0.6f};

// The face's: the figure's skin with wrinkles (materials/characters/face-skin.material.yaml).
constexpr Surface kFaceSkin{"face-skin", {0.78f, 0.58f, 0.46f, 1.0f}, 0.0f, 0.6f};

constexpr Surface kVisor{"figure-visor", {0.9f, 0.62f, 0.12f, 1.0f}, 0.8f, 0.25f};

// A window (docs/rendering.md, "The material library"), one mesh of two primitives: a frame of four
// bars, bound to an opaque library material, round a pane bound to the clear glass, a transparent one.
// Metres, the window facing +Z about its centre.
constexpr std::string_view kWindowPath = "models/props/window.glb";

constexpr glm::vec2 kWindowSize{1.6f, 1.2f};

constexpr float kWindowBar = 0.1f;

constexpr float kWindowDepth = 0.08f;

constexpr float kPaneThickness = 0.02f;

constexpr Surface kWindowFrame{"window-frame", {0.25f, 0.27f, 0.3f, 1.0f}, 0.8f, 0.4f};

constexpr Surface kWindowPane{"glass", {0.86f, 0.9f, 0.94f, 0.1f}, 0.0f, 0.05f};

// The material balls' sphere (scene/lobes.yaml; docs/rendering.md, "The principled lobes"), in
// metres: its texture coordinates the longitude across and the latitude down, so the cook's tangents
// run round it as a brushed ball's grain should, and its normals written into the file, the sphere's
// own, so its seam, where the longitude's two ends are two vertices each, does not show.
constexpr std::string_view kBallPath = "models/props/material-ball.glb";

constexpr float kBallRadius = 0.5f;

constexpr int kBallSegments = 64;

constexpr int kBallRings = 32;

constexpr Surface kBall{"lobe-plain", {0.6f, 0.1f, 0.08f, 1.0f}, 0.0f, 0.5f};

// The eye (docs/characters.md, "Test content"), built as MetaHuman's is: an eyeball whose cornea bulges
// over its front, its texture coordinates its x and y across the front, so the iris painted about the
// map's centre is under the cornea; an eye occlusion shell over it and a tear line along the lower lid,
// each blended (glTF's BLEND); and lids round it, skin out into a patch of face, through whose opening
// the eye shows. Metres, the eye looking along +Z from its centre.
constexpr std::string_view kEyePath = "models/characters/eye.glb";

constexpr float kEyeRadius = 0.012f;

// How far from the eye's axis the cornea reaches, and how far its bulge stands over the sphere at its
// centre.
constexpr float kCorneaRim = 0.006f;

constexpr float kCorneaBulge = 0.0018f;

// How far the eyeball sits behind the lids' plane: the lids' opening hides its sides at an angle, and
// the cornea's bulge shows near the lid plane, as a real eye sits behind its lids.
constexpr float kEyeSetback = 0.003f;

// The lids' inner wall, from the opening's edge down to the eyeball, ends this far over it.
constexpr float kLidWallClearance = 0.0002f;

constexpr int kEyeRings = 48;

constexpr int kEyeSegments = 64;

// The occlusion shell: the eyeball's front half, this far over it.
constexpr float kOcclusionLift = 0.00005f;

// The lids: a height field over the eye's front, kLidHeight high at the axis falling as a Gaussian of
// kLidSpread, over the eyeball outside the opening, by 0.2 mm at the least; out to a patch of
// kLidPatchRadius. The opening is an almond of two half ellipses, its half-width and its heights above
// and below the axis.
constexpr float kLidHeight = 0.013f;

constexpr float kLidSpread = 0.00965f;

constexpr float kLidPatchRadius = 0.1f;

constexpr float kOpeningHalfWidth = 0.0115f;

constexpr float kOpeningTop = 0.006f;

constexpr float kOpeningBottom = 0.005f;

constexpr int kLidRings = 24;

constexpr int kLidSegments = 96;

// The tear line: a strip along the lower lid's edge, from the top of the lid's wall down it to this
// far in on the eye, lifted this far over what it lies on.
constexpr float kTearInside = 0.0015f;

constexpr float kTearLift = 0.00005f;

constexpr int kTearSegments = 48;

constexpr Surface kEyeball{"eye", {0.9f, 0.88f, 0.86f, 1.0f}, 0.0f, 0.1f};

constexpr Surface kLids{"eye-lid", {0.8f, 0.55f, 0.45f, 1.0f}, 0.0f, 0.5f};

constexpr Surface kEyeOcclusion{
    "eye-occlusion", {0.0f, 0.0f, 0.0f, 1.0f}, 0.0f, 1.0f, fastgltf::AlphaMode::Blend};

constexpr Surface kTearLine{
    "eye-tear-line", {0.9f, 0.82f, 0.78f, 0.6f}, 0.0f, 0.05f, fastgltf::AlphaMode::Blend};

// The blended surfaces' fade (scene/blend.yaml; docs/rendering-effects.md, "Transparency"): a square
// facing +Z, white, its colour set's alpha falling from one at its left edge to none at its right, its
// material glTF's BLEND, so how much of what is behind it shows is the vertices' alpha alone.
constexpr std::string_view kFadePath = "models/props/fade-sheet.glb";

constexpr float kFadeSize = 1.2f;

constexpr Surface kFade{"blend-fade", {1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, 0.5f, fastgltf::AlphaMode::Blend};

// The hair cards (scene/hair-cards.yaml; docs/rendering.md, "Alpha-tested materials"): a tuft of cards
// standing in a star about the vertical, each curving out as it rises, their strands painted in their
// base colour's alpha (scripts/make-sample-textures.py), its material glTF's MASK at the default
// cutoff and double-sided, as a groom's cards are. Metres; the texture's v runs from the root, at the
// top of the image, to the tips.
constexpr std::string_view kHairCardsPath = "models/characters/hair-cards.glb";

constexpr int kHairCards = 6;

constexpr float kHairCardWidth = 0.12f;

constexpr float kHairCardHeight = 0.3f;

// How far a card's tip curves out along its normal, the curve a parabola from the root.
constexpr float kHairCardBend = 0.06f;

constexpr int kHairCardRows = 8;

constexpr Surface kHairCardSurface{
    "hair-cards", {0.42f, 0.27f, 0.15f, 1.0f}, 0.0f, 0.5f, fastgltf::AlphaMode::Mask, 0.5f, true};

struct Mesh
{
	std::vector<glm::vec3> positions;
	std::vector<glm::vec2> texCoords;

	// A second set, TEXCOORD_1, for a mesh that has one.
	std::vector<glm::vec2> trimCoords;
	std::vector<std::uint32_t> indices;
};


// A unit icosphere, its vertices shared, so the cook's normals are smooth across it.
Mesh Icosphere(int subdivisions)
{
	const float t = (1.0f + std::sqrt(5.0f)) / 2.0f;
	Mesh mesh;
	mesh.positions = {{-1, t, 0},  {1, t, 0},  {-1, -t, 0}, {1, -t, 0}, {0, -1, t},  {0, 1, t},
	                  {0, -1, -t}, {0, 1, -t}, {t, 0, -1},  {t, 0, 1},  {-t, 0, -1}, {-t, 0, 1}};
	mesh.indices = {0, 11, 5,  0, 5,  1, 0, 1, 7, 0, 7,  10, 0, 10, 11, 1, 5, 9, 5, 11,
	                4, 11, 10, 2, 10, 7, 6, 7, 1, 8, 3,  9,  4, 3,  4,  2, 3, 2, 6, 3,
	                6, 8,  3,  8, 9,  4, 9, 5, 2, 4, 11, 6,  2, 10, 8,  6, 7, 9, 8, 1};
	for (int subdivision = 0; subdivision < subdivisions; ++subdivision)
	{
		std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> midpoints;
		const auto midpoint = [&](std::uint32_t a, std::uint32_t b)
		{
			const auto [found, inserted] = midpoints.try_emplace(
			    std::minmax(a, b), static_cast<std::uint32_t>(mesh.positions.size()));
			if (inserted)
				mesh.positions.push_back((mesh.positions[a] + mesh.positions[b]) * 0.5f);
			return found->second;
		};
		std::vector<std::uint32_t> finer;
		finer.reserve(mesh.indices.size() * 4);
		for (std::size_t index = 0; index < mesh.indices.size(); index += 3)
		{
			const std::uint32_t a = mesh.indices[index];
			const std::uint32_t b = mesh.indices[index + 1];
			const std::uint32_t c = mesh.indices[index + 2];
			const std::uint32_t ab = midpoint(a, b);
			const std::uint32_t bc = midpoint(b, c);
			const std::uint32_t ca = midpoint(c, a);
			finer.insert(finer.end(), {a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca});
		}
		mesh.indices = std::move(finer);
	}
	for (glm::vec3 &position : mesh.positions)
		position = glm::normalize(position);
	return mesh;
}


// The surface's height at a direction from the centre, as a fraction of the radius: a crater's bowl
// below it and its rim above, falling to nothing at the rim's edge.
float CraterHeight(const glm::vec3 &direction)
{
	float height = 0.0f;
	for (const Crater &crater : kCraters)
	{
		const float angle =
		    std::acos(std::clamp(glm::dot(direction, glm::normalize(crater.direction)), -1.0f, 1.0f));
		const float across = angle / crater.radius;
		if (across < 1.0f)
			height += crater.depth * ((across * across) - 1.0f);
		else if (across < 1.0f + kCraterRimWidth)
			height += crater.depth * kCraterRimHeight * (1.0f - ((across - 1.0f) / kCraterRimWidth));
	}
	return height;
}


Mesh MakeAsteroid(const Asteroid &asteroid)
{
	Mesh mesh = Icosphere(asteroid.subdivisions);
	for (glm::vec3 &position : mesh.positions)
	{
		const glm::vec3 direction = position;
		const glm::vec3 lumps = glm::sin((kLumpFrequency * direction) + asteroid.phase);
		const glm::vec3 relief = glm::sin((kReliefFrequency * direction) + asteroid.phase);
		const float height = 1.0f + (kLumpAmplitude * lumps.x * lumps.y * lumps.z) +
		                     (kReliefAmplitude * relief.x * relief.y * relief.z) +
		                     CraterHeight(direction);
		position = direction * (asteroid.radius * height) * asteroid.stretch;
		mesh.texCoords.emplace_back(
		    0.5f + (std::atan2(direction.z, direction.x) / kTau),
		    std::acos(std::clamp(direction.y, -1.0f, 1.0f)) / kPi);
	}
	return mesh;
}


// A sheet of cells over the unit square, each vertex where place puts it, its texture coordinates
// the square's. Its front faces the side the cross product of place's u and v derivatives points to.
template <typename Place> void AddSheet(Mesh &mesh, int cellsU, int cellsV, const Place &place)
{
	const auto first = static_cast<std::uint32_t>(mesh.positions.size());
	for (int v = 0; v <= cellsV; ++v)
		for (int u = 0; u <= cellsU; ++u)
		{
			const glm::vec2 at{
			    static_cast<float>(u) / static_cast<float>(cellsU),
			    static_cast<float>(v) / static_cast<float>(cellsV)};
			mesh.positions.push_back(place(at));
			mesh.texCoords.push_back(at);
		}
	const auto row = static_cast<std::uint32_t>(cellsU + 1);
	for (int v = 0; v < cellsV; ++v)
		for (int u = 0; u < cellsU; ++u)
		{
			const std::uint32_t a =
			    first + (static_cast<std::uint32_t>(v) * row) + static_cast<std::uint32_t>(u);
			mesh.indices.insert(mesh.indices.end(), {a, a + 1, a + row + 1, a, a + row + 1, a + row});
		}
}


// A corridor along the rotation's Z, centred on the origin: its ribbed hull facing out, its inner
// wall facing in, and the rings that close the wall between them at each end.
void AddCorridor(Mesh &mesh, const glm::mat3 &rotation)
{
	const float inner = kCorridorRadius - kWallThickness;
	const auto ring = [&](float angle, float radius, float along)
	{
		return rotation * glm::vec3{
		                      radius * std::cos(angle), radius * std::sin(angle),
		                      (along - 0.5f) * kCorridorLength};
	};
	AddSheet(
	    mesh, kTubeSegmentsAround, kTubeSegmentsAlong,
	    [&](glm::vec2 at)
	    {
		    const float offset = std::fmod(at.y * kCorridorLength, kRibSpacing);
		    const bool onRib = std::abs(offset - (kRibSpacing / 2.0f)) < kRibWidth / 2.0f;
		    return ring(at.x * kTau, kCorridorRadius + (onRib ? kRibHeight : 0.0f), at.y);
	    });
	AddSheet(
	    mesh, kTubeSegmentsAround, kTubeSegmentsAlong,
	    [&](glm::vec2 at) { return ring((1.0f - at.x) * kTau, inner, at.y); });
	AddSheet(
	    mesh, kTubeSegmentsAround, 1,
	    [&](glm::vec2 at) { return ring(at.x * kTau, inner + (at.y * kWallThickness), 0.0f); });
	AddSheet(
	    mesh, kTubeSegmentsAround, 1, [&](glm::vec2 at)
	    { return ring((1.0f - at.x) * kTau, inner + (at.y * kWallThickness), 1.0f); });
}


Mesh MakeCorridor()
{
	Mesh mesh;
	AddCorridor(mesh, glm::mat3{1.0f});
	return mesh;
}


Mesh MakeJunction()
{
	Mesh mesh;
	AddCorridor(mesh, glm::mat3{1.0f});

	// The second corridor along X: Z turned a quarter about Y.
	const glm::mat3 across{glm::vec3{0, 0, -1}, glm::vec3{0, 1, 0}, glm::vec3{1, 0, 0}};
	AddCorridor(mesh, across);
	return mesh;
}


// A plate in the XZ plane facing up, centred on the origin, its tiles' edges grooved.
Mesh MakePanel()
{
	Mesh mesh;
	const float tile = kPanelSize / static_cast<float>(kPanelTiles);
	AddSheet(
	    mesh, kPanelCells, kPanelCells,
	    [&](glm::vec2 at)
	    {
		    const glm::vec2 offset = glm::mod(at * kPanelSize, tile);
		    const glm::vec2 toEdge = glm::min(offset, tile - offset);
		    const bool inGroove = std::min(toEdge.x, toEdge.y) < kPanelGrooveWidth / 2.0f;
		    return glm::vec3{
		        (at.x - 0.5f) * kPanelSize, inGroove ? -kPanelGrooveDepth : 0.0f,
		        (0.5f - at.y) * kPanelSize};
	    });
	for (const glm::vec2 &at : mesh.texCoords)
		mesh.trimCoords.push_back(at * kPanelTrimRepeats);
	return mesh;
}


template <typename T> void Append(std::vector<std::byte> &bytes, const std::vector<T> &values)
{
	const auto *pBytes = reinterpret_cast<const std::byte *>(values.data());
	bytes.insert(bytes.end(), pBytes, pBytes + (values.size() * sizeof(T)));
}


// The mesh as a GLB of one node and one primitive, named as its file, and its surface's material.
std::vector<std::byte> WriteGlb(const Mesh &mesh, const std::string &name, const Surface &surface)
{
	fastgltf::Asset asset;
	std::vector<std::byte> bytes;
	Append(bytes, mesh.positions);
	Append(bytes, mesh.texCoords);
	Append(bytes, mesh.indices);
	Append(bytes, mesh.trimCoords);
	fastgltf::Buffer buffer{};
	buffer.byteLength = bytes.size();
	buffer.data = fastgltf::sources::Vector{std::move(bytes)};
	asset.buffers.push_back(std::move(buffer));

	const std::size_t positionBytes = mesh.positions.size() * sizeof(glm::vec3);
	const std::size_t texCoordBytes = mesh.texCoords.size() * sizeof(glm::vec2);
	const std::size_t indexBytes = mesh.indices.size() * sizeof(std::uint32_t);
	const std::size_t trimBytes = mesh.trimCoords.size() * sizeof(glm::vec2);
	std::vector<std::pair<std::size_t, std::size_t>> views{
	    {0, positionBytes},
	    {positionBytes, texCoordBytes},
	    {positionBytes + texCoordBytes, indexBytes}};
	if (trimBytes != 0)
		views.emplace_back(positionBytes + texCoordBytes + indexBytes, trimBytes);
	for (const auto [offset, length] : views)
	{
		fastgltf::BufferView view{};
		view.bufferIndex = 0;
		view.byteOffset = offset;
		view.byteLength = length;
		asset.bufferViews.push_back(std::move(view));
	}
	const auto accessor = [&](std::size_t view, std::size_t count, fastgltf::AccessorType type,
	                          fastgltf::ComponentType componentType)
	{
		fastgltf::Accessor made{};
		made.bufferViewIndex = view;
		made.count = count;
		made.type = type;
		made.componentType = componentType;
		asset.accessors.push_back(std::move(made));
	};
	accessor(0, mesh.positions.size(), fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float);
	accessor(1, mesh.texCoords.size(), fastgltf::AccessorType::Vec2, fastgltf::ComponentType::Float);
	accessor(
	    2, mesh.indices.size(), fastgltf::AccessorType::Scalar, fastgltf::ComponentType::UnsignedInt);
	if (!mesh.trimCoords.empty())
		accessor(
		    3, mesh.trimCoords.size(), fastgltf::AccessorType::Vec2, fastgltf::ComponentType::Float);

	// glTF requires a position accessor's bounds.
	glm::vec3 low = mesh.positions.front();
	glm::vec3 high = low;
	for (const glm::vec3 &position : mesh.positions)
	{
		low = glm::min(low, position);
		high = glm::max(high, position);
	}
	auto min = fastgltf::AccessorBoundsArray::ForType<double>(3);
	auto max = fastgltf::AccessorBoundsArray::ForType<double>(3);
	for (int axis = 0; axis < 3; ++axis)
	{
		min.data<double>()[axis] = double{low[axis]};
		max.data<double>()[axis] = double{high[axis]};
	}
	asset.accessors[0].min = std::move(min);
	asset.accessors[0].max = std::move(max);

	fastgltf::Material material{};
	material.name = surface.material;
	material.pbrData.baseColorFactor = {
	    surface.colour.r, surface.colour.g, surface.colour.b, surface.colour.a};
	material.pbrData.metallicFactor = surface.metallic;
	material.pbrData.roughnessFactor = surface.roughness;
	asset.materials.push_back(std::move(material));

	fastgltf::Primitive primitive{};
	primitive.attributes = {{"POSITION", 0}, {"TEXCOORD_0", 1}};
	if (!mesh.trimCoords.empty())
		primitive.attributes.push_back({"TEXCOORD_1", 3});
	primitive.indicesAccessor = 2;
	primitive.materialIndex = 0;
	fastgltf::Mesh gltfMesh{};
	gltfMesh.name = name;
	gltfMesh.primitives.push_back(std::move(primitive));
	asset.meshes.push_back(std::move(gltfMesh));
	fastgltf::Node node{};
	node.name = name;
	node.meshIndex = 0;
	asset.nodes.push_back(std::move(node));
	asset.scenes.push_back({{0}, name});
	asset.defaultScene = 0;

	fastgltf::Exporter exporter;
	auto written = exporter.writeGltfBinary(asset);
	if (written.error() != fastgltf::Error::None)
		throw std::runtime_error(
		    std::format("{} does not export: {}", name, fastgltf::getErrorMessage(written.error())));
	return std::move(written.get().output);
}


void Write(
    const std::filesystem::path &root, std::string_view path, const Mesh &mesh, const Surface &surface)
{
	const std::filesystem::path file = root / path;
	Core::WriteFileDurably(file, WriteGlb(mesh, file.stem().string(), surface));
	Core::Log(
	    Core::Severity::Info, kMeshes, "{}: {} triangles", file.string(), mesh.indices.size() / 3);
}


// A skinned mesh of the figure: its vertices' joints, by their place in its skin, and weights.
struct SkinnedMesh
{
	Mesh mesh;
	std::vector<glm::u16vec4> joints;
	std::vector<glm::vec4> weights;
};


// A surface of revolution about Y, closed at its foot and its top by a vertex each, its vertices
// shared round the seam so the cook's normals are smooth across it. profile gives the radius (x) and
// height (y) from t = 0 at the foot to 1 at the top.
template <typename Profile> Mesh Lathe(int around, int along, const Profile &profile)
{
	Mesh mesh;
	mesh.positions.emplace_back(0.0f, profile(0.0f).y, 0.0f);
	for (int ring = 1; ring < along; ++ring)
	{
		const glm::vec2 at = profile(static_cast<float>(ring) / static_cast<float>(along));
		for (int segment = 0; segment < around; ++segment)
		{
			const float angle = kTau * static_cast<float>(segment) / static_cast<float>(around);
			mesh.positions.emplace_back(at.x * std::cos(angle), at.y, at.x * std::sin(angle));
		}
	}
	mesh.positions.emplace_back(0.0f, profile(1.0f).y, 0.0f);

	// Each ring's vertex at a segment, and the poles.
	const auto rings = static_cast<std::uint32_t>(along - 1);
	const auto segments = static_cast<std::uint32_t>(around);
	const auto vertex = [&](std::uint32_t ring, std::uint32_t segment)
	{ return 1 + (ring * segments) + (segment % segments); };
	const auto top = static_cast<std::uint32_t>(mesh.positions.size() - 1);
	for (std::uint32_t segment = 0; segment < segments; ++segment)
	{
		mesh.indices.insert(mesh.indices.end(), {0, vertex(0, segment), vertex(0, segment + 1)});
		for (std::uint32_t ring = 0; ring + 1 < rings; ++ring)
		{
			const std::uint32_t a = vertex(ring, segment);
			const std::uint32_t b = vertex(ring, segment + 1);
			const std::uint32_t c = vertex(ring + 1, segment + 1);
			const std::uint32_t d = vertex(ring + 1, segment);
			mesh.indices.insert(mesh.indices.end(), {a, d, b, b, d, c});
		}
		mesh.indices.insert(
		    mesh.indices.end(), {top, vertex(rings - 1, segment + 1), vertex(rings - 1, segment)});
	}
	return mesh;
}


// The body's surface: round at both ends, and narrower at the waist.
Mesh BodySurface(int around, int along)
{
	return Lathe(
	    around, along,
	    [](float t)
	    {
		    const float height = kBodyBottom + (t * (kBodyTop - kBodyBottom));
		    const float nearWaist =
		        std::max(0.0f, 1.0f - (std::abs(height - kWaistHeight) / (2.0f * kWaistBlend)));
		    return glm::vec2{
		        kBodyRadius * std::sqrt(std::sin(kPi * t)) * (1.0f - (kWaistNarrowing * nearWaist)),
		        height};
	    });
}


// The body, its weight passing from the hips (joint 0) to the chest (joint 1) across the waist.
SkinnedMesh MakeBody()
{
	SkinnedMesh body;
	body.mesh = BodySurface(kBodySegmentsAround, kBodySegmentsAlong);
	for (const glm::vec3 &position : body.mesh.positions)
	{
		const float chest =
		    std::clamp((position.y - (kWaistHeight - kWaistBlend)) / (2.0f * kWaistBlend), 0.0f, 1.0f);
		body.joints.emplace_back(0, 1, 0, 0);
		body.weights.emplace_back(1.0f - chest, chest, 0.0f, 0.0f);
	}
	return body;
}


// The head, wholly its skin's one joint, the neck.
SkinnedMesh MakeHead()
{
	SkinnedMesh head;
	head.mesh = Icosphere(kHeadSubdivisions);
	const glm::vec3 centre{0.0f, kHipsHeight + kChestRise + kNeckRise + kHeadRise, 0.0f};
	for (glm::vec3 &position : head.mesh.positions)
	{
		position = centre + (position * kHeadRadius);
		head.joints.emplace_back(0, 0, 0, 0);
		head.weights.emplace_back(1.0f, 0.0f, 0.0f, 0.0f);
	}
	return head;
}


// A box of the size about a centre, added to the mesh, a face of four vertices each, so the cook's
// normals are flat.
void AddBox(Mesh &mesh, const glm::vec3 &size, const glm::vec3 &centre)
{
	const glm::vec3 half = size * 0.5f;

	// Each face's normal and the two axes across it, whose cross product is the normal, so the corners
	// in order run anticlockwise seen from outside.
	constexpr std::array<std::array<glm::vec3, 3>, 6> kFaces{{
	    {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}},
	    {{{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}}},
	    {{{0, 1, 0}, {0, 0, 1}, {1, 0, 0}}},
	    {{{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}},
	    {{{0, 0, 1}, {1, 0, 0}, {0, 1, 0}}},
	    {{{0, 0, -1}, {0, 1, 0}, {1, 0, 0}}},
	}};
	for (const auto &[normal, across, up] : kFaces)
	{
		const auto first = static_cast<std::uint32_t>(mesh.positions.size());
		for (const glm::vec2 corner :
		     {glm::vec2{-1, -1}, glm::vec2{1, -1}, glm::vec2{1, 1}, glm::vec2{-1, 1}})
			mesh.positions.push_back(
			    centre + ((normal + (across * corner.x) + (up * corner.y)) * half));
		mesh.indices.insert(
		    mesh.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
	}
}


// A number in [0, 1) from an index and a salt, the same every run: an integer hash's top 24 bits.
float Hash(std::uint32_t index, std::uint32_t salt)
{
	std::uint32_t value = (index * 0x9e37'79b1u) ^ (salt * 0x85eb'ca77u);
	value ^= value >> 15;
	value *= 0x2c1b'3c6du;
	value ^= value >> 12;
	value *= 0x297a'2d39u;
	value ^= value >> 15;
	return static_cast<float>(value >> 8) / static_cast<float>(1u << 24);
}


// A box of the size about the transform's origin, along its axes, its texture coordinates the
// origin's.
void AddPlacedBox(Mesh &mesh, const glm::vec3 &size, const glm::mat4 &transform)
{
	const std::size_t first = mesh.positions.size();
	AddBox(mesh, size, glm::vec3{0.0f});
	for (std::size_t index = first; index < mesh.positions.size(); ++index)
		mesh.positions[index] = glm::vec3{transform * glm::vec4{mesh.positions[index], 1.0f}};
	mesh.texCoords.resize(mesh.positions.size(), glm::vec2{0.0f});
}


// A tube of the radius from one point to another, facing out, open at its ends.
void AddTube(Mesh &mesh, const glm::vec3 &from, const glm::vec3 &to, float radius, int sides, int rings)
{
	const glm::vec3 axis = glm::normalize(to - from);
	const glm::vec3 helper = std::abs(axis.y) < 0.9f ? glm::vec3{0, 1, 0} : glm::vec3{1, 0, 0};

	// across and up make a right-handed frame with the axis, so the sheet's front is outward.
	const glm::vec3 across = glm::normalize(glm::cross(axis, helper));
	const glm::vec3 up = glm::cross(axis, across);
	AddSheet(
	    mesh, sides, rings,
	    [&](glm::vec2 at)
	    {
		    const float angle = at.x * kTau;
		    return from + ((to - from) * at.y) +
		           (radius * ((std::cos(angle) * across) + (std::sin(angle) * up)));
	    });
}


// The hab's profile, a radius and a height for each point from its foot's pole to its top's: the
// port, its flange, the dome, then the same mirrored.
std::vector<glm::vec2> HabProfile()
{
	const float domeStart = std::acos(kPortRadius / kHabRadius);
	const float domeFoot = -(kHabHalfLength + (kHabDomeHeight * std::sin(domeStart)));
	const float portFoot = domeFoot - kPortLength;
	std::vector<glm::vec2> points{
	    {0.0f, portFoot},
	    {kPortRadius, portFoot},
	    {kPortRadius, domeFoot - kPortFlangeWidth},
	    {kPortRadius + kPortFlange, domeFoot - kPortFlangeWidth},
	    {kPortRadius + kPortFlange, domeFoot},
	    {kPortRadius, domeFoot}};
	for (int step = 1; step <= kHabDomeSteps; ++step)
	{
		const float angle =
		    domeStart * (1.0f - (static_cast<float>(step) / static_cast<float>(kHabDomeSteps)));
		points.emplace_back(
		    kHabRadius * std::cos(angle), -(kHabHalfLength + (kHabDomeHeight * std::sin(angle))));
	}
	for (std::size_t index = points.size(); index-- > 0;)
		points.emplace_back(points[index].x, -points[index].y);
	return points;
}


// The hull's relief at a point of the cylinder: a seam's groove, a hoop's band or a plate's bulge,
// out from the radius.
float HabRelief(float angle, float height)
{
	const float plateAround = std::fmod(angle / kTau * kHabPlatesAround + kHabPlatesAround, 1.0f);
	const float plateAlong = std::fmod(height + kHabHalfLength, kHabPlateLength) / kHabPlateLength;
	const float plateArc = kTau * kHabRadius / kHabPlatesAround;
	const float toSeam = std::min(
	    std::min(plateAround, 1.0f - plateAround) * plateArc,
	    std::min(plateAlong, 1.0f - plateAlong) * kHabPlateLength);
	const float hoop = std::fmod(height + kHabHalfLength, kHabHoopSpacing);
	if (std::min(hoop, kHabHoopSpacing - hoop) < kHabHoopWidth / 2.0f)
		return kHabHoopHeight;
	if (toSeam < kHabSeamWidth / 2.0f)
		return -kHabSeamDepth;
	return kHabPlateBulge * std::sin(kPi * plateAround) * std::sin(kPi * plateAlong);
}


// The angle of a pipe round the hab: between two plates' seams.
float HabPipeAngle(int pipe)
{
	return kTau * ((static_cast<float>(pipe) + 0.5f) / static_cast<float>(kHabPipes) +
	               (0.5f / static_cast<float>(kHabPlatesAround)));
}


Mesh MakeHab()
{
	// The profile's points, each at its distance along it, sampled evenly by that distance.
	const std::vector<glm::vec2> points = HabProfile();
	std::vector<float> lengths{0.0f};
	for (std::size_t index = 1; index < points.size(); ++index)
		lengths.push_back(lengths.back() + glm::distance(points[index - 1], points[index]));
	const auto profile = [&](float t)
	{
		const float distance = t * lengths.back();
		const auto after = std::ranges::upper_bound(lengths, distance);
		if (after == lengths.end())
			return points.back();
		const auto index = static_cast<std::size_t>(std::distance(lengths.begin(), after));
		const float along = (distance - lengths[index - 1]) / (lengths[index] - lengths[index - 1]);
		return glm::mix(points[index - 1], points[index], along);
	};
	Mesh mesh = Lathe(kHabSegmentsAround, kHabRings, profile);
	const float foot = points.front().y;
	for (glm::vec3 &position : mesh.positions)
	{
		const float radius = glm::length(glm::vec2{position.x, position.z});
		const float angle = std::atan2(position.z, position.x);
		mesh.texCoords.emplace_back(0.5f + (angle / kTau), (position.y - foot) / (-2.0f * foot));
		if (radius <= 0.0f || std::abs(position.y) > kHabHalfLength)
			continue;
		const float scale = (radius + HabRelief(angle, position.y)) / radius;
		position.x *= scale;
		position.z *= scale;
	}

	// The pipes, a bracket under each every so often, and a cap over each end.
	const glm::vec3 alongY{0.0f, 1.0f, 0.0f};
	const auto frame = [&](float angle, float out, float height)
	{
		const glm::vec3 outward{std::cos(angle), 0.0f, std::sin(angle)};
		const glm::vec3 tangent{-std::sin(angle), 0.0f, std::cos(angle)};
		return glm::mat4{
		    glm::vec4{tangent, 0.0f}, glm::vec4{outward, 0.0f}, glm::vec4{alongY, 0.0f},
		    glm::vec4{(outward * out) + (alongY * height), 1.0f}};
	};
	const float pipeOut = kHabRadius + kHabPipeStandoff;
	for (int pipe = 0; pipe < kHabPipes; ++pipe)
	{
		const float angle = HabPipeAngle(pipe);
		const glm::vec3 outward{std::cos(angle), 0.0f, std::sin(angle)};
		AddTube(
		    mesh, (outward * pipeOut) - (alongY * kHabHalfLength),
		    (outward * pipeOut) + (alongY * kHabHalfLength), kHabPipeRadius, kPipeSides, kPipeRings);
		for (float height = -kHabHalfLength; height <= kHabHalfLength; height += kHabBracketSpacing)
			AddPlacedBox(
			    mesh, kHabBracketSize, frame(angle, kHabRadius + (kHabBracketSize.y / 2.0f), height));
		for (const float end : {-kHabHalfLength, kHabHalfLength})
			AddPlacedBox(mesh, glm::vec3{3.0f * kHabPipeRadius}, frame(angle, pipeOut, end));
	}

	// The equipment, spread over the cylinder clear of the hoops' ends and the pipes.
	for (int box = 0; box < kHabBoxes; ++box)
	{
		const auto index = static_cast<std::uint32_t>(box);
		const float angle = kTau * std::fmod(static_cast<float>(box) * kGoldenFraction, 1.0f);
		const float nearestPipe =
		    std::abs(std::remainder(angle - HabPipeAngle(0), kTau / static_cast<float>(kHabPipes)));
		if (nearestPipe < kHabBoxPipeClearance * kTau)
			continue;
		const glm::vec3 size = glm::mix(
		    kHabBoxSmallest, kHabBoxLargest, glm::vec3{Hash(index, 1), Hash(index, 2), Hash(index, 3)});
		const float height = (kHabHalfLength - size.z) * ((2.0f * Hash(index, 4)) - 1.0f);
		AddPlacedBox(mesh, size, frame(angle, kHabRadius + (size.y / 2.0f), height));
	}
	return mesh;
}


Mesh MakeTruss()
{
	Mesh mesh;
	const float half = kTrussWidth / 2.0f;
	const float bay = kTrussLength / static_cast<float>(kTrussBays);
	const std::array<glm::vec2, 4> corners{
	    glm::vec2{-half, -half}, glm::vec2{half, -half}, glm::vec2{half, half}, glm::vec2{-half, half}};
	const auto at = [&](std::size_t corner, int level)
	{
		const glm::vec2 &place = corners[corner % corners.size()];
		return glm::vec3{place.x, bay * static_cast<float>(level), place.y};
	};
	for (std::size_t corner = 0; corner < corners.size(); ++corner)
		AddTube(
		    mesh, at(corner, 0), at(corner, kTrussBays), kLongeronRadius, kLongeronSides,
		    kLongeronRings);
	for (int level = 0; level <= kTrussBays; ++level)
		for (std::size_t corner = 0; corner < corners.size(); ++corner)
		{
			AddPlacedBox(
			    mesh, glm::vec3{kTrussNode}, glm::translate(glm::mat4{1.0f}, at(corner, level)));
			AddTube(
			    mesh, at(corner, level), at(corner + 1, level), kStrutRadius, kStrutSides, kStrutRings);

			// Each face's diagonal leans one way in a bay and the other in the next.
			if (level < kTrussBays)
			{
				const bool forward = level % 2 == 0;
				AddTube(
				    mesh, at(forward ? corner : corner + 1, level),
				    at(forward ? corner + 1 : corner, level + 1), kStrutRadius, kStrutSides,
				    kStrutRings);
			}
		}
	return mesh;
}


// A box about its node's origin.
Mesh MakeVisor()
{
	Mesh mesh;
	AddBox(mesh, kVisorSize, glm::vec3{0.0f});
	return mesh;
}


// The material ball: rings of latitude from its top, each a vertex past the last segment so the seam's
// texture coordinates run to one; the poles' vertices take their segment's middle, so no triangle at a
// pole is degenerate in the texture's plane. The triangles at a pole that would be a point are left
// out.
Mesh MakeBall()
{
	Mesh mesh;
	for (int ring = 0; ring <= kBallRings; ++ring)
	{
		const float latitude = static_cast<float>(ring) / static_cast<float>(kBallRings);
		const bool pole = ring == 0 || ring == kBallRings;
		const float polar = kPi * latitude;
		for (int segment = 0; segment <= kBallSegments; ++segment)
		{
			const float longitude = (static_cast<float>(segment) + (pole ? 0.5f : 0.0f)) /
			                        static_cast<float>(kBallSegments);
			const float azimuth = kTau * longitude;
			mesh.positions.emplace_back(
			    kBallRadius * std::sin(polar) * std::cos(azimuth), kBallRadius * std::cos(polar),
			    -kBallRadius * std::sin(polar) * std::sin(azimuth));
			mesh.texCoords.emplace_back(longitude, latitude);
		}
	}
	const auto vertex = [](int ring, int segment)
	{ return static_cast<std::uint32_t>((ring * (kBallSegments + 1)) + segment); };
	for (int ring = 0; ring < kBallRings; ++ring)
		for (int segment = 0; segment < kBallSegments; ++segment)
		{
			const std::uint32_t a = vertex(ring, segment);
			const std::uint32_t b = vertex(ring, segment + 1);
			const std::uint32_t c = vertex(ring + 1, segment);
			const std::uint32_t d = vertex(ring + 1, segment + 1);
			if (ring != 0)
				mesh.indices.insert(mesh.indices.end(), {a, c, b});
			if (ring + 1 != kBallRings)
				mesh.indices.insert(mesh.indices.end(), {b, c, d});
		}
	return mesh;
}


// The window's frame: a bar across its top and its foot, and one up each side between them.
Mesh MakeWindowFrame()
{
	Mesh mesh;
	const glm::vec2 half = kWindowSize * 0.5f;
	const float across = (half.y - (kWindowBar * 0.5f));
	const float up = (half.x - (kWindowBar * 0.5f));
	for (const float side : {-1.0f, 1.0f})
	{
		AddBox(mesh, {kWindowSize.x, kWindowBar, kWindowDepth}, {0.0f, side * across, 0.0f});
		AddBox(
		    mesh, {kWindowBar, kWindowSize.y - (2.0f * kWindowBar), kWindowDepth},
		    {side * up, 0.0f, 0.0f});
	}
	return mesh;
}


// The window's pane, filling the frame's opening.
Mesh MakeWindowPane()
{
	Mesh mesh;
	AddBox(
	    mesh,
	    {kWindowSize.x - (2.0f * kWindowBar), kWindowSize.y - (2.0f * kWindowBar), kPaneThickness},
	    glm::vec3{0.0f});
	return mesh;
}


// A GLB under construction: one buffer, and a view and an accessor for each array added to it.
struct GlbBuilder
{
	fastgltf::Asset asset;
	std::vector<std::byte> bytes;

	// Every mesh's extras, as JSON, or none for empty, and the extras of a mesh by its index that stand
	// in place of them.
	std::string meshExtras;
	std::map<std::size_t, std::string> extrasOfMesh;


	// A view of the values, with no accessor: a sparse accessor's indices or values.
	template <typename T> std::size_t AddView(const std::vector<T> &values)
	{
		// Every view starts on a word, the alignment of every component type used here.
		bytes.resize(Math::AlignUp(bytes.size(), kWordBytes));
		fastgltf::BufferView view{};
		view.bufferIndex = 0;
		view.byteOffset = bytes.size();
		view.byteLength = values.size() * sizeof(T);
		Append(bytes, values);
		asset.bufferViews.push_back(std::move(view));
		return asset.bufferViews.size() - 1;
	}


	template <typename T>
	std::size_t Add(
	    const std::vector<T> &values, fastgltf::AccessorType type,
	    fastgltf::ComponentType componentType)
	{
		fastgltf::Accessor accessor{};
		accessor.bufferViewIndex = AddView(values);
		accessor.count = values.size();
		accessor.type = type;
		accessor.componentType = componentType;
		asset.accessors.push_back(std::move(accessor));
		return asset.accessors.size() - 1;
	}


	// The accessor's bounds, which glTF requires of a position and of a clip's times.
	void Bound(std::size_t accessor, std::span<const float> low, std::span<const float> high)
	{
		auto min = fastgltf::AccessorBoundsArray::ForType<double>(low.size());
		auto max = fastgltf::AccessorBoundsArray::ForType<double>(high.size());
		for (std::size_t component = 0; component < low.size(); ++component)
		{
			min.data<double>()[component] = double{low[component]};
			max.data<double>()[component] = double{high[component]};
		}
		asset.accessors[accessor].min = std::move(min);
		asset.accessors[accessor].max = std::move(max);
	}


	// The mesh's positions with their bounds and its indices, as a primitive with a material of its
	// own, which the caller places in a mesh.
	fastgltf::Primitive AddPrimitive(const Mesh &mesh, const Surface &surface)
	{
		const std::size_t positions =
		    Add(mesh.positions, fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float);
		glm::vec3 low = mesh.positions.front();
		glm::vec3 high = low;
		for (const glm::vec3 &position : mesh.positions)
		{
			low = glm::min(low, position);
			high = glm::max(high, position);
		}
		Bound(positions, {&low.x, 3}, {&high.x, 3});
		const std::size_t indices =
		    Add(mesh.indices, fastgltf::AccessorType::Scalar, fastgltf::ComponentType::UnsignedInt);

		fastgltf::Material material{};
		material.name = surface.material;
		material.pbrData.baseColorFactor = {
		    surface.colour.r, surface.colour.g, surface.colour.b, surface.colour.a};
		material.pbrData.metallicFactor = surface.metallic;
		material.pbrData.roughnessFactor = surface.roughness;
		material.alphaMode = surface.alphaMode;
		material.alphaCutoff = surface.alphaCutoff;
		material.doubleSided = surface.doubleSided;
		asset.materials.push_back(std::move(material));

		fastgltf::Primitive primitive{};
		primitive.attributes = {{"POSITION", positions}};
		primitive.indicesAccessor = indices;
		primitive.materialIndex = asset.materials.size() - 1;
		return primitive;
	}


	// The mesh as the one primitive of a mesh of its own.
	fastgltf::Primitive &AddMesh(const Mesh &mesh, const std::string &name, const Surface &surface)
	{
		fastgltf::Mesh gltfMesh{};
		gltfMesh.name = name;
		gltfMesh.primitives.push_back(AddPrimitive(mesh, surface));
		asset.meshes.push_back(std::move(gltfMesh));
		return asset.meshes.back().primitives.back();
	}


	void AddSkinned(const SkinnedMesh &skinned, const std::string &name, const Surface &surface)
	{
		const std::size_t joints =
		    Add(skinned.joints, fastgltf::AccessorType::Vec4, fastgltf::ComponentType::UnsignedShort);
		const std::size_t weights =
		    Add(skinned.weights, fastgltf::AccessorType::Vec4, fastgltf::ComponentType::Float);
		fastgltf::Primitive &primitive = AddMesh(skinned.mesh, name, surface);
		primitive.attributes.push_back({"JOINTS_0", joints});
		primitive.attributes.push_back({"WEIGHTS_0", weights});
	}


	// A skin of the joints, each bound where the node stands at rest, which is a move up Y alone.
	std::size_t AddSkin(std::vector<std::size_t> joints, const std::vector<float> &heights)
	{
		std::vector<glm::mat4> inverseBinds;
		inverseBinds.reserve(heights.size());
		for (const float height : heights)
			inverseBinds.push_back(glm::translate(glm::mat4{1.0f}, {0.0f, -height, 0.0f}));
		fastgltf::Skin skin{};
		skin.joints = std::move(joints);
		skin.inverseBindMatrices =
		    Add(inverseBinds, fastgltf::AccessorType::Mat4, fastgltf::ComponentType::Float);
		asset.skins.push_back(std::move(skin));
		return asset.skins.size() - 1;
	}


	std::size_t AddNode(
	    const std::string &name, const glm::vec3 &translation, std::vector<std::size_t> children)
	{
		fastgltf::Node node{};
		node.name = name;
		node.transform = fastgltf::TRS{{translation.x, translation.y, translation.z}};
		node.children = std::move(children);
		asset.nodes.push_back(std::move(node));
		return asset.nodes.size() - 1;
	}


	// The GLB, its buffer the arrays added and its one scene the root node's, named.
	std::vector<std::byte> Export(std::size_t root, const std::string &name)
	{
		fastgltf::Buffer buffer{};
		buffer.byteLength = bytes.size();
		buffer.data = fastgltf::sources::Vector{std::move(bytes)};
		asset.buffers.push_back(std::move(buffer));
		asset.scenes.push_back({{root}, name});
		asset.defaultScene = 0;

		fastgltf::Exporter exporter;
		if (!meshExtras.empty() || !extrasOfMesh.empty())
		{
			exporter.setUserPointer(this);
			exporter.setExtrasWriteCallback(
			    [](std::size_t index, fastgltf::Category category,
			       void *pUser) -> std::optional<std::string>
			    {
				    const auto &glb = *static_cast<const GlbBuilder *>(pUser);
				    if (category != fastgltf::Category::Meshes)
					    return std::nullopt;
				    if (const auto own = glb.extrasOfMesh.find(index); own != glb.extrasOfMesh.end())
					    return own->second;
				    if (glb.meshExtras.empty())
					    return std::nullopt;
				    return glb.meshExtras;
			    });
		}
		auto written = exporter.writeGltfBinary(asset);
		if (written.error() != fastgltf::Error::None)
			throw std::runtime_error(
			    std::format(
			        "the {} does not export: {}", name, fastgltf::getErrorMessage(written.error())));
		return std::move(written.get().output);
	}
};


// A track's turns about an axis, as glTF's quaternions, x, y, z, w.
std::vector<glm::vec4> Turns(const glm::vec3 &axis, std::span<const float> angles)
{
	std::vector<glm::vec4> turns;
	for (const float angle : angles)
		turns.emplace_back(axis * std::sin(angle / 2.0f), std::cos(angle / 2.0f));
	return turns;
}


std::vector<std::byte> WriteFigure()
{
	GlbBuilder glb;
	glb.AddSkinned(MakeBody(), "body", kCloth);
	glb.AddSkinned(MakeHead(), "head", kSkin);
	glb.AddMesh(MakeVisor(), "visor", kVisor);

	// The nodes, parents after their children: the visor on the neck, on the chest, on the hips, and
	// the root holding the hips and the two skinned meshes' nodes.
	const std::size_t visor = glb.AddNode("visor", kVisorPlace, {});
	glb.asset.nodes[visor].meshIndex = 2;
	const std::size_t neck = glb.AddNode("neck", {0.0f, kNeckRise, 0.0f}, {visor});
	const std::size_t chest = glb.AddNode("chest", {0.0f, kChestRise, 0.0f}, {neck});
	const std::size_t hips = glb.AddNode("hips", {0.0f, kHipsHeight, 0.0f}, {chest});
	const std::size_t body = glb.AddNode("body", glm::vec3{0.0f}, {});
	glb.asset.nodes[body].meshIndex = 0;
	glb.asset.nodes[body].skinIndex =
	    glb.AddSkin({hips, chest}, {kHipsHeight, kHipsHeight + kChestRise});
	const std::size_t head = glb.AddNode("head", glm::vec3{0.0f}, {});
	glb.asset.nodes[head].meshIndex = 1;
	glb.asset.nodes[head].skinIndex = glb.AddSkin({neck}, {kHipsHeight + kChestRise + kNeckRise});
	const std::size_t root = glb.AddNode("figure", glm::vec3{0.0f}, {hips, body, head});

	const std::vector<float> times{kSwayTimes.begin(), kSwayTimes.end()};
	const std::size_t input =
	    glb.Add(times, fastgltf::AccessorType::Scalar, fastgltf::ComponentType::Float);
	glb.Bound(input, {&times.front(), 1}, {&times.back(), 1});
	fastgltf::Animation sway{};
	sway.name = kFigureClip;
	for (const auto &[node, axis, angles] :
	     {std::tuple{chest, glm::vec3{0, 0, 1}, std::span<const float>{kChestLean}},
	      std::tuple{neck, glm::vec3{1, 0, 0}, std::span<const float>{kNeckNod}}})
	{
		const std::size_t output =
		    glb.Add(Turns(axis, angles), fastgltf::AccessorType::Vec4, fastgltf::ComponentType::Float);
		sway.samplers.push_back({input, output, fastgltf::AnimationInterpolation::Linear});
		sway.channels.push_back({sway.samplers.size() - 1, node, fastgltf::AnimationPath::Rotation});
	}
	glb.asset.animations.push_back(std::move(sway));
	return glb.Export(root, "figure");
}


// A level of the leveled figure's body: as many joints as the level holds, the weight passing from the
// hips to the chest across the waist, and from the chest to the neck across the collar, where it has
// them.
SkinnedMesh MakeLevelBody(const FigureLevel &level)
{
	SkinnedMesh body;
	body.mesh = BodySurface(level.segmentsAround, level.segmentsAlong);
	for (const glm::vec3 &position : body.mesh.positions)
	{
		const float chest =
		    level.joints < 2
		        ? 0.0f
		        : std::clamp(
		              (position.y - (kWaistHeight - kWaistBlend)) / (2.0f * kWaistBlend), 0.0f, 1.0f);
		const float neck =
		    level.joints < 3
		        ? 0.0f
		        : std::clamp(
		              (position.y - (kCollarHeight - kCollarBlend)) / (2.0f * kCollarBlend), 0.0f,
		              1.0f);
		body.joints.emplace_back(0, 1, 2, 0);
		body.weights.emplace_back(1.0f - chest, chest * (1.0f - neck), neck, 0.0f);
	}
	return body;
}


// What a shape moves a body's vertex by.
glm::vec3 ShapeDelta(std::size_t shape, const glm::vec3 &position)
{
	if (shape == 0)
	{
		const float reach =
		    std::max(0.0f, 1.0f - (std::abs(position.y - kBreatheCentre) / kBreatheReach));
		const glm::vec3 outward{position.x, 0.0f, position.z};
		return glm::length(outward) > 0.0f ? glm::normalize(outward) * (kBreatheDepth * reach)
		                                   : glm::vec3{0.0f};
	}
	const float above = std::clamp((position.y - kWaistHeight) / (kBodyTop - kWaistHeight), 0.0f, 1.0f);
	return {0.0f, 0.0f, kLeanDepth * above};
}


std::vector<std::byte> WriteFigureLevels()
{
	GlbBuilder glb;
	const std::array<float, 3> heights{
	    kHipsHeight, kHipsHeight + kChestRise, kHipsHeight + kChestRise + kNeckRise};
	for (std::size_t level = 0; level < kFigureLevels.size(); ++level)
	{
		const FigureLevel &shape = kFigureLevels[level];
		const SkinnedMesh body = MakeLevelBody(shape);
		glb.AddSkinned(body, std::format("body_lod{}", level), kCloth);
		fastgltf::Mesh &mesh = glb.asset.meshes.back();
		std::string names;
		for (std::size_t index = 0; index < shape.shapes; ++index)
		{
			std::vector<glm::vec3> deltas;
			deltas.reserve(body.mesh.positions.size());
			for (const glm::vec3 &position : body.mesh.positions)
				deltas.push_back(ShapeDelta(index, position));
			glm::vec3 low{0.0f};
			glm::vec3 high{0.0f};
			for (const glm::vec3 &delta : deltas)
			{
				low = glm::min(low, delta);
				high = glm::max(high, delta);
			}
			const std::size_t accessor =
			    glb.Add(deltas, fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float);
			glb.Bound(accessor, {&low.x, 3}, {&high.x, 3});
			mesh.primitives.front().targets.push_back({{"POSITION", accessor}});
			names += std::format("{}\"{}\"", index == 0 ? "" : ",", kLevelShapes[index]);
		}
		mesh.weights.assign(shape.shapes, 0.0f);
		if (shape.shapes != 0)
			glb.extrasOfMesh[level] = std::format("{{\"targetNames\":[{}]}}", names);
	}

	// The joints, the hips holding the chest and the chest the neck, and each level's node and skin:
	// the hips alone, the hips and chest, and all three.
	const std::size_t neck = glb.AddNode("neck", {0.0f, kNeckRise, 0.0f}, {});
	const std::size_t chest = glb.AddNode("chest", {0.0f, kChestRise, 0.0f}, {neck});
	const std::size_t hips = glb.AddNode("hips", {0.0f, kHipsHeight, 0.0f}, {chest});
	const std::array<std::size_t, 3> joints{hips, chest, neck};
	std::vector<std::size_t> children{hips};
	std::vector<std::size_t> levelNodes;
	for (std::size_t level = 0; level < kFigureLevels.size(); ++level)
	{
		const std::size_t count = kFigureLevels[level].joints;
		const std::size_t node = glb.AddNode(std::format("body_lod{}", level), glm::vec3{0.0f}, {});
		glb.asset.nodes[node].meshIndex = level;
		glb.asset.nodes[node].skinIndex = glb.AddSkin(
		    {joints.begin(), joints.begin() + static_cast<std::ptrdiff_t>(count)},
		    {heights.begin(), heights.begin() + static_cast<std::ptrdiff_t>(count)});
		levelNodes.push_back(node);
		children.push_back(node);
	}
	const std::size_t root = glb.AddNode("figure-levels", glm::vec3{0.0f}, std::move(children));

	// The clip: the chest and neck turned as the figure's are, and each level's shapes weighed.
	const std::vector<float> times{kSwayTimes.begin(), kSwayTimes.end()};
	const std::size_t input =
	    glb.Add(times, fastgltf::AccessorType::Scalar, fastgltf::ComponentType::Float);
	glb.Bound(input, {&times.front(), 1}, {&times.back(), 1});
	fastgltf::Animation sway{};
	sway.name = kFigureClip;
	for (const auto &[node, axis, angles] :
	     {std::tuple{chest, glm::vec3{0, 0, 1}, std::span<const float>{kChestLean}},
	      std::tuple{neck, glm::vec3{1, 0, 0}, std::span<const float>{kNeckNod}}})
	{
		const std::size_t output =
		    glb.Add(Turns(axis, angles), fastgltf::AccessorType::Vec4, fastgltf::ComponentType::Float);
		sway.samplers.push_back({input, output, fastgltf::AnimationInterpolation::Linear});
		sway.channels.push_back({sway.samplers.size() - 1, node, fastgltf::AnimationPath::Rotation});
	}
	for (std::size_t level = 0; level < kFigureLevels.size(); ++level)
	{
		const std::size_t shapes = kFigureLevels[level].shapes;
		if (shapes == 0)
			continue;
		std::vector<float> weights;
		for (std::size_t key = 0; key < times.size(); ++key)
			for (std::size_t shape = 0; shape < shapes; ++shape)
				weights.push_back(shape == 0 ? kBreatheWeights[key] : kLeanWeights[key]);
		const std::size_t output =
		    glb.Add(weights, fastgltf::AccessorType::Scalar, fastgltf::ComponentType::Float);
		sway.samplers.push_back({input, output, fastgltf::AnimationInterpolation::Linear});
		sway.channels.push_back(
		    {sway.samplers.size() - 1, levelNodes[level], fastgltf::AnimationPath::Weights});
	}
	glb.asset.animations.push_back(std::move(sway));
	return glb.Export(root, "figure-levels");
}


std::vector<std::byte> WriteBall()
{
	GlbBuilder glb;
	const Mesh mesh = MakeBall();
	std::vector<glm::vec3> normals;
	normals.reserve(mesh.positions.size());
	for (const glm::vec3 &position : mesh.positions)
		normals.push_back(glm::normalize(position));
	const std::size_t normalAccessor =
	    glb.Add(normals, fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float);
	const std::size_t texCoordAccessor =
	    glb.Add(mesh.texCoords, fastgltf::AccessorType::Vec2, fastgltf::ComponentType::Float);
	fastgltf::Primitive &primitive = glb.AddMesh(mesh, "material-ball", kBall);
	primitive.attributes.push_back({"NORMAL", normalAccessor});
	primitive.attributes.push_back({"TEXCOORD_0", texCoordAccessor});
	const std::size_t root = glb.AddNode("material-ball", glm::vec3{0.0f}, {});
	glb.asset.nodes[root].meshIndex = 0;
	return glb.Export(root, "material-ball");
}


std::vector<std::byte> WriteFadeSheet()
{
	GlbBuilder glb;
	Mesh mesh;
	AddSheet(
	    mesh, 1, 1, [](glm::vec2 at)
	    { return glm::vec3{(at.x - 0.5f) * kFadeSize, (at.y - 0.5f) * kFadeSize, 0.0f}; });
	std::vector<glm::vec4> colours;
	colours.reserve(mesh.texCoords.size());
	for (const glm::vec2 &at : mesh.texCoords)
		colours.emplace_back(1.0f, 1.0f, 1.0f, 1.0f - at.x);
	const std::size_t texCoords =
	    glb.Add(mesh.texCoords, fastgltf::AccessorType::Vec2, fastgltf::ComponentType::Float);
	const std::size_t colourAccessor =
	    glb.Add(colours, fastgltf::AccessorType::Vec4, fastgltf::ComponentType::Float);
	fastgltf::Primitive &primitive = glb.AddMesh(mesh, "fade-sheet", kFade);
	primitive.attributes.push_back({"TEXCOORD_0", texCoords});
	primitive.attributes.push_back({"COLOR_0", colourAccessor});
	const std::size_t root = glb.AddNode("fade-sheet", glm::vec3{0.0f}, {});
	glb.asset.nodes[root].meshIndex = 0;
	return glb.Export(root, "fade-sheet");
}


std::vector<std::byte> WriteHairCards()
{
	GlbBuilder glb;
	Mesh mesh;
	for (int card = 0; card < kHairCards; ++card)
	{
		// Half a turn among them, so the cards, two-faced, make a star of twice as many fins.
		const float yaw = kPi * static_cast<float>(card) / static_cast<float>(kHairCards);
		const glm::vec3 across{std::cos(yaw), 0.0f, -std::sin(yaw)};
		const glm::vec3 out{std::sin(yaw), 0.0f, std::cos(yaw)};
		AddSheet(
		    mesh, 1, kHairCardRows,
		    [&](glm::vec2 at)
		    {
			    return across * ((at.x - 0.5f) * kHairCardWidth) +
			           glm::vec3{0.0f, at.y * kHairCardHeight, 0.0f} +
			           out * (kHairCardBend * at.y * at.y);
		    });
	}
	const std::size_t texCoords =
	    glb.Add(mesh.texCoords, fastgltf::AccessorType::Vec2, fastgltf::ComponentType::Float);
	glb.AddMesh(mesh, "hair-cards", kHairCardSurface).attributes.push_back({"TEXCOORD_0", texCoords});
	const std::size_t root = glb.AddNode("hair-cards", glm::vec3{0.0f}, {});
	glb.asset.nodes[root].meshIndex = 0;
	return glb.Export(root, "hair-cards");
}


std::vector<std::byte> WriteWindow()
{
	GlbBuilder glb;
	glb.AddMesh(MakeWindowFrame(), "window", kWindowFrame);
	glb.asset.meshes.back().primitives.push_back(glb.AddPrimitive(MakeWindowPane(), kWindowPane));
	const std::size_t root = glb.AddNode("window", glm::vec3{0.0f}, {});
	glb.asset.nodes[root].meshIndex = 0;
	return glb.Export(root, "window");
}
// The characters' face (docs/characters.md, "Test content"), a head of ARKit's 52 shapes about its
// centre, facing +Z: an ellipsoid with normals and texture coordinates, so the cook makes its tangents
// and its targets' tangent deltas. The shapes Blender would export sparse are written sparse: each a
// bump of the surface within a radius of a point, eased to nothing at its edge; jawOpen, which moves
// most of the lower face, dense. Its clip, Talk, opens and closes the jaw and blinks. Its wrinkle
// regions (docs/characters.md, "Wrinkle maps") are in its extras, the forehead's own channel a shape
// key with no deltas after the 52, as Blender writes one with its empty sparse accessors omitted, which
// Talk keys; its clips Raise and Squint hold a brow raised and a squint.
constexpr std::string_view kFacePath = "models/characters/face.glb";

constexpr glm::vec3 kFaceRadii{0.09f, 0.12f, 0.1f};

constexpr int kFaceSegmentsAround = 48;

constexpr int kFaceSegmentsAlong = 32;

// A shape is written sparse when it moves fewer than this share of the vertices, as Blender's exporter
// writes a shape key sparse when that is smaller.
constexpr float kSparseShare = 0.25f;

constexpr std::array<std::string_view, 52> kArkitShapes{
    "eyeBlinkLeft",      "eyeLookDownLeft",    "eyeLookInLeft",
    "eyeLookOutLeft",    "eyeLookUpLeft",      "eyeSquintLeft",
    "eyeWideLeft",       "eyeBlinkRight",      "eyeLookDownRight",
    "eyeLookInRight",    "eyeLookOutRight",    "eyeLookUpRight",
    "eyeSquintRight",    "eyeWideRight",       "jawForward",
    "jawLeft",           "jawRight",           "jawOpen",
    "mouthClose",        "mouthFunnel",        "mouthPucker",
    "mouthLeft",         "mouthRight",         "mouthSmileLeft",
    "mouthSmileRight",   "mouthFrownLeft",     "mouthFrownRight",
    "mouthDimpleLeft",   "mouthDimpleRight",   "mouthStretchLeft",
    "mouthStretchRight", "mouthRollLower",     "mouthRollUpper",
    "mouthShrugLower",   "mouthShrugUpper",    "mouthPressLeft",
    "mouthPressRight",   "mouthLowerDownLeft", "mouthLowerDownRight",
    "mouthUpperUpLeft",  "mouthUpperUpRight",  "browDownLeft",
    "browDownRight",     "browInnerUp",        "browOuterUpLeft",
    "browOuterUpRight",  "cheekPuff",          "cheekSquintLeft",
    "cheekSquintRight",  "noseSneerLeft",      "noseSneerRight",
    "tongueOut"};

// A shape as a bump: the point on the face it centres on, how far it reaches, and how far it moves the
// point, along the vector.
struct Bump
{
	glm::vec3 centre;
	float radius;
	glm::vec3 move;
};

// The shapes the reference views show, by name; the rest are smaller bumps at points spread over the
// face's front (Hash), so a face of many shapes is drawn.
constexpr float kEyeHeight = 0.03f;

constexpr float kEyeSpacing = 0.035f;

constexpr float kMouthHeight = -0.045f;

constexpr float kJawReach = 0.12f;

constexpr glm::vec3 kJawOpen{0.0f, -0.06f, -0.02f};

constexpr Bump kBlinkLeft{{kEyeSpacing, kEyeHeight, 0.0f}, 0.028f, {0.0f, -0.006f, -0.012f}};

constexpr Bump kBlinkRight{{-kEyeSpacing, kEyeHeight, 0.0f}, 0.028f, {0.0f, -0.006f, -0.012f}};

constexpr Bump kSmileLeft{{0.03f, kMouthHeight, 0.0f}, 0.03f, {0.008f, 0.012f, -0.004f}};

constexpr Bump kSmileRight{{-0.03f, kMouthHeight, 0.0f}, 0.03f, {-0.008f, 0.012f, -0.004f}};

constexpr Bump kBrowInnerUp{{0.0f, 0.06f, 0.0f}, 0.035f, {0.0f, 0.012f, 0.0f}};

constexpr float kOtherShapeRadius = 0.025f;

constexpr float kOtherShapeMove = 0.006f;

constexpr std::uint32_t kShapeSaltX = 11;

constexpr std::uint32_t kShapeSaltY = 12;

// The clip's keys: the jaw opening and closing twice and the eyes blinking once, over two seconds.
constexpr std::string_view kFaceClip = "Talk";

constexpr std::array kTalkTimes{0.0f, 0.5f, 1.0f, 1.5f, 2.0f};

constexpr std::array kTalkJaw{0.0f, 1.0f, 0.2f, 0.8f, 0.0f};

constexpr std::array kTalkBlink{0.0f, 0.0f, 1.0f, 0.0f, 0.0f};

// The forehead's own wrinkle channel, keyed after the faces reference view's 0.75 s.
constexpr std::string_view kForeheadChannel = "wrinkle.forehead";

constexpr std::array kTalkForehead{0.0f, 0.0f, 0.0f, 1.0f, 0.0f};

// The regions, the shapes that drive each and their gains, in the order face-skin's maps read the
// masks' channels (scripts/make-sample-textures.py): wrinkle map a's, the first mask's four and the
// second's, whose red, the frown's, a does not use and whose green is the blush, set by name alone;
// then b's, the second mask's red, the frown.
constexpr std::string_view kFaceRegions =
    R"([{"name":"forehead","drivers":{"browInnerUp":1,"browOuterUpLeft":0.5,"browOuterUpRight":0.5}},)"
    R"({"name":"squintLeft","drivers":{"eyeSquintLeft":1,"cheekSquintLeft":0.5}},)"
    R"({"name":"squintRight","drivers":{"eyeSquintRight":1,"cheekSquintRight":0.5}},)"
    R"({"name":"nose","drivers":{"noseSneerLeft":0.5,"noseSneerRight":0.5}},)"
    R"({"name":"","drivers":{}},{"name":"blush","drivers":{}},{"name":"","drivers":{}},)"
    R"({"name":"","drivers":{}},)"
    R"({"name":"frown","drivers":{"browDownLeft":0.5,"browDownRight":0.5}}])";

// The expressions the wrinkles reference view holds, each a clip of one key: the shapes it weighs 1.
struct Expression
{
	std::string_view clip;
	std::array<std::string_view, 4> shapes;
};

constexpr std::array kExpressions{
    Expression{"Raise", {"browInnerUp", "browOuterUpLeft", "browOuterUpRight", ""}},
    Expression{"Squint", {"eyeSquintLeft", "eyeSquintRight", "browDownLeft", "browDownRight"}}};


// The point on the face's front, its z from the ellipsoid, at x and y.
glm::vec3 OnFace(glm::vec2 at)
{
	const glm::vec2 within = at / glm::vec2{kFaceRadii};
	return {at, kFaceRadii.z * std::sqrt(std::max(0.0f, 1.0f - glm::dot(within, within)))};
}


// Each vertex's normal, its triangles' face normals summed, as the cook makes them.
std::vector<glm::vec3> SmoothNormals(
    const std::vector<glm::vec3> &positions, const std::vector<std::uint32_t> &indices)
{
	std::vector<glm::vec3> normals(positions.size(), glm::vec3{0.0f});
	for (std::size_t corner = 0; corner + 2 < indices.size(); corner += 3)
	{
		const std::uint32_t a = indices[corner];
		const std::uint32_t b = indices[corner + 1];
		const std::uint32_t c = indices[corner + 2];
		const glm::vec3 face = glm::cross(positions[b] - positions[a], positions[c] - positions[a]);
		normals[a] += face;
		normals[b] += face;
		normals[c] += face;
	}
	for (glm::vec3 &normal : normals)
		normal = glm::normalize(normal);
	return normals;
}


// One shape's position deltas over the face's vertices.
std::vector<glm::vec3> ShapeDeltas(std::size_t shape, const std::vector<glm::vec3> &positions)
{
	std::vector<glm::vec3> deltas(positions.size(), glm::vec3{0.0f});
	const std::string_view name = kArkitShapes.at(shape);
	if (name == "jawOpen")
	{
		// Below the mouth and in front, more the lower and further forward.
		for (std::size_t vertex = 0; vertex < positions.size(); ++vertex)
		{
			const glm::vec3 &at = positions[vertex];
			const float below = std::clamp((kMouthHeight - at.y) / kJawReach + 0.25f, 0.0f, 1.0f);
			const float front = std::clamp(at.z / kFaceRadii.z, 0.0f, 1.0f);
			deltas[vertex] = kJawOpen * below * front;
		}
		return deltas;
	}
	const auto index = static_cast<std::uint32_t>(shape);
	Bump bump{
	    OnFace(
	        glm::vec2{Hash(index, kShapeSaltX) - 0.5f, Hash(index, kShapeSaltY) - 0.5f} *
	        glm::vec2{kFaceRadii}),
	    kOtherShapeRadius, glm::vec3{0.0f}};
	bump.move = glm::normalize(bump.centre) * kOtherShapeMove;
	for (const auto &[named, known] :
	     {std::pair{"eyeBlinkLeft", kBlinkLeft}, std::pair{"eyeBlinkRight", kBlinkRight},
	      std::pair{"mouthSmileLeft", kSmileLeft}, std::pair{"mouthSmileRight", kSmileRight},
	      std::pair{"browInnerUp", kBrowInnerUp}})
		if (name == named)
			bump = {OnFace(glm::vec2{known.centre}), known.radius, known.move};
	for (std::size_t vertex = 0; vertex < positions.size(); ++vertex)
	{
		const float distance = glm::length(positions[vertex] - bump.centre);
		if (distance < bump.radius)
		{
			const float ease = 1.0f - (distance / bump.radius);
			deltas[vertex] = bump.move * ease * ease * (3.0f - (2.0f * ease));
		}
	}
	return deltas;
}


std::vector<std::byte> WriteFace()
{
	Mesh mesh = Lathe(
	    kFaceSegmentsAround, kFaceSegmentsAlong,
	    [](float t)
	    {
		    const float angle = kPi * t;
		    return glm::vec2{kFaceRadii.x * std::sin(angle), -kFaceRadii.y * std::cos(angle)};
	    });

	// The lathe turns about Y with its radius in X and Z: the face is deeper than it is wide.
	for (glm::vec3 &position : mesh.positions)
	{
		position.z *= kFaceRadii.z / kFaceRadii.x;
		mesh.texCoords.emplace_back(
		    0.5f + (std::atan2(position.x, position.z) / kTau),
		    0.5f - (position.y / (2.0f * kFaceRadii.y)));
	}
	const std::vector<glm::vec3> normals = SmoothNormals(mesh.positions, mesh.indices);

	GlbBuilder glb;
	glb.AddMesh(mesh, "face", kFaceSkin);
	const std::size_t normalAccessor =
	    glb.Add(normals, fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float);
	const std::size_t texCoordAccessor =
	    glb.Add(mesh.texCoords, fastgltf::AccessorType::Vec2, fastgltf::ComponentType::Float);
	std::vector<std::vector<fastgltf::Attribute>> targets;
	std::size_t sparseTargets = 0;
	for (std::size_t shape = 0; shape < kArkitShapes.size(); ++shape)
	{
		const std::vector<glm::vec3> positions = ShapeDeltas(shape, mesh.positions);
		std::vector<glm::vec3> shaped = mesh.positions;
		for (std::size_t vertex = 0; vertex < shaped.size(); ++vertex)
			shaped[vertex] += positions[vertex];
		std::vector<glm::vec3> normalDeltas = SmoothNormals(shaped, mesh.indices);
		for (std::size_t vertex = 0; vertex < shaped.size(); ++vertex)
			normalDeltas[vertex] -= normals[vertex];

		// The vertices the shape moves, whose normals are the ones that turn.
		std::vector<std::uint32_t> moved;
		for (std::size_t vertex = 0; vertex < positions.size(); ++vertex)
			if (positions[vertex] != glm::vec3{0.0f} || normalDeltas[vertex] != glm::vec3{0.0f})
				moved.push_back(static_cast<std::uint32_t>(vertex));
		const auto add = [&](const std::vector<glm::vec3> &deltas, bool bounded)
		{
			std::size_t accessor = 0;
			if (!moved.empty() &&
			    static_cast<float>(moved.size()) < kSparseShare * static_cast<float>(deltas.size()))
			{
				std::vector<glm::vec3> values;
				values.reserve(moved.size());
				for (const std::uint32_t vertex : moved)
					values.push_back(deltas[vertex]);
				const std::size_t indices = glb.AddView(moved);
				const std::size_t valuesView = glb.AddView(values);

				// No view of its own: the zeros the sparse values replace.
				accessor = glb.asset.accessors.size();
				fastgltf::Accessor sparse{};
				sparse.count = deltas.size();
				sparse.type = fastgltf::AccessorType::Vec3;
				sparse.componentType = fastgltf::ComponentType::Float;
				sparse.sparse = fastgltf::SparseAccessor{
				    moved.size(), indices, 0, valuesView, 0, fastgltf::ComponentType::UnsignedInt};
				glb.asset.accessors.push_back(std::move(sparse));
			}
			else
				accessor =
				    glb.Add(deltas, fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float);
			if (bounded)
			{
				glm::vec3 low{0.0f};
				glm::vec3 high{0.0f};
				for (const glm::vec3 &delta : deltas)
				{
					low = glm::min(low, delta);
					high = glm::max(high, delta);
				}
				glb.Bound(accessor, {&low.x, 3}, {&high.x, 3});
			}
			return accessor;
		};
		const std::size_t position = add(positions, true);
		targets.push_back({{"POSITION", position}, {"NORMAL", add(normalDeltas, false)}});
		if (glb.asset.accessors[position].sparse)
			++sparseTargets;
	}
	if (sparseTargets == 0 || sparseTargets == kArkitShapes.size())
		throw std::runtime_error("the face's shapes are not some sparse and some dense");

	// The forehead's channel: zeros, with no view.
	fastgltf::Accessor zeros{};
	zeros.count = mesh.positions.size();
	zeros.type = fastgltf::AccessorType::Vec3;
	zeros.componentType = fastgltf::ComponentType::Float;
	targets.push_back({{"POSITION", glb.asset.accessors.size()}});
	glb.asset.accessors.push_back(std::move(zeros));
	const glm::vec3 none{0.0f};
	glb.Bound(targets.back()[0].accessorIndex, {&none.x, 3}, {&none.x, 3});
	const std::size_t targetCount = targets.size();
	fastgltf::Primitive &primitive = glb.asset.meshes.back().primitives.back();
	primitive.attributes.push_back({"NORMAL", normalAccessor});
	primitive.attributes.push_back({"TEXCOORD_0", texCoordAccessor});
	primitive.targets = std::move(targets);
	glb.asset.meshes.back().weights.assign(targetCount, 0.0f);

	const std::size_t root = glb.AddNode("face", glm::vec3{0.0f}, {});
	glb.asset.nodes[root].meshIndex = 0;

	// Talk: a weight for every shape at each key, glTF's layout, the jaw's and the blinks' moving.
	const std::vector<float> times{kTalkTimes.begin(), kTalkTimes.end()};
	const std::size_t input =
	    glb.Add(times, fastgltf::AccessorType::Scalar, fastgltf::ComponentType::Float);
	glb.Bound(input, {&times.front(), 1}, {&times.back(), 1});
	std::vector<float> weights;
	for (std::size_t key = 0; key < times.size(); ++key)
	{
		for (const std::string_view name : kArkitShapes)
			weights.push_back(
			    name == "jawOpen"                                   ? kTalkJaw.at(key)
			    : name == "eyeBlinkLeft" || name == "eyeBlinkRight" ? kTalkBlink.at(key)
			                                                        : 0.0f);
		weights.push_back(kTalkForehead.at(key));
	}
	const std::size_t output =
	    glb.Add(weights, fastgltf::AccessorType::Scalar, fastgltf::ComponentType::Float);
	fastgltf::Animation talk{};
	talk.name = kFaceClip;
	talk.samplers.push_back({input, output, fastgltf::AnimationInterpolation::Linear});
	talk.channels.push_back({0, root, fastgltf::AnimationPath::Weights});
	glb.asset.animations.push_back(std::move(talk));

	// Each expression's one key, at the start.
	const std::vector<float> start{0.0f};
	for (const Expression &expression : kExpressions)
	{
		const std::size_t at =
		    glb.Add(start, fastgltf::AccessorType::Scalar, fastgltf::ComponentType::Float);
		glb.Bound(at, {&start.front(), 1}, {&start.front(), 1});
		std::vector<float> held(targetCount, 0.0f);
		for (std::size_t shape = 0; shape < kArkitShapes.size(); ++shape)
			if (std::ranges::find(expression.shapes, kArkitShapes[shape]) != expression.shapes.end())
				held[shape] = 1.0f;
		fastgltf::Animation clip{};
		clip.name = expression.clip;
		clip.samplers.push_back(
		    {at, glb.Add(held, fastgltf::AccessorType::Scalar, fastgltf::ComponentType::Float),
		     fastgltf::AnimationInterpolation::Step});
		clip.channels.push_back({0, root, fastgltf::AnimationPath::Weights});
		glb.asset.animations.push_back(std::move(clip));
	}

	glb.meshExtras = R"({"targetNames":[)";
	for (std::size_t shape = 0; shape < kArkitShapes.size(); ++shape)
		glb.meshExtras += std::format("{}\"{}\"", shape == 0 ? "" : ",", kArkitShapes[shape]);
	glb.meshExtras += std::format(R"(,"{}"],"wrinkleRegions":{}}})", kForeheadChannel, kFaceRegions);
	return glb.Export(root, "face");
}


// The eyeball's radius along a direction at an angle from its front: the sphere's, with the cornea's
// bulge over it, a dome eased to nothing at the cornea's rim.
float EyeballRadius(float polar)
{
	const float fromAxis = kEyeRadius * std::sin(polar);
	if (polar >= kPi / 2.0f || fromAxis >= kCorneaRim)
		return kEyeRadius;
	const float within = fromAxis / kCorneaRim;
	const float eased = 1.0f - (within * within);
	return kEyeRadius + (kCorneaBulge * eased * eased);
}


// The eyeball's surface's height over its centre's plane at a point across its front, the radius
// found again at the angle it gives.
float EyeballHeight(glm::vec2 at)
{
	const float across = glm::length(at);
	float radius = EyeballRadius(std::asin(std::min(across / kEyeRadius, 1.0f)));
	constexpr int kRefinements = 8;
	for (int refinement = 0; refinement < kRefinements; ++refinement)
		radius = EyeballRadius(std::asin(std::min(across / radius, 1.0f)));
	return std::sqrt(std::max(0.0f, (radius * radius) - (across * across)));
}


// Texture coordinates over a square of the half-width about the eye's axis, v down the image.
glm::vec2 AcrossFront(glm::vec2 at, float halfWidth)
{
	return {0.5f + (at.x / (2.0f * halfWidth)), 0.5f - (at.y / (2.0f * halfWidth))};
}


// Rings of a fixed count of vertices about the eye's axis, after a first vertex on the axis when the
// first ring is one: each ring's triangles to the next, its front the side the rings run out to,
// counter-clockwise about +Z. A last ring of one closes it.
void JoinRings(Mesh &mesh, int rings, int segments, bool openFirst, bool closeLast)
{
	const auto count = static_cast<std::uint32_t>(segments);
	const std::uint32_t first = openFirst ? 0 : 1;
	const auto vertex = [&](int ring, std::uint32_t segment)
	{ return first + (static_cast<std::uint32_t>(ring) * count) + (segment % count); };
	for (std::uint32_t segment = 0; segment < count; ++segment)
	{
		if (!openFirst)
			mesh.indices.insert(mesh.indices.end(), {0, vertex(0, segment), vertex(0, segment + 1)});
		for (int ring = 0; ring + 1 < rings; ++ring)
		{
			const std::uint32_t a = vertex(ring, segment);
			const std::uint32_t b = vertex(ring, segment + 1);
			const std::uint32_t c = vertex(ring + 1, segment + 1);
			const std::uint32_t d = vertex(ring + 1, segment);
			mesh.indices.insert(mesh.indices.end(), {a, d, c, a, c, b});
		}
		if (closeLast)
		{
			const auto last = static_cast<std::uint32_t>(mesh.positions.size() - 1);
			mesh.indices.insert(
			    mesh.indices.end(), {vertex(rings - 1, segment), last, vertex(rings - 1, segment + 1)});
		}
	}
}


// The eyeball, or a shell over it from its front to an angle, lifted over it.
Mesh MakeEyeShell(float lastPolar, float lift, bool closed)
{
	Mesh mesh;
	const auto place = [&](float polar, float around)
	{
		const float radius = EyeballRadius(polar) + lift;
		const glm::vec3 position{
		    radius * std::sin(polar) * std::cos(around), radius * std::sin(polar) * std::sin(around),
		    (radius * std::cos(polar)) - kEyeSetback};
		mesh.positions.push_back(position);
		mesh.texCoords.push_back(AcrossFront({position.x, position.y}, kEyeRadius));
	};
	place(0.0f, 0.0f);
	const int rings = closed ? kEyeRings - 1 : kEyeRings;
	for (int ring = 1; ring <= rings; ++ring)
		for (int segment = 0; segment < kEyeSegments; ++segment)
			place(
			    lastPolar * static_cast<float>(ring) / static_cast<float>(kEyeRings),
			    kTau * static_cast<float>(segment) / static_cast<float>(kEyeSegments));
	if (closed)
		place(lastPolar, 0.0f);
	JoinRings(mesh, rings, kEyeSegments, false, closed);
	return mesh;
}


float LidHeight(glm::vec2 at)
{
	return kLidHeight * std::exp(-glm::dot(at, at) / (2.0f * kLidSpread * kLidSpread));
}


// The opening's edge at an angle about the eye's axis, the upper half above it.
glm::vec2 OpeningEdge(float angle)
{
	const float height = std::sin(angle) >= 0.0f ? kOpeningTop : kOpeningBottom;
	return {kOpeningHalfWidth * std::cos(angle), height * std::sin(angle)};
}


// The lids: a ring on the eyeball under the opening's edge, so the opening has a wall the eye sits
// behind, then rings from the edge out to the patch's, closer together towards the opening.
Mesh MakeLids()
{
	Mesh mesh;
	for (int segment = 0; segment < kLidSegments; ++segment)
	{
		const float angle = kTau * static_cast<float>(segment) / static_cast<float>(kLidSegments);
		const glm::vec2 edge = OpeningEdge(angle);
		mesh.positions.emplace_back(edge, EyeballHeight(edge) - kEyeSetback + kLidWallClearance);
		mesh.texCoords.push_back(AcrossFront(edge, kLidPatchRadius));
	}
	for (int ring = 0; ring <= kLidRings; ++ring)
	{
		const float out = static_cast<float>(ring) / static_cast<float>(kLidRings);
		for (int segment = 0; segment < kLidSegments; ++segment)
		{
			const float angle = kTau * static_cast<float>(segment) / static_cast<float>(kLidSegments);
			const glm::vec2 at = glm::mix(
			    OpeningEdge(angle), kLidPatchRadius * glm::vec2{std::cos(angle), std::sin(angle)},
			    out * out);
			mesh.positions.emplace_back(at, LidHeight(at));
			mesh.texCoords.push_back(AcrossFront(at, kLidPatchRadius));
		}
	}
	JoinRings(mesh, kLidRings + 2, kLidSegments, true, false);
	return mesh;
}


// The tear line, three rows along the lower lid's edge, from the eye out onto the lid: u along the
// lid, v across it, 1 on the eye.
Mesh MakeTearLine()
{
	Mesh mesh;
	constexpr std::array kRows{
	    std::pair{-kTearInside, 1.0f}, std::pair{0.0f, 0.4f}, std::pair{-kTearLift, 0.0f}};
	for (int segment = 0; segment <= kTearSegments; ++segment)
	{
		const float along = static_cast<float>(segment) / static_cast<float>(kTearSegments);
		const glm::vec2 edge = OpeningEdge(kPi + (kPi * along));
		const glm::vec2 outwards = glm::normalize(edge);
		const float eyeHeight = EyeballHeight(edge) - kEyeSetback + kLidWallClearance;

		// The strip lies on the eyeball inside the edge, climbs the lid's wall at the edge, and ends on
		// the lid's own edge, the wall's top.
		const std::array heights{
		    EyeballHeight(edge - (outwards * kTearInside)) - kEyeSetback + kTearLift,
		    eyeHeight + kTearLift, LidHeight(edge)};
		for (std::size_t row = 0; row < kRows.size(); ++row)
		{
			const auto &[offset, across] = kRows[row];
			mesh.positions.emplace_back(edge + (outwards * offset), heights[row]);
			mesh.texCoords.emplace_back(along, across);
		}
	}

	// Each row's quads to the next, the rows running outwards, the segments counter-clockwise about +Z.
	const auto rows = static_cast<std::uint32_t>(kRows.size());
	for (std::uint32_t segment = 0; segment < static_cast<std::uint32_t>(kTearSegments); ++segment)
		for (std::uint32_t row = 0; row + 1 < rows; ++row)
		{
			const std::uint32_t a = (segment * rows) + row;
			const std::uint32_t b = a + rows;
			const std::uint32_t c = b + 1;
			const std::uint32_t d = a + 1;
			mesh.indices.insert(mesh.indices.end(), {a, d, c, a, c, b});
		}
	return mesh;
}


// The eye's four meshes, each with its texture coordinates, under one node each: the opaque eyeball
// and lids, then the occlusion and the tear line.
std::vector<std::byte> WriteEye()
{
	GlbBuilder glb;
	const std::array parts{
	    std::tuple{MakeEyeShell(kPi, 0.0f, true), "eyeball", kEyeball},
	    std::tuple{MakeLids(), "eye-lids", kLids},
	    std::tuple{MakeEyeShell(kPi / 2.0f, kOcclusionLift, false), "eye-occlusion", kEyeOcclusion},
	    std::tuple{MakeTearLine(), "eye-tear-line", kTearLine}};
	std::vector<std::size_t> nodes;
	for (const auto &[mesh, name, surface] : parts)
	{
		const std::size_t texCoords =
		    glb.Add(mesh.texCoords, fastgltf::AccessorType::Vec2, fastgltf::ComponentType::Float);
		glb.AddMesh(mesh, name, surface).attributes.push_back({"TEXCOORD_0", texCoords});
		nodes.push_back(glb.AddNode(name, glm::vec3{0.0f}, {}));
		glb.asset.nodes.back().meshIndex = glb.asset.meshes.size() - 1;
	}
	const std::size_t root = glb.AddNode("eye", glm::vec3{0.0f}, std::move(nodes));
	return glb.Export(root, "eye");
}
} // namespace


int main(int argc, char **argv)
{
	if (argc != 2)
	{
		Core::Log(Core::Severity::Error, kMeshes, "Usage: jettison_test_meshes <directory>");
		return Jettison::Core::kUsageExitCode;
	}
	try
	{
		const std::filesystem::path root{argv[1]};
		for (const Asteroid &asteroid : kAsteroids)
			Write(root, asteroid.path, MakeAsteroid(asteroid), kRock);
		Write(root, kCorridorPath, MakeCorridor(), kHull);
		Write(root, kJunctionPath, MakeJunction(), kHull);
		Write(root, kPanelPath, MakePanel(), kHull);
		Write(root, kHabPath, MakeHab(), kHull);
		Write(root, kTrussPath, MakeTruss(), kHull);
		Core::WriteFileDurably(root / kFigurePath, WriteFigure());
		Core::Log(Core::Severity::Info, kMeshes, "{}", (root / kFigurePath).string());
		Core::WriteFileDurably(root / kFigureLevelsPath, WriteFigureLevels());
		Core::Log(Core::Severity::Info, kMeshes, "{}", (root / kFigureLevelsPath).string());
		Core::WriteFileDurably(root / kWindowPath, WriteWindow());
		Core::Log(Core::Severity::Info, kMeshes, "{}", (root / kWindowPath).string());
		Core::WriteFileDurably(root / kFacePath, WriteFace());
		Core::Log(Core::Severity::Info, kMeshes, "{}", (root / kFacePath).string());
		Core::WriteFileDurably(root / kBallPath, WriteBall());
		Core::Log(Core::Severity::Info, kMeshes, "{}", (root / kBallPath).string());
		Core::WriteFileDurably(root / kEyePath, WriteEye());
		Core::Log(Core::Severity::Info, kMeshes, "{}", (root / kEyePath).string());
		Core::WriteFileDurably(root / kFadePath, WriteFadeSheet());
		Core::Log(Core::Severity::Info, kMeshes, "{}", (root / kFadePath).string());
		Core::WriteFileDurably(root / kHairCardsPath, WriteHairCards());
		Core::Log(Core::Severity::Info, kMeshes, "{}", (root / kHairCardsPath).string());
	}
	catch (const std::exception &error)
	{
		Core::Log(Core::Severity::Error, kMeshes, "{}", error.what());
		return 1;
	}
	return 0;
}
