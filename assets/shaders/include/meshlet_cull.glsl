// The meshlets' culling (docs/rendering.md, "Culling meshlets"): which of an instance's meshlets a
// view draws. A meshlet is drawn when it is in the cut its view's error threshold makes through the
// hierarchy, its sphere is inside the view's planes, and its cone does not face wholly away from the
// camera. The cull pass runs it on the GPU, and the renderer's CPU reference (render/MeshletCull.h)
// compiles it as C++, so the meshlet check compares the GPU with this source and not a copy of it.
//
// It is written in the subset of GLSL that GLM also compiles as C++, as clusters.glsl is: no
// swizzles, no out parameters, no struct constructors, float literals with an f suffix.
//
// Everything is in render space, metres from the camera, as a float: the camera is at the origin.
// Each test takes a slack, a share of the distances it compares, which widens what it keeps when
// positive and narrows it when negative; only the CPU reference passes one, to tell a disagreement
// from rounding, and the GPU passes zero.

#ifndef JETTISON_MESHLET_CULL_GLSL
#define JETTISON_MESHLET_CULL_GLSL

// The most a meshlet holds that the mesh stage draws: Render::kMeshletMaxVertices and
// kMeshletMaxTriangles. A model cut into larger meshlets draws on the indexed path.
const uint kMeshletMaxVertices = 128u;
const uint kMeshletMaxTriangles = 128u;

// The task stage's meshlets a workgroup, and the mesh stage's invocations a meshlet:
// Render::kMeshletTaskGroup and kMeshletMeshGroup.
const uint kMeshletTaskGroup = 32u;
const uint kMeshletMeshGroup = 32u;

// A meshlet of the finest level, simplified from no group.
const uint kMeshletNoGroup = 0xffffffffu;

// A group's error for one simplified no further: Geometry::MeshletBounds's FLT_MAX.
const float kMeshletRootError = 3.4e38f;

const uint kMeshletViewPlanes = 5u;

// A meshlet's entry in its model's cull table: its sphere (centre, radius) and its cone (unit axis,
// cutoff) in the mesh's space, the group it is in and the group it was simplified from, each an
// index into the model's group table.
struct MeshletCullEntry
{
	vec4 sphere;
	vec4 cone;
	uint group;
	uint refined;
	uint unused0;
	uint unused1;
};

// A group's entry: its sphere in the mesh's space, its error (x), the error of the meshlets
// simplified from it, and (y) 1 where the group is resident and 0 where it is not
// (Render::MarkResidentGroups): its meshlets' pages are in the pool, and so is every coarser group
// that a meshlet simplified from it is in. Its z is y as it was before the model's last pages came,
// while the model cross-fades from that cut to the one y makes, and y otherwise
// (Render::MeshletResidency). Its w is how deep it is in the hierarchy, 0 for the finest, which no test reads.
struct MeshletGroupEntry
{
	vec4 sphere;
	vec4 error;
};

// What a view culls against. Its planes face in, a point p inside each when dot(plane.xyz, p) +
// plane.w >= 0: the camera's frustum, or a shadow cascade's square and far side. Its error threshold
// in pixels, the pixels an error of a metre covers at a metre (Render::LodSelection), and the near
// plane, which an error is projected no nearer than. Cones is 1 to cull by cone and 0 not to, as a
// cascade does not.
struct MeshletView
{
	vec4 planes[kMeshletViewPlanes];
	float pixelsPerRadian;
	float threshold;
	float nearPlane;
	float cones;
};

// A sphere of the mesh's in render space: the centre through the instance's transform, the radius
// times its largest scale.
vec4 MeshletSphereInView(vec4 sphere, mat4 model, float scale)
{
	vec4 centre = model * vec4(sphere.x, sphere.y, sphere.z, 1.0f);
	return vec4(centre.x, centre.y, centre.z, sphere.w * scale);
}

