#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "hazed.glsl"
#include "view.glsl"

// The haze over the opaque surfaces and the sky (docs/rendering.md, "Haze"), blended by BlendMode::Transmissive,
// with the frame's alpha left as it is.
layout(set = 1, binding = 0) uniform sampler2D sceneDepth;
layout(set = 1, binding = 1) uniform sampler2D objectIds;

layout(location = 0) in vec2 fragUv;
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outThrough;

// An object ID's part that is the draw's (Render::ObjectId).
const uint kObjectDraw = 0xffffu;

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	float depth = texelFetch(sceneDepth, pixel, 0).r;
	vec3 way = ViewDirection(fragUv);
	float distance = kHazeFarthest;
	if (depth > 0.0)
		distance = ViewDepthOfReversed(depth, frame.clusterDepth.x) / -(mat3(frame.view) * way).z;

	// Under water, not where the surface is drawn over all of it (water_beneath.frag).
	if (kWater && ThroughSurface(frame.underwater, way, distance))
		discard;
	Veil veil;
	if (depth <= 0.0)
		veil = VeilOfSky(vec3(0.0), way);
	else
	{
		float object = float(uint(texelFetch(objectIds, pixel, 0).r) & kObjectDraw);
		veil = VeilAlong(vec3(0.0), way, distance, object);
	}
	// What it leaves as it is, a planet and the sky about it say, is not blended, which is nearly all the pass costs.
	if (veil.through == vec3(1.0))
		discard;
	outColor = vec4(Exposed(veil.light), 0.0);
	outThrough = vec4(veil.through, 1.0);
}
