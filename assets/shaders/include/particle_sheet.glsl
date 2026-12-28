// A particle's picture (docs/rendering-effects.md, "Particles with pictures"): a sheet of frames that play in turn, in
// rows from the top left. Which two a particle shows and how much of the second, and where in the sheet and at which
// of its levels a frame is read, so that none shows its neighbour.
//
// Written in the subset of GLSL that GLM also compiles: the render suite runs this source as C++, and the geometry
// module holds the program and its materials to it.

#ifndef JETTISON_PARTICLE_SHEET_GLSL
#define JETTISON_PARTICLE_SHEET_GLSL

// particle.program.yaml's parameters: x, y: the frames across and down, z: how many there are, w: how many times a
// second they go round, or 0 for once over the life; and x: how far each is turned at birth at the most, either way,
// y: how far it goes on turning a second at the most, either way, in radians, z: the share of them that are
// mirrored; and x: how unlike the particles go towards their heats' light at the end, y: 1 where the material has heats;
// and x, y: the tiles across and down a frame that is a volume (particle_volume.glsl), or 0, z: its height and w: how
// deep its flame is where it gives the whole of its light, both as shares of its width.
const uint kParticleSheet = 0u;
const uint kParticleTurn = 1u;
const uint kParticleHeat = 2u;
const uint kParticleVolume = 3u;

// After them, the light of each of so many even heats, from none to the most, in nits: as a particle begins, and then as it
// ends (Geometry::ResolvedMaterial::heat).
const uint kParticleHeats = 4u;
const uint kParticleHeatSteps = 16u;

// Its texture slots: rg the way the surface faces, b the square root of how much it glows, or its heat where the
// material has heats, a how much it covers; and its colour.
const uint kParticleMaskTexture = 0u;
const uint kParticleColorTexture = 1u;

// The texels a side of a frame at the coarsest level it is read at: a block of BC7, which holds no neighbour's.
const float kLeastFrameTexels = 4.0f;

// A C++ file that wants the layout alone defines JETTISON_PARTICLE_SHEET_LAYOUT.
#ifndef JETTISON_PARTICLE_SHEET_LAYOUT

struct SheetFrames
{
	uint first;
	uint second;
	float share;
};

// The frames a particle shows so far through its life, or so old in seconds where they go round, from a start of its
// own, a share of a round.
SheetFrames SheetFramesAt(vec4 sheet, float life, float age, float start)
{
	uint count = uint(sheet.z);
	bool round = sheet.w > 0.0f;
	float at = round ? fract(start + age * sheet.w) * sheet.z : clamp(life, 0.0f, 1.0f) * (sheet.z - 1.0f);
	SheetFrames frames;
	frames.first = min(uint(at), count - 1u);
	frames.second = round ? (frames.first + 1u) % count : min(frames.first + 1u, count - 1u);
	frames.share = clamp(at - float(frames.first), 0.0f, 1.0f);
	return frames;
}

// The level a frame of so many texels a side is read at, where a pixel is so much of it across, and no finer than the
// one given while finer ones fade in.
float SheetLevel(float frameTexels, float framesAPixel, float finest)
{
	float most = max(log2(frameTexels / kLeastFrameTexels), 0.0f);
	return clamp(max(log2(max(frameTexels * framesAPixel, 1.0f)), finest), 0.0f, most);
}

// Where in the sheet a place in a frame is, from 0 to 1 across it and down it: half a texel off the frame's edges, of
// the coarser of the two levels read.
vec2 SheetCoordinate(vec4 sheet, uint frame, vec2 within, vec2 frameTexels, float level)
{
	vec2 edge = min(0.5f * exp2(ceil(level)) / frameTexels, vec2(0.5f));
	uint across = uint(sheet.x);
	vec2 cell = vec2(float(frame % across), float(frame / across));
	return (cell + clamp(within, edge, vec2(1.0f) - edge)) / vec2(sheet.x, sheet.y);
}

#endif
#endif
