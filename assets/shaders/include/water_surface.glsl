// The water's surface as its fragment programs have it (docs/rendering.md, "Water"), seen from over it (water.frag) and from
// beneath (water_beneath.frag): the material's parameters, and how steep the waves and the swell make it at a pixel. Needs
// frame.glsl, material.glsl and water.glsl, and mesh.vert built with WATER before it.

#ifndef JETTISON_WATER_SURFACE_GLSL
#define JETTISON_WATER_SURFACE_GLSL

// The parameters' places in water.program.yaml.
const uint kWaves = 0u;
const uint kSurface = 1u;
const uint kVolume = 2u;
const uint kDeep = 3u;
const uint kShore = 4u;
const uint kReflectionRoughness = 5u;
const uint kSwell = 6u;

// Whether it has a swell, its program's one variant (Geometry::ProgramVariant).
layout(constant_id = 0) const uint kVariants = 0u;

// The least the longest wave may be, in metres.
const float kLeastWave = 0.01;

// How many of the breaths of wind that ruffle the water go across a gust: a whole number, or they would jump as the wind's
// field comes round. And how weak one is where the water is as calm as it gets, the strongest being as far from the whole.
const float kBreathsAcross = 3.0;
const float kStillBreath = 0.2;

// How much of the way from one pixel shaded to the next a pixel of the frame is, and how many of those are on a side of the square whose rays share
// out the finer waves' slopes, which what they meet is averaged over.
#if defined(TRACED_ALONE) || defined(TRACES_HALF)
const float kOfPixels = 0.5;
const int kScatterSide = 4;
#else
const float kOfPixels = 1.0;
const int kScatterSide = 2;
#endif

layout(set = 0, binding = 53) uniform sampler2DArray waterTiles;

layout(location = 2) in vec3 fragNormal;
layout(location = 3) in vec3 fragRenderPosition;
layout(location = 4) in vec3 fragWaterPlace;
layout(location = 5) in vec3 fragSwell;
layout(location = 16) flat in vec4 fragSwellRounds[4];

// The waves that the material has here: rougher where a breath of wind is and calmer between, as cat's paws are. Rough alike
// all over, its crests made an even pattern.
vec4 WavesHere()
{
	vec4 waves = MaterialParameter(kWaves);
	float breath = GustAt(kBreathsAcross * fragRenderPosition.xz, kBreathsAcross * frame.wind.moment);
	float breeze = MaterialParameter(kSurface).y;
	waves.y *= mix(1.0 - breeze, 1.0 + breeze, smoothstep(kStillBreath, 1.0 - kStillBreath, breath));
	return waves;
}

// xy: how steep the waves make the surface along x and z at a place on it, the mean over so many pixels, z: the mean square
// slope of the waves that loses. By the material's waves.
vec3 WavesBy(float pixels, vec4 waves)
{
	vec2 place = fragWaterPlace.xz;
	vec2 across = pixels * kOfPixels * dFdx(place);
	vec2 down = pixels * kOfPixels * dFdy(place);
	vec3 sum = vec3(0.0);
	for (uint tile = 0u; tile < kWaterTiles; ++tile)
	{
		vec2 tileWay = WaterTileWay(tile, radians(waves.z));
		float size = kWaterTileSizes[tile] * max(waves.x, kLeastWave);
		vec3 read = textureGrad(
		    waterTiles, vec3(WaterIntoTile(tileWay, place) / size, waves.w * float(kWaterTiles) + float(tile)),
		    WaterIntoTile(tileWay, across) / size, WaterIntoTile(tileWay, down) / size).xyz;
		sum += vec3(WaterOutOfTile(tileWay, read.xy), max(read.z - dot(read.xy, read.xy), 0.0));
	}
	return sum * vec3(waves.yy, waves.y * waves.y);
}

// The same of the swell under them, which the vertices have the slope of where they are near enough to draw all of it.
vec3 SwellBy(float pixels)
{
	vec4 swell = MaterialParameter(kSwell);
	float longest = SwellLongest(swell);
	float cell = fragSwell.z / longest;
	vec3 sum = vec3(0.0);
	if (cell > kSwellWhole)
	{
		vec2 way = SwellWay(swell);
		vec2 along = WaterIntoTile(way, fragWaterPlace.xz) / longest;
		vec2 across = pixels * kOfPixels * dFdx(along);
		vec2 down = pixels * kOfPixels * dFdy(along);
		for (uint four = 0u; four < kSwellFours; ++four)
			sum += SwellLeft(four, fragSwellRounds[four], along, across, down, cell);
		sum = vec3(-WaterOutOfTile(way, sum.xy), sum.z);
	}
	float steep = swell.x / longest;
	return vec3(fragSwell.xy, 0.0) + sum * vec3(steep, steep, steep * steep);
}

#endif