// The pixels an error covers at a sphere's nearest point to the camera, or at the near plane, as
// Render::ProjectedError has it.
float MeshletProjectedError(vec4 sphere, float error, MeshletView view)
{
	float distance = max(length(vec3(sphere)) - sphere.w, view.nearPlane);
	return error * view.pixelsPerRadian / distance;
}

// Whether a group's error, scaled, covers more than the threshold where its sphere is: whether the
// meshlets simplified from it are too coarse to draw.
bool MeshletGroupTooCoarse(MeshletGroupEntry group, mat4 model, float scale, MeshletView view,
                           float slack)
{
	if (group.error.x >= kMeshletRootError)
		return true;
	vec4 sphere = MeshletSphereInView(group.sphere, model, scale);
	return MeshletProjectedError(sphere, group.error.x * scale, view) > view.threshold * (1.0f - slack);
}

// Whether a group's meshlets draw in place of the ones simplified from it: it is resident, and too
// coarse is what was simplified from it. A group that is not resident leaves those coarser meshlets
// to draw, and they are resident, since a resident group's coarser groups are.
bool MeshletGroupRefines(MeshletGroupEntry group, mat4 model, float scale, MeshletView view,
                         float slack)
{
	return group.error.y != 0.0f && MeshletGroupTooCoarse(group, model, scale, view, slack);
}

// Whether the meshlet is in the cut: its own group refines, so nothing coarser draws in its place,
// and the group it was simplified from, whose error is its own, does not. Every meshlet of a group
// reads the same group's entry, so they agree, and a group's sphere holds its finer groups' and its
// error is no less than theirs, so the groups that refine are every coarser group of each that does,
// residency holding the same, and the cut through the hierarchy is whole, with no crack and no
// overlap, however few groups are resident.
bool MeshletInCut(MeshletCullEntry meshlet, MeshletGroupEntry group, MeshletGroupEntry refined,
                  mat4 model, float scale, MeshletView view, float slack)
{
	if (!MeshletGroupRefines(group, model, scale, view, slack))
		return false;
	return meshlet.refined == kMeshletNoGroup ||
	       !MeshletGroupRefines(refined, model, scale, view, -slack);
}

// The cuts a meshlet is in, a bit each: the one its groups' residency makes now (y), and the one it
// made before the model's last pages came (z), which the model cross-fades from (docs/rendering.md,
// "Fading in what loads late"). Where the model is not fading the two are one.
const uint kMeshletCutNow = 1u;
const uint kMeshletCutBefore = 2u;

// The share of the dither's range (fade_in.glsl) a meshlet in those cuts draws, of the instance's from x to y: one in
// one of the two alone that its model cross-fades between draws that cut's, the cut now up to how far the change has
// faded in, and the cut before it the rest. One in both, or of no meshlets, is as the instance.
vec2 CutShare(vec2 share, float cutFade, uint cuts)
{
	if (cuts == kMeshletCutNow)
		share.y = min(share.y, cutFade);
	else if (cuts == kMeshletCutBefore)
		share.x = cutFade;
	return share;
}

// The group as it was resident before the model's last pages came.
MeshletGroupEntry MeshletGroupBefore(MeshletGroupEntry group)
{
	MeshletGroupEntry before = group;
	before.error.y = group.error.z;
	return before;
}

// Whether a sphere in render space is inside every one of the view's planes, or crosses one.
bool MeshletInView(vec4 sphere, MeshletView view, float slack)
{
	vec3 centre = vec3(sphere);
	float allowance = sphere.w + slack * (length(centre) + sphere.w);
	for (uint plane = 0u; plane < kMeshletViewPlanes; ++plane)
		if (dot(vec3(view.planes[plane]), centre) + view.planes[plane].w < -allowance)
			return false;
	return true;
}

// Whether the view uses the pages of the group's meshlets: the group refines, and its sphere is in the
// view. A group's sphere holds its finer groups', so a coarser group of one in use is in use too, and
// every meshlet of a group reads the same entry, so a group's pages are used, or not, together.
bool MeshletPageUsed(MeshletGroupEntry group, mat4 model, float scale, MeshletView view)
{
	return MeshletGroupRefines(group, model, scale, view, 0.0f) &&
	       MeshletInView(MeshletSphereInView(group.sphere, model, scale), view, 0.0f);
}

