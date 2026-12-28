// The wind at a tree a frame draws (wind.glsl), for its meshlets and for its pictures alike.

#ifndef JETTISON_TREE_WIND_GLSL
#define JETTISON_TREE_WIND_GLSL

#include "frame.glsl"

// How many pixels a metre is at a tree where it begins to sway, and where it sways whole: there the top of one is
// carried some three of them.
const float kTreeSwaysFrom = 15.0;
const float kTreeSwaysWhole = 30.0;

// The wind at the tree the transform puts in render space.
TreeWind WindAtTree(mat4 model, Wind wind)
{
	float pixels = abs(frame.projection[1][1]) * frame.clusterTile.w * 0.5 / max(length(model[3].xyz), 0.01);

	// Its turn about its trunk sets it apart from its neighbours.
	float own = 3.1 * model[0].x + 2.3 * model[0].z;
	return TreeWindAt(model[3].xz, own, smoothstep(kTreeSwaysFrom, kTreeSwaysWhole, pixels), wind);
}

#endif
