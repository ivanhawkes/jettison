// The decals of a frame (docs/rendering.md, "Decals"): what the renderer packs of each, the clusters' lists of those in
// view, and the tests of a box, which the assignment program (cluster_decals.comp) and the programs that lay them
// (decal_marks.glsl) share.
//
// It is written in the subset of GLSL that GLM also compiles as C++, as clusters.glsl is, for the render suite's tests
// (render/Decals.h), but for the buffers, which need clusters.glsl.

#ifndef JETTISON_DECALS_GLSL
#define JETTISON_DECALS_GLSL

// Render::GpuDecal, whose layout is asserted there.
struct Decal
{
	// From render space to the box, which runs from -1 to 1 along each of its axes: a row for each, the last of them the
	// way out of the surface it lies on.
	vec4 across;
	vec4 up;
	vec4 outward;
	// xy: how many times its picture goes across the box and up it; z: how much of it shows, from 0 to 1.
	vec4 laid;
	// x: where its material's block starts in the frame's material buffer (material_block.glsl).
	uvec4 material;
};

// Where a surface faces the box's axis by less than the second of these cosines it takes nothing, and by the first and
// over it all: 60 and 75 degrees. A corner whose sides are 45 off the axis takes it whole, and a side square to the surface it
// is laid on, down which its picture would smear, none.
const float kDecalSquarely = 0.5f;
const float kDecalAslant = 0.25f;

// The share of the box's depth, from its middle, over which a decal goes at each end, so none ends in a line there.
const float kDecalDeep = 0.7f;

// How much of a decal a surface with that normal takes at that depth in the box, from -1 to 1.
float DecalShare(vec3 normal, vec4 outward, float depth)
{
	float faces = dot(normal, vec3(outward)) / length(vec3(outward));
	return smoothstep(kDecalAslant, kDecalSquarely, faces) * (1.0f - smoothstep(kDecalDeep, 1.0f, abs(depth)));
}

// Whether a cluster reaches between two opposite sides of the box, whose row is given in view space.
bool DecalSidesReach(vec3 row, float offset, vec3 least, vec3 most)
{
	vec3 centre = (least + most) * 0.5f;
	vec3 extent = (most - least) * 0.5f;
	return abs(dot(row, centre) + offset) <= 1.0f + dot(abs(row), extent);
}

// Whether a decal may lie on something in a cluster, whose bounds in view space are given: by the box's own three axes, so
// a cluster off one of its edges may be said to be reached, which costs its surfaces a test and changes nothing. The view
// matrix is a rotation.
bool DecalReachesCluster(Decal decal, mat3 view, vec3 least, vec3 most)
{
	return DecalSidesReach(view * vec3(decal.outward), decal.outward.w, least, most) &&
	       DecalSidesReach(view * vec3(decal.up), decal.up.w, least, most) &&
	       DecalSidesReach(view * vec3(decal.across), decal.across.w, least, most);
}

// What a mirror's ray meets is not in the view, so its decals are not found by the clusters but by slabs: the box about all
// that a ray may meet is cut into so many across each axis, each with a bit for every decal that reaches into it, and
// those of a place are the ones in all three of its slabs.
const uint kDecalSlabs = 128u;

#ifndef __cplusplus
// The slabs, along X, then Y, then Z, each of so many words: the box's least corner, and slabs a metre along each axis.
layout(std430, set = 0, binding = 45) readonly buffer DecalSlabs
{
	vec4 decalSlabsFrom;
	vec4 decalSlabsPerMetre;
	uint decalSlabWords;
	uint decalSlabPadding[3];
	uint decalSlabBits[];
};

// The frame's decals: the view's in the order they are laid, the later over the earlier, then those a mirror's rays may meet,
// the view's among them again, in the same order.
layout(std430, set = 0, binding = 43) readonly buffer DecalList
{
	uint decalsInView;
	uint decalsMirrored;
	uvec2 decalPadding;
	Decal decals[];
};

// Each cluster's decals, as cluster_decals.comp wrote them: the count of entries reserved, which the frame's reset pass zeroed;
// each cluster's first entry and how many it has, or kClusterAllLights where they did not fit; and the entries.
#ifdef WRITES_DECAL_CLUSTERS
layout(std430, set = 0, binding = 44) buffer DecalClusters
#else
layout(std430, set = 0, binding = 44) readonly buffer DecalClusters
#endif
{
	uint decalIndexCount;
	uint decalClusterPadding;
	uvec2 clusterDecals[kClusterCount];
	uint decalIndices[];
};
#endif

#endif