// Whether every one of the meshlet's triangles faces away from the camera: its cone's axis through
// the transform (meshopt's rule with the sphere, docs/rendering.md, "The meshlet page file"). A
// mirrored draw's front face turns with its winding, so its axis is not flipped. Cones is 1 to cull
// by cone and 0 not to: 0 for a transform whose scale is not the same along every axis, which the
// cone does not hold under.
bool MeshletFacesAway(vec4 sphere, vec4 cone, mat4 model, float cones, float slack)
{
	if (cones == 0.0f || cone.w >= 1.0f)
		return false;
	vec3 axis = normalize(mat3(model) * vec3(cone));
	vec3 centre = vec3(sphere);
	float distance = length(centre);
	return dot(centre, axis) >= cone.w * distance + sphere.w + slack * (distance + sphere.w);
}

// Whether the view wants the group the meshlet was simplified from, which is not resident: the meshlet
// is in the cut, inside the view's planes, and too coarse to draw. Streaming reads that group's pages
// (docs/rendering.md, "Streaming meshlets"). Its cone is not tested: a meshlet facing away may have
// finer ones that do not. The refined group's entry is read only when the meshlet has one.
bool MeshletWants(MeshletCullEntry meshlet, MeshletGroupEntry group, MeshletGroupEntry refined,
                  mat4 model, float scale, MeshletView view)
{
	if (meshlet.refined == kMeshletNoGroup || refined.error.y != 0.0f)
		return false;
	if (!MeshletInCut(meshlet, group, refined, model, scale, view, 0.0f) ||
	    !MeshletGroupTooCoarse(refined, model, scale, view, 0.0f))
		return false;
	return MeshletInView(MeshletSphereInView(meshlet.sphere, model, scale), view, 0.0f);
}

// The bit of a feedback word that says what set it was the view ahead alone (MeshletAheadSphere).
const uint kMeshletAhead = 0x80000000u;

// A sphere of the mesh's grown by a share of its distance, so that it is as near, and as far into the view, as it may be
// from where the camera will soon be. A group's sphere still holds its finer groups', each grown so, and what the view uses
// or wants of the entries as they are it does of them grown.
vec4 MeshletAheadSphere(vec4 sphere, mat4 model, float scale, float ahead)
{
	vec4 seen = MeshletSphereInView(sphere, model, scale);
	return vec4(sphere.x, sphere.y, sphere.z, sphere.w + ahead * length(vec3(seen)) / scale);
}

// The cuts the view draws the instance's meshlet in (kMeshletCutNow and kMeshletCutBefore), 0 for
// none: the cut before only where before is true, as the camera's view is, which dithers between the
// two; a cascade's draws the cut now, as the shadow pass has no fragment stage to dither with. The
// refined group's entry is read only when the meshlet has one.
uint MeshletVisibleCuts(MeshletCullEntry meshlet, MeshletGroupEntry group, MeshletGroupEntry refined,
                        mat4 model, float scale, float cones, MeshletView view, bool before,
                        float slack)
{
	uint cuts = 0u;
	if (MeshletInCut(meshlet, group, refined, model, scale, view, slack))
		cuts = kMeshletCutNow;
	if (before && MeshletInCut(meshlet, MeshletGroupBefore(group), MeshletGroupBefore(refined), model,
	                           scale, view, slack))
		cuts = cuts | kMeshletCutBefore;
	if (cuts == 0u)
		return 0u;
	vec4 sphere = MeshletSphereInView(meshlet.sphere, model, scale);
	if (!MeshletInView(sphere, view, slack))
		return 0u;
	if (view.cones != 0.0f && MeshletFacesAway(sphere, meshlet.cone, model, cones, slack))
		return 0u;
	return cuts;
}

#endif
