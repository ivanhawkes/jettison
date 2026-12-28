// The sides a far picture shows a thing from (picture.glsl): a square of them over the upper half of the
// octahedron round it, its edge the horizon. The cook draws them by the same (Pictures.cpp).
//
// It is written in the subset of GLSL that GLM also compiles as C++, as post.glsl is.

#ifndef JETTISON_PICTURE_FRAMES_GLSL
#define JETTISON_PICTURE_FRAMES_GLSL

// The way from the thing to who sees it so, of the picture in a cell of so many a side.
vec3 PictureWay(vec2 cell, float across)
{
	float s = cell.x * (2.0f / (across - 1.0f)) - 1.0f;
	float t = cell.y * (2.0f / (across - 1.0f)) - 1.0f;
	vec3 way = vec3((s + t) * 0.5f, 0.0f, (s - t) * 0.5f);
	way.y = max(1.0f - abs(way.x) - abs(way.z), 0.0f);
	return normalize(way);
}

// The place among the cells of a way, from below the horizon the horizon's.
vec2 PicturePlace(vec3 way, float across)
{
	float sum = max(abs(way.x) + max(way.y, 0.0f) + abs(way.z), 1.0e-6f);
	vec2 at = vec2(way.x + way.z, way.x - way.z) / sum;
	return (at * 0.5f + vec2(0.5f)) * (across - 1.0f);
}

// The three cells of the triangle of the grid a place is in, and the share of each.
struct PictureCells
{
	vec2 first;
	vec2 second;
	vec2 third;
	vec3 shares;
};

PictureCells PictureCellsAt(vec2 place, float across)
{
	PictureCells cells;
	cells.first = clamp(floor(place), vec2(0.0f), vec2(across - 2.0f));
	vec2 part = clamp(place - cells.first, vec2(0.0f), vec2(1.0f));
	cells.second = cells.first + (part.x > part.y ? vec2(1.0f, 0.0f) : vec2(0.0f, 1.0f));
	cells.third = cells.first + vec2(1.0f);
	cells.shares = vec3(1.0f - max(part.x, part.y), abs(part.x - part.y), min(part.x, part.y));
	return cells;
}

// Its picture's axes across it.
vec3 PictureRight(vec3 way)
{
	return way.y > 0.999f ? vec3(1.0f, 0.0f, 0.0f) : normalize(cross(vec3(0.0f, 1.0f, 0.0f), way));
}

vec3 PictureUp(vec3 way)
{
	return cross(way, PictureRight(way));
}

#endif
