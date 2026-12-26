#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "motion.glsl"
#include "soft_shadows.glsl"
#include "glossy.glsl"
#include "glossy_history.glsl"

// Glossy reflections' third pass (docs/rendering.md, "Glossy reflections"): the frame's rays into the mean of those
// before them, the fewer of those where the tiles about say what is reflected has changed.
layout(set = 1, binding = 5) uniform sampler2D glossyTiles;

// post.parameters, x: the exposure, y: 1 where the last frame left a history.
#include "post_pass.glsl"

// What a ray of another lobe weighs, which is taken where there is nothing else; and the least that is of its own.
const float kStrayRay = 0.001;
const float kLeastFresh = 0.1;

layout(location = 0) out vec4 outLight;
layout(location = 1) out uint outSurface;

void main()
{
	int side = int(frame.glossy.z);
	ivec2 within = TurnOfRay(int(frame.glossy.x), side);
	ivec2 mine = ivec2(gl_FragCoord.xy);
	ivec2 pixel = min(mine * side + within, ivec2(frame.clusterTile.zw) - 1);
	outLight = vec4(0.0);
	outSurface = 0u;
	uvec2 marked = texelFetch(glossyPixels, pixel, 0).xy;
	if (marked.y == 0u)
		return;
	float depth = texelFetch(sceneDepth, pixel, 0).r;
	float lobe = PixelLobe(marked);
	vec3 normal = PixelNormal(marked);

	// The rays about, for one alone may pass by what the rest meet: how far they reach, and their light, the less of
	// it the less of a pixel the lobe is wide there.
	vec4 own = vec4(0.0);
	vec4 about = vec4(0.0);
	float reach = 0.0;
	for (int index = 0; index < 9; ++index)
	{
		ivec2 texel = mine + ivec2(index % 3, index / 3) - 1;
		ivec2 from = texel * side + within;
		if (any(lessThan(texel, ivec2(0))) || any(greaterThanEqual(from, ivec2(frame.clusterTile.zw))))
			continue;
		uvec2 ray = texelFetch(glossyRays, texel, 0).xy;
		if (ray.y == 0u)
			continue;
		uvec2 there = texelFetch(glossyPixels, from, 0).xy;
		float alike = max(AlikeLobes(lobe, normal, PixelLobe(there), PixelNormal(there)), kStrayRay);
		vec4 met = vec4(RayLight(ray.x, post.parameters.x), 1.0) * alike;
		if (texel == mine)
			own = met;
		else
			about += met;
		reach += alike / uintBitsToFloat(ray.y);
	}
	reach = own.a + about.a > 0.0 ? (own.a + about.a) / reach : 1.0;
	vec4 met = own + about * max(min(LobePixels(lobe, reach, frame.environment.y), 1.0), kStrayRay);
	vec3 light = met.rgb / max(met.a, 1e-9);

	GlossyHistory history = GlossyHistory(vec3(0.0), reach, 0.0, vec2(0.0));
	if (post.parameters.y != 0.0)
		history = LastGlossy(pixel, depth, marked, reach);

	// No brighter than a ray may be at this exposure, which is how the tiles' rays were told from it.
	history.light = BoundRay(history.light, post.parameters.x);

	// How far off that is, by the rays of the tiles about: one tile's are too few to tell what is behind by a little.
	vec2 tile = (vec2(pixel) + 0.5) / float(kGlossyTile);
	vec4 told = vec4(0.0);
	for (int index = 0; index < 4; ++index)
	{
		vec2 aside = (vec2(index & 1, index >> 1) - 0.5) * kGlossyTilesApart;
		told += 0.25 * textureLod(glossyTiles, (tile + aside) / vec2(textureSize(glossyTiles, 0)), 0.0);
	}
	float rays = GlossyTilesTold(tile, vec2(textureSize(glossyTiles, 0))) * told.w;
	told /= max(told.w, 1e-6);

	float age = floor(
	    min(min(history.age, kStillGlossyFrames - 1.0),
	        GlossyWorth(told.x, max(sqrt(told.y), kLeastGlossySpread * told.z), rays)));

	// Where no ray of its own lobe's was traced near it this frame, the history stands.
	float taken = met.a >= kLeastFresh || age == 0.0 ? 1.0 : 0.0;
	outLight = mix(
	    vec4(history.light, 1.0 / history.reach), vec4(light, 1.0 / reach), taken / (age + taken));
	outSurface = PackGlossySurface(
	    age + taken, ViewDepthOfReversed(depth, frame.clusterDepth.x), lobe, normal);
}
