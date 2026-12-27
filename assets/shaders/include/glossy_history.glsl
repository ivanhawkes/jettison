// What the glossy reflections' passes read of this frame's rays and of the frames before (glossy_change.frag,
// glossy_history.frag). A program that includes this includes frame.glsl, motion.glsl, soft_shadows.glsl and
// glossy.glsl first, and asks for the history only in a frame before which the last left one.

#ifndef JETTISON_GLOSSY_HISTORY_GLSL
#define JETTISON_GLOSSY_HISTORY_GLSL

layout(set = 1, binding = 0) uniform sampler2D sceneDepth;
layout(set = 1, binding = 1) uniform sampler2D sceneMotion;

// What the opaque pass left of each pixel (PackGlossyPixel), and the frame's rays (glossy_rays.frag).
layout(set = 1, binding = 2) uniform usampler2D glossyPixels;
layout(set = 1, binding = 6) uniform usampler2D glossyRays;

// The history: its mean light, and in the alpha the mean of one over its rays' reach (kLeastReachShare); and what each
// texel is of (PackGlossySurface).
layout(set = 1, binding = 3) uniform sampler2D lastLight;
layout(set = 1, binding = 4) uniform usampler2D lastSurfaces;

struct GlossyHistory
{
	vec3 light;
	float reach;
	// How many frames are in it; none where there is no history of the surface and its lobe.
	float age;
	// How far it moved on the screen, in pixels.
	vec2 motion;
};

// How far apart two pixels' reflections may be, as a share, and still be of one lobe (AlikeLobes).
const float kLeastAlike = 0.25;

vec3 RayLight(uint light)
{
	return BoundRay(UnpackLight(light));
}

// How much a surface's reversed depth changes from a pixel to the next, across and down, on the side it changes less: a
// plane's is a plane on the screen.
vec2 DepthGradient(ivec2 pixel, float depth)
{
	ivec2 last = ivec2(frame.clusterTile.zw) - 1;
	float left = depth - texelFetch(sceneDepth, max(pixel - ivec2(1, 0), ivec2(0)), 0).r;
	float right = texelFetch(sceneDepth, min(pixel + ivec2(1, 0), last), 0).r - depth;
	float above = depth - texelFetch(sceneDepth, max(pixel - ivec2(0, 1), ivec2(0)), 0).r;
	float below = texelFetch(sceneDepth, min(pixel + ivec2(0, 1), last), 0).r - depth;
	return vec2(abs(left) < abs(right) ? left : right, abs(above) < abs(below) ? above : below);
}

// The history of what a pixel's surface reflects, given what the opaque pass left of it and how far its rays reach on
// the mean: where the reflection stood last frame, and where that is another surface or another lobe, where the surface
// did.
GlossyHistory LastGlossy(ivec2 pixel, float depth, uvec2 marked, float reach)
{
	// As far as anything is, for one over its reach is blended, whatever it weighs.
	GlossyHistory none = GlossyHistory(vec3(0.0), 1.0, 0.0, vec2(0.0));
	vec4 own = texelFetch(sceneMotion, pixel, 0);
	if (own.w <= 0.0)
		return none;
	ivec2 size = ivec2(frame.clusterTile.zw);
	int side = int(frame.glossy.z);
	vec2 scale = vec2(frame.projection[0][0], frame.projection[1][1]);
	vec2 place = vec2(pixel) + 0.5 - jitter.xy;
	float viewDepth = ViewDepthOfReversed(depth, frame.clusterDepth.x);
	float lobe = PixelLobe(marked);
	vec3 normal = PixelNormal(marked);
	float behind = ReachBehind(reach, length(ViewPointAtDepth(place, vec2(size), scale, viewDepth))) *
	               FollowedShare(lobe);
	vec4 mirrored = MirroredMotionOf(
	    place, depth, own, behind, vec2(size), scale, frame.clusterDepth.x, transpose(mat3(frame.view)),
	    lastViewProjection);
	vec2 gradient = DepthGradient(pixel, depth);
	float slope = (abs(gradient.x) + abs(gradient.y)) / depth * float(side);
	ivec2 texels = (size + side - 1) / side;
	for (int attempt = mirrored.w > 0.0 ? 0 : 1; attempt < 2; ++attempt)
	{
		vec2 motion = attempt == 0 ? mirrored.xy : own.xy;
		vec2 at = (vec2(pixel) + 0.5 - motion) / float(side);
		ivec2 texel = ivec2(floor(at));
		if (any(lessThan(texel, ivec2(0))) || any(greaterThanEqual(texel, texels)))
			continue;

		// What the surface's own plane has there.
		float there = max(depth + dot(gradient, own.xy - motion), 0.1 * depth);
		float lastDepth = ViewDepthOfReversed(there, frame.clusterDepth.x) * own.z;
		GlossyHistory sum = GlossyHistory(vec3(0.0), 0.0, 0.0, vec2(0.0));
		float weights = 0.0;

		// A still surface's texel is its own history, read whole: between texels it would blur a little each frame. Where
		// that is another surface's, whose pixel the texel's last ray was from, it is those about, as where it moved.
		for (int about = motion == vec2(0.0) ? 0 : 1; about < 2 && weights == 0.0; ++about)
		{
			ivec2 first = about == 0 ? texel : ivec2(floor(at - 0.5));
			for (int index = 0; index < (about == 0 ? 1 : 4); ++index)
			{
				ivec2 tap = first + ivec2(index & 1, index >> 1);
				vec2 share = max(1.0 - abs(vec2(tap) + 0.5 - at), 0.0);
				float weight = about == 0 ? 1.0 : share.x * share.y;
				if (weight <= 0.0 || any(lessThan(tap, ivec2(0))) || any(greaterThanEqual(tap, texels)))
					continue;
				uint surface = texelFetch(lastSurfaces, tap, 0).x;
				if (surface == 0u || !SameSurface(lastDepth, SurfaceDepth(surface), slope) ||
				    AlikeLobes(lobe, normal, SurfaceLobe(surface), SurfaceNormal(surface)) < kLeastAlike)
					continue;
				vec4 light = texelFetch(lastLight, tap, 0);
				sum.light += light.rgb * weight;
				sum.reach += light.a * weight;
				sum.age += SurfaceAge(surface) * weight;
				weights += weight;
			}
		}
		if (weights > 0.0)
		{
			// At this frame's exposure, not the last's.
			sum.light = sum.light / weights * exposure.change;
			sum.reach = weights / sum.reach;
			sum.age = min(sum.age / weights, MostGlossyFrames(lobe, motion));
			sum.motion = motion;
			return sum;
		}
	}
	return none;
}

#endif
