#version 460
#extension GL_GOOGLE_include_directive : require

// A particle that is a volume (docs/rendering-effects.md, "Flames with depth"), as particle.vert has a flat one: one
// instance a slot, a rectangle over the box it stands in on the screen, as near as the box's nearest corner.
// particle_volume.frag goes through it.

#include "draw.glsl"
#include "frame.glsl"
#include "hazed.glsl"
#include "particles.glsl"
#define HITS_ALONE
#include "material_block.glsl"
#include "particle_sheet.glsl"
#include "particle_volume.glsl"

layout(std430, set = 0, binding = 13) readonly buffer ParticlePool
{
	Particle particles[];
};

layout(std430, set = 0, binding = 14) readonly buffer EmitterList
{
	Emitter emitters[];
};

// y: a slot, in its emitter's order.
layout(std430, set = 0, binding = 21) readonly buffer ParticleOrder
{
	uvec2 order[];
};

// The ray through the fragment, in the box's own measure, from 0 to 1 each way across it, and in metres, both for one
// of view depth.
layout(location = 0) out vec3 fragWay;
layout(location = 1) out vec3 fragRay;
// Where the camera is in the box's measure.
layout(location = 2) flat out vec3 fragFrom;
// rgb: the light it adds, a: its opacity.
layout(location = 3) flat out vec4 fragColor;
layout(location = 4) flat out float fragWidth;
// The frames it shows, and how much of the second.
layout(location = 5) flat out uvec2 fragFrames;
layout(location = 6) flat out float fragShare;
// The veil before it (hazed.glsl), taken once for the whole of it: the light it adds, and what it lets through.
layout(location = 7) flat out vec3 fragVeilLight;
layout(location = 8) flat out vec3 fragVeilThrough;

const vec2 kCorners[6] = vec2[6](
    vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 0.0), vec2(1.0, 1.0),
    vec2(0.0, 1.0));

// How far past the near plane the rectangle is where the box reaches it, of its depth.
const float kPastNear = 1.001;

void main()
{
	gl_Position = vec4(0.0, 0.0, -1.0, 1.0);
	fragWay = vec3(0.0);
	fragRay = vec3(0.0);
	fragFrom = vec3(0.0);
	fragColor = vec4(0.0);
	fragWidth = 0.0;
	fragFrames = uvec2(0u);
	fragShare = 0.0;
	fragVeilLight = vec3(0.0);
	fragVeilThrough = vec3(1.0);

	Emitter emitter = emitters[draw.materialOffset];
	uint slot = emitter.layering.x != 0.0 ? order[gl_InstanceIndex].y : uint(gl_InstanceIndex);
	Particle particle = particles[slot];
	float life = ParticleLife(particle);
	float width = mix(emitter.shape.x, emitter.shape.y, life);
	vec4 color = mix(emitter.colorStart, emitter.colorEnd, life);
	float opacity = emitter.shape.w;
	if (emitter.picture.x != 0u)
	{
		ParticlePoint look = ParticleLookAt(emitter, life);
		width = look.look.y;
		color = look.color;
		opacity = look.look.z;
	}
	if (particle.velocityLifetime.w <= 0.0 || width <= 0.0 || (opacity <= 0.0 && color.a <= 0.0))
		return;

	uint material = emitter.picture.y;
	mat3 axes = mat3(emitter.frameToRender) * VolumeAxes(emitter.axis.xyz);
	vec3 sides = width * vec3(1.0, MaterialParameterOf(material, kParticleVolume).z, 1.0);
	vec3 centre = (emitter.frameToRender * vec4(particle.positionAge.xyz, 1.0)).xyz;
	if (kHazed)
	{
		Veil veil = VeilTo(centre);
		fragVeilLight = veil.light;
		fragVeilThrough = veil.through;
	}
	float nearPlane = frame.clusterDepth.x * kPastNear;
	vec2 least = vec2(1.0);
	vec2 most = vec2(-1.0);
	float nearest = 1.0e30;
	for (uint corner = 0u; corner < 8u; ++corner)
	{
		vec3 beside = vec3(corner & 1u, (corner >> 1u) & 1u, corner >> 2u) - 0.5;
		vec4 clip = frame.projection * vec4(mat3(frame.view) * (centre + axes * (beside * sides)), 1.0);
		nearest = min(nearest, clip.w);
		vec2 at = clip.xy / max(clip.w, nearPlane);
		least = min(least, at);
		most = max(most, at);
	}
	// One that reaches behind the camera may be anywhere on the screen.
	bool about = nearest < nearPlane;
	nearest = max(nearest, nearPlane);
	vec2 at = about ? kCorners[gl_VertexIndex] * 2.0 - 1.0
	                : mix(max(least, vec2(-1.0)), min(most, vec2(1.0)), kCorners[gl_VertexIndex]);

	// The view ray at one of depth, from the projection's own terms: its third column is the frame's jitter.
	vec3 ray = vec3(
	    (at.x + frame.projection[2][0]) / frame.projection[0][0],
	    (at.y + frame.projection[2][1]) / frame.projection[1][1], -1.0);
	gl_Position = frame.projection * vec4(ray * nearest, 1.0);
	fragRay = transpose(mat3(frame.view)) * ray;
	fragWay = (transpose(axes) * fragRay) / sides;
	fragFrom = (transpose(axes) * -centre) / sides + 0.5;
	fragColor = vec4(color.rgb * color.a, opacity);
	fragWidth = width;
	SheetFrames frames = SheetFramesAt(
	    MaterialParameterOf(material, kParticleSheet), life, abs(particle.positionAge.w),
	    ParticleRandom(
	        emitter.spawn.y ^ kPictureSeed, SerialOf(emitter, slot - emitter.slots.x), kPictureStart));
	fragFrames = uvec2(frames.first, frames.second);
	fragShare = frames.share;
}
