#include <jettison/render/MeshletCull.h>

#include <glm/gtc/matrix_access.hpp>

#include <jettison/geometry/Meshlets.h>
#include <jettison/math/Integer.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <stdexcept>

namespace Jettison::Render
{
// The shaders' own source, as C++: meshlet_cull.glsl is written in the subset of GLSL that GLM
// accepts.
namespace Glsl
{
using namespace glm;
#include "meshlet_cull.glsl"
} // namespace Glsl

static_assert(Glsl::kMeshletNoGroup == kMeshletNoGroup);
static_assert(Glsl::kMeshletAhead == kMeshletAhead);
static_assert(Glsl::kMeshletMaxVertices == kMeshletMaxVertices);
static_assert(Glsl::kMeshletMaxTriangles == kMeshletMaxTriangles);
static_assert(Glsl::kMeshletTaskGroup == kMeshletTaskGroup);
static_assert(Glsl::kMeshletMeshGroup == kMeshletMeshGroup);
static_assert(sizeof(Glsl::MeshletCullEntry) == sizeof(GpuMeshletCull));
static_assert(sizeof(Glsl::MeshletGroupEntry) == sizeof(GpuMeshletGroup));
static_assert(sizeof(Glsl::MeshletView) == sizeof(GpuMeshletView));
static_assert(Glsl::kMeshletViewPlanes == std::tuple_size_v<decltype(GpuMeshletView::planes)>);

namespace
{
glm::vec4 Sphere(const Geometry::MeshletBounds &bounds)
{
	return {bounds.centre, bounds.radius};
}


Glsl::MeshletCullEntry ToGlsl(const GpuMeshletCull &meshlet)
{
	Glsl::MeshletCullEntry entry;
	entry.sphere = meshlet.sphere;
	entry.cone = meshlet.cone;
	entry.group = meshlet.group;
	entry.refined = meshlet.refined;
	entry.unused0 = 0;
	entry.unused1 = 0;
	return entry;
}


Glsl::MeshletGroupEntry ToGlsl(const GpuMeshletGroup &group)
{
	Glsl::MeshletGroupEntry entry;
	entry.sphere = group.sphere;
	entry.error = group.error;
	return entry;
}


Glsl::MeshletView ToGlsl(const GpuMeshletView &view)
{
	Glsl::MeshletView glsl;
	for (std::size_t plane = 0; plane < view.planes.size(); ++plane)
		glsl.planes[plane] = view.planes[plane];
	glsl.pixelsPerRadian = view.pixelsPerRadian;
	glsl.threshold = view.threshold;
	glsl.nearPlane = view.nearPlane;
	glsl.cones = view.cones;
	return glsl;
}


// A plane facing along the direction, holding points where dot(direction, p) + offset >= 0, with a
// unit normal.
glm::vec4 Plane(const glm::dvec3 &direction, double offset)
{
	const double length = glm::length(direction);
	return glm::vec4{glm::dvec4{direction / length, offset / length}};
}
} // namespace


MeshletCullTables MakeMeshletCullTables(const Geometry::MeshletFile &file)
{
	MeshletCullTables tables;
	tables.meshlets.reserve(file.meshlets.size());
	for (const Geometry::Meshlet &meshlet : file.meshlets)
		tables.meshlets.push_back(MeshletCullEntry(meshlet));
	tables.groups.reserve(file.groups.size());
	for (const Geometry::MeshletGroup &group : file.groups)
		tables.groups.push_back(MeshletGroupEntry(group));
	return tables;
}


GpuMeshletCull MeshletCullEntry(const Geometry::Meshlet &meshlet)
{
	return {
	    Sphere(meshlet.bounds),
	    {meshlet.coneAxis, meshlet.coneCutoff},
	    meshlet.group,
	    meshlet.refined < 0 ? kMeshletNoGroup : static_cast<std::uint32_t>(meshlet.refined),
	    0,
	    0};
}


GpuMeshletGroup MeshletGroupEntry(const Geometry::MeshletGroup &group)
{
	return {Sphere(group.bounds), {group.bounds.error, 1.0f, 1.0f, static_cast<float>(group.depth)}};
}


std::vector<bool> ResidentGroups(
    const MeshletCullTables &tables, const std::vector<bool> &residentMeshlets)
{
	if (residentMeshlets.size() != tables.meshlets.size())
		throw std::invalid_argument(
		    std::format(
		        "{} residency flags for {} meshlets", residentMeshlets.size(), tables.meshlets.size()));
	std::vector<bool> resident(tables.groups.size(), true);
	for (std::size_t meshlet = 0; meshlet < tables.meshlets.size(); ++meshlet)
		if (!residentMeshlets[meshlet])
			resident.at(tables.meshlets[meshlet].group) = false;

	// A group whose simplified meshlets are in one that is not resident is not either, which reaches
	// a finer group a pass: as many passes as the hierarchy is deep.
	for (bool changed = true; changed;)
	{
		changed = false;
		for (const GpuMeshletCull &meshlet : tables.meshlets)
			if (meshlet.refined != kMeshletNoGroup && resident.at(meshlet.refined) &&
			    !resident.at(meshlet.group))
			{
				resident[meshlet.refined] = false;
				changed = true;
			}
	}
	return resident;
}


void MarkResidentGroups(MeshletCullTables &tables, const std::vector<bool> &residentMeshlets)
{
	const std::vector<bool> resident = ResidentGroups(tables, residentMeshlets);
	for (std::size_t group = 0; group < tables.groups.size(); ++group)
	{
		tables.groups[group].error.y = resident[group] ? 1.0f : 0.0f;
		tables.groups[group].error.z = tables.groups[group].error.y;
	}
}


GpuMeshletView MakeMeshletView(const Frustum &frustum, const LodSelection &selection)
{
	GpuMeshletView view;
	for (std::size_t plane = 0; plane < frustum.planes.size(); ++plane)
		view.planes[plane] = PlaneAbout(frustum.planes[plane], selection.from);
	view.pixelsPerRadian = static_cast<float>(selection.pixelsPerRadian);
	view.threshold = static_cast<float>(selection.thresholdPixels);
	view.nearPlane = static_cast<float>(selection.nearPlane);
	view.cones = 1.0f;
	return view;
}


GpuMeshletView MakeCascadeMeshletView(const ShadowCascade &cascade, const LodSelection &selection)
{
	// The map's x and y run from -1 to 1 and its depth from 1 on the sun's side to 0 on the far side;
	// each row of the matrix is one of them, as CastsInto reads it.
	const glm::dmat4 matrix{cascade.matrix};
	const auto row = [&](int index) { return glm::dvec3{glm::row(matrix, index)}; };
	GpuMeshletView view = MakeMeshletView({}, selection);
	view.planes[0] = Plane(-row(0), 1.0 - matrix[3][0]);
	view.planes[1] = Plane(row(0), 1.0 + matrix[3][0]);
	view.planes[2] = Plane(-row(1), 1.0 - matrix[3][1]);
	view.planes[3] = Plane(row(1), 1.0 + matrix[3][1]);
	view.planes[4] = Plane(row(2), matrix[3][2]);
	for (glm::vec4 &plane : view.planes)
		plane = PlaneAbout(plane, selection.from);
	view.cones = 0.0f;
	return view;
}


float MeshletCones(const glm::dmat4 &transform)
{
	const glm::dmat3 axes{transform};
	const double squared =
	    (glm::dot(axes[0], axes[0]) + glm::dot(axes[1], axes[1]) + glm::dot(axes[2], axes[2])) / 3.0;
	if (squared <= 0.0)
		return 0.0f;
	for (int first = 0; first < 3; ++first)
		for (int second = first; second < 3; ++second)
		{
			const double expected = first == second ? squared : 0.0;
			if (std::abs(glm::dot(axes[first], axes[second]) - expected) >
			    kUniformScaleTolerance * squared)
				return 0.0f;
		}
	return 1.0f;
}


std::vector<std::uint32_t> CullMeshlets(
    const GpuMeshletView &view, const MeshletInstance &instance, const MeshletCullTables &tables,
    float slack)
{
	if (std::size_t{instance.firstMeshlet} + instance.meshletCount > tables.meshlets.size())
		throw std::out_of_range("an instance's meshlets are past its cull table");
	const Glsl::MeshletView glslView = ToGlsl(view);
	std::vector<std::uint32_t> visible;
	for (std::uint32_t index = instance.firstMeshlet;
	     index < instance.firstMeshlet + instance.meshletCount; ++index)
	{
		const GpuMeshletCull &meshlet = tables.meshlets[index];
		const GpuMeshletGroup &group = tables.groups.at(meshlet.group);
		const GpuMeshletGroup &refined =
		    meshlet.refined == kMeshletNoGroup ? group : tables.groups.at(meshlet.refined);
		if (Glsl::MeshletVisibleCuts(
		        ToGlsl(meshlet), ToGlsl(group), ToGlsl(refined), instance.model, instance.scale,
		        instance.cones, glslView, instance.cutBefore, slack) != 0u)
			visible.push_back(index);
	}
	return visible;
}


void WriteMeshletFeedback(
    const GpuMeshletView &view, const MeshletInstance &instance, const MeshletCullTables &tables,
    std::span<const std::uint32_t> meshletPages, std::span<std::uint32_t> words, std::uint32_t stamp,
    float ahead)
{
	if (std::size_t{instance.firstMeshlet} + instance.meshletCount > tables.meshlets.size() ||
	    meshletPages.size() != tables.meshlets.size() || words.size() < tables.groups.size())
		throw std::out_of_range("an instance's meshlets are past its cull table or its feedback");
	const std::size_t pageCount = words.size() - tables.groups.size();
	if (std::ranges::any_of(meshletPages, [&](std::uint32_t page) { return page >= pageCount; }))
		throw std::out_of_range("a meshlet's page is past the feedback's");
	const Glsl::MeshletView glslView = ToGlsl(view);
	for (std::uint32_t index = instance.firstMeshlet;
	     index < instance.firstMeshlet + instance.meshletCount; ++index)
	{
		const GpuMeshletCull &meshlet = tables.meshlets[index];
		const Glsl::MeshletGroupEntry group = ToGlsl(tables.groups.at(meshlet.group));
		const Glsl::MeshletGroupEntry refined =
		    meshlet.refined == kMeshletNoGroup ? group : ToGlsl(tables.groups.at(meshlet.refined));
		if (Glsl::MeshletPageUsed(group, instance.model, instance.scale, glslView))
			words[meshletPages[index]] = stamp;
		if (Glsl::MeshletWants(
		        ToGlsl(meshlet), group, refined, instance.model, instance.scale, glslView))
			words[pageCount + meshlet.refined] = stamp;
		if (ahead == 0.0f)
			continue;
		const auto grown = [&](auto entry)
		{
			entry.sphere =
			    Glsl::MeshletAheadSphere(entry.sphere, instance.model, instance.scale, ahead);
			return entry;
		};
		const auto mark = [&](std::uint32_t &word)
		{
			if (word != stamp)
				word = stamp | kMeshletAhead;
		};
		if (Glsl::MeshletPageUsed(grown(group), instance.model, instance.scale, glslView))
			mark(words[meshletPages[index]]);
		if (Glsl::MeshletWants(
		        grown(ToGlsl(meshlet)), grown(group), grown(refined), instance.model, instance.scale,
		        glslView))
			mark(words[pageCount + meshlet.refined]);
	}
}


std::string CheckKeptMeshlets(
    const GpuMeshletView &view, const MeshletInstance &instance, const MeshletCullTables &tables,
    std::span<const std::uint32_t> kept, std::uint64_t firstBit)
{
	constexpr unsigned kWordBits = 32;
	if (firstBit + instance.firstMeshlet + instance.meshletCount > kept.size() * kWordBits)
		throw std::out_of_range("an instance's kept meshlets are past the bits read back");
	const auto keptBit = [&](std::uint32_t meshlet)
	{
		const std::uint64_t bit = firstBit + meshlet;
		return (kept[bit / kWordBits] >> (bit % kWordBits) & 1u) != 0;
	};
	const std::vector<std::uint32_t> required =
	    CullMeshlets(view, instance, tables, -kMeshletCheckSlack);
	const std::vector<std::uint32_t> allowed = CullMeshlets(view, instance, tables, kMeshletCheckSlack);
	for (const std::uint32_t meshlet : required)
		if (!keptBit(meshlet))
			return std::format("meshlet {} was left out, which the CPU keeps", meshlet);
	auto next = allowed.begin();
	for (std::uint32_t meshlet = instance.firstMeshlet;
	     meshlet < instance.firstMeshlet + instance.meshletCount; ++meshlet)
	{
		while (next != allowed.end() && *next < meshlet)
			++next;
		if (keptBit(meshlet) && (next == allowed.end() || *next != meshlet))
			return std::format("meshlet {} was kept, which the CPU leaves out", meshlet);
	}
	return {};
}
std::vector<MeshletDispatch> MeshletDispatches(
    std::uint32_t meshletCount, std::uint32_t instanceCount, std::uint32_t taskGroup)
{
	std::vector<MeshletDispatch> dispatches;
	const std::uint64_t runMeshlets = std::uint64_t{kMinTaskWorkGroups} * taskGroup;
	for (std::uint64_t first = 0; first < meshletCount; first += runMeshlets)
	{
		const auto count =
		    static_cast<std::uint32_t>(std::min<std::uint64_t>(runMeshlets, meshletCount - first));
		const auto groups = Math::DivideUp<std::uint32_t>(count, taskGroup);
		const std::uint32_t rows = std::min(kMinTaskWorkGroups, kMinTaskWorkGroupTotal / groups);
		for (std::uint32_t instance = 0; instance < instanceCount; instance += rows)
			dispatches.push_back(
			    {static_cast<std::uint32_t>(first), count, instance, groups,
			     std::min(rows, instanceCount - instance)});
	}
	return dispatches;
}

} // namespace Jettison::Render
