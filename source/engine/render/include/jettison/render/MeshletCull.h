#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <jettison/render/Culling.h>
#include <jettison/render/Shadows.h>

namespace Jettison::Geometry
{
struct Meshlet;
struct MeshletFile;
struct MeshletGroup;
} // namespace Jettison::Geometry

namespace Jettison::Render
{
// The most a meshlet holds that the mesh stage draws (meshlet_cull.glsl): a
// model cut into larger meshlets draws on the indexed path. Within every device's
// maxMeshOutputVertices and maxMeshOutputPrimitives (256), and with the lit program's outputs within
// its maxMeshOutputMemorySize (32 KiB), as larger ones are not.
inline constexpr std::uint32_t kMeshletMaxVertices = 128;
inline constexpr std::uint32_t kMeshletMaxTriangles = 128;

// The task stage's meshlets a workgroup and the mesh stage's invocations a meshlet (meshlet_cull.glsl).
inline constexpr std::uint32_t kMeshletTaskGroup = 32;
inline constexpr std::uint32_t kMeshletMeshGroup = 32;

// Which of an instance's meshlets a view draws (docs/rendering.md, "Culling meshlets"), on the CPU.
// The tests are assets/shaders/include/meshlet_cull.glsl compiled as C++, the source the cull pass
// runs, so this reference and the render suite's tests check that source rather than a copy of it.
// An instance is the CPU's to cull whole first, in double precision, as every draw is (Culling.h):
// these are the tests within it, in float, in render space.

// A meshlet simplified from no group (GpuMeshletCull::refined).
inline constexpr std::uint32_t kMeshletNoGroup = 0xffff'ffffu;

// A meshlet's entry in its model's cull table, std430, as meshlet_cull.glsl's MeshletCullEntry: its
// sphere (centre, radius) and cone (unit axis, cutoff) in the mesh's space, and its group and the
// group it was simplified from (kMeshletNoGroup for one of the finest level's), by their index in the
// model's group table.
struct GpuMeshletCull
{
	glm::vec4 sphere{0.0f};
	glm::vec4 cone{0.0f, 0.0f, 0.0f, 1.0f};
	std::uint32_t group{0};
	std::uint32_t refined{kMeshletNoGroup};
	std::uint32_t unused0{0};
	std::uint32_t unused1{0};
};
static_assert(sizeof(GpuMeshletCull) == 48);

// A group's entry, as MeshletGroupEntry: its sphere in the mesh's space, its error in x, in y 1
// where it is resident and 0 where it is not (MarkResidentGroups), and in z y as it was before its
// model's last pages came, while the model cross-fades from that cut (MeshletResidency).
// Its w is how deep it is in the hierarchy, 0 for the finest, which only the view of levels shows.
struct GpuMeshletGroup
{
	glm::vec4 sphere{0.0f};
	glm::vec4 error{0.0f};
};
static_assert(sizeof(GpuMeshletGroup) == 32);

// What a view culls against, std430, as MeshletView: five planes facing in, a point p inside each
// when dot(plane.xyz, p) + plane.w >= 0; the error threshold and what it is projected by
// (LodSelection); and cones, 1 to cull by cone and 0 not to.
struct GpuMeshletView
{
	std::array<glm::vec4, 5> planes{};
	float pixelsPerRadian{1.0f};
	float threshold{1.0f};
	float nearPlane{0.1f};
	float cones{1.0f};
};
static_assert(sizeof(GpuMeshletView) == 96);

// The views a frame culls meshlets against (frame.glsl's meshletViews): the camera's, then each
// shadow cascade's.
inline constexpr std::size_t kMeshletViews = 1 + kShadowMaps;

// A page file's cull tables: an entry for each of its meshlets and each of its groups, in the file's
// order, the indices the file's.
struct MeshletCullTables
{
	std::vector<GpuMeshletCull> meshlets;
	std::vector<GpuMeshletGroup> groups;
};

// Every group resident.
MeshletCullTables MakeMeshletCullTables(const Geometry::MeshletFile &file);

// One meshlet's cull entry and one group's, as MakeMeshletCullTables makes them, for a table of some
// of a file's.
GpuMeshletCull MeshletCullEntry(const Geometry::Meshlet &meshlet);

GpuMeshletGroup MeshletGroupEntry(const Geometry::MeshletGroup &group);

// Marks the tables' groups resident or not (GpuMeshletGroup::error's y, and its z alike), given which
// of their meshlets are, by index (ResidentGroups): a group is resident when every one of its meshlets
// is, and every group that a meshlet simplified from it is in is resident too. So a group's meshlets
// draw in place of the coarser ones simplified from it only where those could draw themselves, and the
// cut stays whole however few pages are in, as long as each part's coarsest group is resident. Throws
// std::invalid_argument for flags not one a meshlet.
void MarkResidentGroups(MeshletCullTables &tables, const std::vector<bool> &residentMeshlets);

// Which of the tables' groups are resident, by index, as MarkResidentGroups marks them. Throws
// std::invalid_argument for flags not one a meshlet.
std::vector<bool> ResidentGroups(
    const MeshletCullTables &tables, const std::vector<bool> &residentMeshlets);

// The camera's view: its frustum and level-of-detail selection, culling by cone. The planes are about
// where the selection's distances are from, and so is every sphere that is tested against the view.
GpuMeshletView MakeMeshletView(const Frustum &frustum, const LodSelection &selection);

// A shadow cascade's view: the four sides of its map's square and its far side, which hold the prism
// CastsInto tests, without its rounded corners, so a sphere it keeps the planes keep; the camera's
// selection, so the cascade draws the meshlets the view does; and no cones, since a meshlet facing
// away from the camera may still face the sun.
GpuMeshletView MakeCascadeMeshletView(const ShadowCascade &cascade, const LodSelection &selection);

// Whether an instance's meshlets are culled by their cones (meshlet_cull.glsl's MeshletFacesAway): 1
// for a transform whose scale is the same along its three axes and which shears nothing, within
// kUniformScaleTolerance, mirrored or not; 0 for any other, which the cones do not hold under.
float MeshletCones(const glm::dmat4 &transform);

// How far a transform's axes may stray from one length and from square to each other, as a share
// of their length squared, and still be uniform: a millionth of the scale and a little more than a
// float's rounding of a rotation.
inline constexpr double kUniformScaleTolerance = 1.0e-4;

// An instance of a part's meshlets: its transform to render space, its largest scale and cones,
// its part's meshlets, a range of its model's cull table, and whether the cut its model is
// cross-fading from is drawn too, as the camera's view draws it (meshlet_cull.glsl's
// MeshletVisibleCuts).
struct MeshletInstance
{
	glm::mat4 model{1.0f};
	float scale{1.0f};
	float cones{1.0f};
	std::uint32_t firstMeshlet{0};
	std::uint32_t meshletCount{0};
	bool cutBefore{false};
};

// The meshlets the view draws of the instance, by their index in the table, in order: in either cut,
// where it draws the one before too. A positive
// slack keeps more and a negative one fewer (meshlet_cull.glsl); the GPU's own is zero.
std::vector<std::uint32_t> CullMeshlets(
    const GpuMeshletView &view, const MeshletInstance &instance, const MeshletCullTables &tables,
    float slack = 0.0f);

// The bit of a feedback word that says the view would have set it only from ahead
// (meshlet_cull.glsl's).
inline constexpr std::uint32_t kMeshletAhead = 0x8000'0000u;

// What the task stage writes to a model's feedback for an instance (meshlets.glsl's MeshletFeedback),
// on the CPU, from the same source: a word a page, then a word a group. A meshlet whose group refines
// within the view (meshlet_cull.glsl's MeshletPageUsed) sets its page's word to the stamp, as that
// group's pages are in use; one that wants the group it was
// simplified from (meshlet_cull.glsl's MeshletWants) sets that group's word. meshletPages gives each
// meshlet of the table its page. Where ahead is above 0, what the view would use or want with each
// meshlet that share of its distance nearer (meshlet_cull.glsl's MeshletAheadSphere), and does not as
// it is, has the stamp with kMeshletAhead. Throws std::out_of_range for an instance past the table, or
// words too few for its pages and groups.
void WriteMeshletFeedback(
    const GpuMeshletView &view, const MeshletInstance &instance, const MeshletCullTables &tables,
    std::span<const std::uint32_t> meshletPages, std::span<std::uint32_t> words, std::uint32_t stamp,
    float ahead = 0.0f);

// The meshlet check's slack (docs/rendering.md, "Drawing meshlets"): what the task stage kept is
// right when it holds every meshlet the CPU keeps at this slack less and none it leaves out at this
// slack more. A ten-thousandth of the distances compared is far past a float's rounding and the
// GPU's own, and far short of a meshlet a centimetre clear of a plane 10 m off.
inline constexpr float kMeshletCheckSlack = 1.0e-4f;

// What the task stage kept of an instance's meshlets against the CPU's: `kept` a bit for each meshlet
// of the table, meshlet m's at `firstBit` + m, set for one it kept. The first meshlet it kept that the
// CPU leaves out, or left out that the CPU keeps, beyond the slack, described; empty when they agree.
std::string CheckKeptMeshlets(
    const GpuMeshletView &view, const MeshletInstance &instance, const MeshletCullTables &tables,
    std::span<const std::uint32_t> kept, std::uint64_t firstBit);

// What every device with mesh shaders takes (VK_EXT_mesh_shader's required limits): task workgroups
// along each of a dispatch's axes (maxTaskWorkGroupCount), and in all (maxTaskWorkGroupTotalCount).
inline constexpr std::uint32_t kMinTaskWorkGroups = 65'535;
inline constexpr std::uint32_t kMinTaskWorkGroupTotal = std::uint32_t{1} << 22;

// One dispatch of a meshlet draw's task stage: a run of the primitive's meshlets, from its first,
// over a run of the batch's instances, from its first; and its workgroups along X (the run's
// meshlets, taskGroup a workgroup) and Y (an instance each).
struct MeshletDispatch
{
	std::uint32_t firstMeshlet{0};
	std::uint32_t meshletCount{0};
	std::uint32_t firstInstance{0};
	std::uint32_t groups{0};
	std::uint32_t rows{0};
};

// The dispatches that draw a primitive's meshlets for a batch's instances within every device's
// limits: runs of at most kMinTaskWorkGroups workgroups of meshlets, each over its instances in
// rows that keep a dispatch within kMinTaskWorkGroups along Y and kMinTaskWorkGroupTotal in all.
std::vector<MeshletDispatch> MeshletDispatches(
    std::uint32_t meshletCount, std::uint32_t instanceCount, std::uint32_t taskGroup);

// What the meshlet check has found over a run (RendererOptions::meshletCheck).
struct MeshletCheckTotals
{
	// The frames whose kept meshlets were read back and compared, the instances compared over them
	// (one an instance in each view that drew it) and the meshlets kept.
	std::uint64_t frames{0};
	std::uint64_t instances{0};
	std::uint64_t kept{0};

	// The meshlets occlusion culling left out of the camera's view over those frames, which the check
	// counts as kept: it compares the tests before that one.
	std::uint64_t hidden{0};

	// The frames that disagreed with the CPU, and what the first did.
	std::uint64_t failures{0};
	std::string firstFailure;
};
} // namespace Jettison::Render
