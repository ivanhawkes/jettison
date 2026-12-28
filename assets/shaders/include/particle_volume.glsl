// A particle's volume (docs/rendering-effects.md, "Flames with depth"): each frame of its sheet a drum of heats, upright,
// kept as levels from its foot up, kVolumeLevelsATile to a tile of the frame, one in each of its channels, the tiles in
// rows from the top left. How it stands, where a ray is in it, and which levels a height is between.
//
// Written in the subset of GLSL that GLM also compiles: the render suite runs this source as C++.

#ifndef JETTISON_PARTICLE_VOLUME_GLSL
#define JETTISON_PARTICLE_VOLUME_GLSL

const uint kVolumeLevelsATile = 4u;

struct VolumeLevels
{
	// The tile that holds the lower of the two, its channel there, and how much of the upper there is.
	uint tile;
	uint channel;
	float share;
};

// The levels a height from 0 to 1 is between, of a frame of so many tiles: each level's own height is its middle.
VolumeLevels VolumeLevelsAt(float up, uint tiles)
{
	uint count = tiles * kVolumeLevelsATile;
	float at = clamp(up * float(count) - 0.5f, 0.0f, float(count) - 1.0f);
	uint below = min(uint(at), count - 2u);
	VolumeLevels levels;
	levels.tile = below / kVolumeLevelsATile;
	levels.channel = below % kVolumeLevelsATile;
	levels.share = at - float(below);
	return levels;
}

// The volume's ways to the right, up and towards its front, up being the way its emitter sends: an emitter turned to
// stand its flame up, and no more, has the volume as it was made.
mat3 VolumeAxes(vec3 up)
{
	vec3 beside = abs(up.x) < 0.9f ? vec3(1.0f, 0.0f, 0.0f) : vec3(0.0f, 0.0f, 1.0f);
	vec3 across = normalize(beside - up * dot(beside, up));
	return mat3(across, up, cross(across, up));
}

// Where along a ray, from a place a way, the drum that stands in the box from 0 to 1 begins and ends: not before it begins
// where the ray misses it. Fires are round, and the box's corners would be gone through for nothing.
vec2 VolumeSpan(vec3 from, vec3 way)
{
	vec2 beside = vec2(from.x - 0.5f, from.z - 0.5f);
	vec2 across = vec2(way.x, way.z);
	float speed = max(dot(across, across), 1.0e-12f);
	float nearing = -dot(beside, across) / speed;
	float within = nearing * nearing - (dot(beside, beside) - 0.25f) / speed;
	if (within <= 0.0f)
		return vec2(0.0f);
	float rise = abs(way.y) < 1.0e-6f ? 1.0e-6f : way.y;
	float foot = -from.y / rise;
	float top = (1.0f - from.y) / rise;
	return vec2(
	    max(nearing - sqrt(within), min(foot, top)), min(nearing + sqrt(within), max(foot, top)));
}

#endif
