// A far picture's surface at a pixel (docs/rendering.md, "Pictures of trees"): which of the pictures round it is seen
// there, and where on it, by the heights it holds and the wind.
#include "picture_frames.glsl"
#include "tree_wind.glsl"

// picture.program.yaml's.
const uint kPictureColour = 0u;
const uint kPictureSurface = 1u;
const uint kPictureBall = 0u;
const uint kPictureBox = 1u;
const uint kPictureGrid = 2u;
const uint kPictureLeaf = 3u;

#ifdef PICTURE_VERTEX
#define PICTURE_IO out
#else
#define PICTURE_IO in
#endif
// The thing's axes and its ball's middle in render space, and its scale.
layout(location = 0) flat PICTURE_IO vec3 fragAxisX;
layout(location = 1) flat PICTURE_IO vec3 fragAxisY;
layout(location = 2) flat PICTURE_IO vec3 fragAxisZ;
layout(location = 3) flat PICTURE_IO vec4 fragMiddle;
// The cells of two of the three pictures nearest; the shares of those two, and the cell of the third.
layout(location = 4) flat PICTURE_IO vec4 fragCells;
layout(location = 5) flat PICTURE_IO vec4 fragPick;
layout(location = 6) flat PICTURE_IO vec2 fragFade;
// Its wind: TreeWind's lean, swing and own.
layout(location = 7) flat PICTURE_IO vec4 fragWind;
#ifdef DEPTH_PREPASS
// How far its middle has come since the last frame, with the frames of history it may keep, and its wind then.
layout(location = 8) flat PICTURE_IO vec4 fragMoved;
layout(location = 9) flat PICTURE_IO vec4 fragLastWind;
#endif
layout(location = 10) flat PICTURE_IO uint fragObject;
layout(location = 11) flat PICTURE_IO float fragStray;

#ifndef PICTURE_VERTEX
// The guesses at how high the surface stands under a pixel, each from a level finer than the last, and how many
// levels coarser than the pixel's own the last is from.
const int kPictureGuesses = 2;
const float kPictureCoarse = 1.0;
// The texels it is read at are finer than the pixels by this much of a level, as temporal anti-aliasing has it.
const float kPictureBias = -0.5;
// Between nothing, a limb and a leaf in the colour's alpha (Pictures.cpp).
const float kPictureCut = 0.3;
const float kPictureLeafCut = 0.8;
// The least a ray goes down a picture for each metre of depth.
const float kPictureDown = 1.0e-4;

struct Seen
{
	vec3 at;
	vec3 normal;
	vec4 colour;
	bool leaf;
	float depth;
	// How far the wind has it, and had it a frame ago.
	vec3 carried;
	vec3 lastCarried;
};

// Another at each of temporal anti-aliasing's phases, so that it mixes them.
float PictureNoise()
{
	return fract(FadeInNoise(uvec2(gl_FragCoord.yx) * uvec2(1u, 3u)) + dot(jitter.xy, vec2(3.0, 7.0)));
}

// The finest level of a texture that is held, of all it has (docs/rendering.md, "Streaming textures").
int PictureFinest(uint slot, vec4 grid)
{
	int whole = textureSize(sampler2D(materialTextures[MaterialTextureIndex(slot)], edgeSampler), 0).x;
	return findMSB(int(grid.y * grid.z)) - findMSB(whole);
}

// One texel, never a mean of them (Pictures.cpp's Texel).
vec4 PictureTexel(uint slot, vec2 cell, vec2 at, int level, int finest, vec4 grid)
{
	level = max(level, finest);
	int side = int(grid.z) >> level;
	ivec2 texel = ivec2(cell) * side + clamp(ivec2(at * float(side)), ivec2(0), ivec2(side - 1));
	return texelFetch(
	    sampler2D(materialTextures[MaterialTextureIndex(slot)], edgeSampler), texel, level - finest);
}

vec3 PictureCarried(vec3 place, vec4 wind, float slow)
{
	return TreeCarried(place, TreeWind(wind.xy, wind.z, 0.0, slow, 0.0, wind.w));
}

