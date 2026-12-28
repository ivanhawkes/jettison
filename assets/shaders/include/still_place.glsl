// Where a still thing's mesh node stands from the camera, for still_things.comp and for the CPU's draws of the same
// things (SceneDraws.cpp), to the bit: a thing drawn by the one, or traced or cast by the other, is in one place.
//
// It is written in the subset of GLSL that GLM also compiles as C++, as post.glsl is, with precise defined to
// nothing: that has each sum and product rounded alone, in the order written, as the C++ is compiled to.

#ifndef JETTISON_STILL_PLACE_GLSL
#define JETTISON_STILL_PLACE_GLSL

// A transform's first three rows.
struct StillRows
{
	vec4 x;
	vec4 y;
	vec4 z;
};

vec4 StillRow(vec4 row, StillRows by)
{
	precise vec4 x = by.x * row.x;
	precise vec4 y = by.y * row.y;
	precise vec4 z = by.z * row.z;
	precise vec4 sum = x + y;
	precise vec4 whole = sum + z;
	return whole;
}

// The sum of a place and one in two parts, rounded once: a thing's place from its holder is large, and what the camera
// has moved is small. Without it a wood would swim by its rounding.
float StillSum(float place, float high, float low)
{
	precise float sum = place + high;
	precise float taken = sum - place;
	precise float left = sum - taken;
	precise float ofPlace = place - left;
	precise float ofHigh = high - taken;
	precise float lost = ofPlace + ofHigh;
	precise float rest = lost + low;
	precise float whole = sum + rest;
	return whole;
}

// The mesh node to the holder, by the thing's rows to it and the node's to the thing.
StillRows StillToHolder(StillRows thing, StillRows node)
{
	StillRows rows = StillRows(StillRow(thing.x, node), StillRow(thing.y, node), StillRow(thing.z, node));
	precise vec3 place = vec3(rows.x.w, rows.y.w, rows.z.w) + vec3(thing.x.w, thing.y.w, thing.z.w);
	rows.x.w = place.x;
	rows.y.w = place.y;
	rows.z.w = place.z;
	return rows;
}

// And to render space, by the holder's rows to that and what is left of its place past a float.
StillRows StillToRender(StillRows holder, vec4 low, StillRows node)
{
	StillRows rows = StillRows(StillRow(holder.x, node), StillRow(holder.y, node), StillRow(holder.z, node));
	rows.x.w = StillSum(rows.x.w, holder.x.w, low.x);
	rows.y.w = StillSum(rows.y.w, holder.y.w, low.y);
	rows.z.w = StillSum(rows.z.w, holder.z.w, low.z);
	return rows;
}

#endif