// False where nothing of it is seen at the pixel. The same in the prepass and after it, to the bit.
bool SeePicture(out Seen seen)
{
	vec4 ball = MaterialParameter(kPictureBall);
	vec4 grid = MaterialParameter(kPictureGrid);

	// One of the three at each pixel, by their shares: what is mixed is the pixels, so none is blurred by another.
	float noise = PictureNoise();
	vec2 cell = noise < fragPick.x                ? fragCells.xy
	            : noise < fragPick.x + fragPick.y ? fragCells.zw
	                                              : fragPick.zw;
	precise vec3 way = PictureWay(cell, grid.y);
	precise vec3 right = PictureRight(way);
	precise vec3 up = PictureUp(way);

	// The pixel's ray, a metre of depth long, in render space and the thing's.
	mat3 axes = mat3(fragAxisX, fragAxisY, fragAxisZ);
	float scale = fragMiddle.w;
	precise vec2 ndc = gl_FragCoord.xy / frame.clusterTile.zw * 2.0 - 1.0 +
	                   vec2(frame.projection[2][0], frame.projection[2][1]);
	precise vec3 ray = transpose(mat3(frame.view)) *
	                   vec3(ndc.x / frame.projection[0][0], ndc.y / frame.projection[1][1], -1.0);
	precise vec3 along = (ray * axes) / scale;
	precise vec3 eye = (-fragMiddle.xyz * axes) / scale;
	precise float nears = dot(along, way);
	if (nears >= -kPictureDown)
		return false;

	precise vec2 slope = vec2(dot(along, right), dot(along, up)) / ball.w;
	float pixel = 2.0 * ball.w * scale / grid.z;
	float exact = log2(length(fragMiddle.xyz) * frame.environment.y / pixel) + kPictureBias;
	int level = int(clamp(floor(exact + fract(noise * 7.0)), 0.0, grid.w - 1.0));
	int finest = PictureFinest(kPictureSurface, grid);
	precise float high = 0.0;
	seen.carried = vec3(0.0);
	seen.lastCarried = vec3(0.0);
	for (int guess = 0; guess < kPictureGuesses; ++guess)
	{
		precise float down = (high - dot(eye, way)) / nears;
		precise vec2 at = vec2(dot(eye, right), dot(eye, up)) / ball.w + slope * down;
		int coarse = min(level + kPictureGuesses - 1 - guess + int(kPictureCoarse), int(grid.w) - 1);
		high = (PictureTexel(kPictureSurface, cell, at * 0.5 + 0.5, coarse, finest, grid).a * 2.0 - 1.0) * ball.w;

		// The wind has moved what is there: the still tree is seen from as far the other way.
		if (guess == 0 && fragWind.z > 0.0)
		{
			precise vec3 place = axes * ((eye + along * down + ball.xyz) * scale);
			seen.carried = PictureCarried(place, fragWind, frame.wind.way.z * kWindTurn);
#ifdef DEPTH_PREPASS
			seen.lastCarried = PictureCarried(place, fragLastWind, frame.lastWind.way.z * kWindTurn);
#endif
			eye -= (seen.carried * axes) / scale;
		}
	}
	precise float eyeHigh = dot(eye, way);
	precise vec2 at =
	    (vec2(dot(eye, right), dot(eye, up)) / ball.w + slope * ((high - eyeHigh) / nears)) * 0.5 + 0.5;
	if (any(lessThan(at, vec2(0.0))) || any(greaterThan(at, vec2(1.0))))
		return false;
	seen.colour = PictureTexel(kPictureColour, cell, at, level, PictureFinest(kPictureColour, grid), grid);
	if (seen.colour.a < kPictureCut)
		return false;
	vec4 surface = PictureTexel(kPictureSurface, cell, at, level, finest, grid);
	precise float away = ((surface.a * 2.0 - 1.0) * ball.w - eyeHigh) / nears;
	// Where the picture has it, and not where the ray crosses its height: the ray need not have met it there, and
	// what is moved into the crown is in its shadow.
	vec2 aside = (at * 2.0 - 1.0) * ball.w;
	seen.at = fragMiddle.xyz + seen.carried +
	          axes * ((right * aside.x + up * aside.y + way * (surface.a * 2.0 - 1.0) * ball.w) * scale);
	seen.leaf = seen.colour.a > kPictureLeafCut;
	vec2 tilt = surface.rg * 2.0 - 1.0;
	seen.normal = normalize(
	    axes * (right * tilt.x + up * tilt.y + way * sqrt(max(1.0 - dot(tilt, tilt), 0.0))));
	seen.depth = (frame.projection[3][2] - frame.projection[2][2] * away) / away;
	return true;
}
#endif
