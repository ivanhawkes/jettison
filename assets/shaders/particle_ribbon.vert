#version 460
#extension GL_GOOGLE_include_directive : require

// A ribbon drawn (docs/rendering-effects.md, "Ribbons"): an instance a slot, the part of it from that particle to the one born
// after it, or from the last to the emitter while it goes on.

#include "draw.glsl"
#include "frame.glsl"
#include "hazed.glsl"
#include "particles.glsl"
#include "ribbon.glsl"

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

// x: from its left side, -1, to its right, 1; y: the pictures along it so far.
layout(location = 0) out vec2 fragAlong;
// rgb: the light it adds at its middle, a: the share of what is behind it it hides there.
layout(location = 1) out vec4 fragColor;
layout(location = 2) out vec3 fragRenderPosition;
// The veil before it (hazed.glsl).
layout(location = 3) out vec3 fragVeilLight;
layout(location = 4) out vec3 fragVeilThrough;

// A joint: where it is in render space, how old it is, and whether there is one.
struct Joint
{
	vec3 at;
	float age;
	float life;
	bool there;
};

// The joint so many births after the oldest slot of the ring; the one past the last is the emitter.
Joint JointAt(Emitter emitter, int birth)
{
	Joint joint = Joint(vec3(0.0), 0.0, 0.0, false);
	int slots = int(emitter.slots.y);
	if (birth == slots && emitter.form.w != 0.0)
		return Joint((emitter.frameToRender * vec4(emitter.origin.xyz, 1.0)).xyz, 0.0, 0.0, true);
	if (birth < 0 || birth >= slots)
		return joint;
	uint local = (emitter.slots.z + emitter.slots.w + uint(birth)) % emitter.slots.y;
	Particle particle = particles[emitter.slots.x + local];
	if (particle.velocityLifetime.w <= 0.0)
		return joint;
	return Joint(
	    (emitter.frameToRender * vec4(particle.positionAge.xyz, 1.0)).xyz, abs(particle.positionAge.w),
	    ParticleLife(particle), true);
}

// Two are one after the other unless the emitter was not sending between them.
bool Joined(Emitter emitter, Joint before, Joint after)
{
	return before.there && after.there && before.age - after.age <= emitter.form.x;
}

ParticlePoint LookOf(Emitter emitter, float life)
{
	if (emitter.picture.x != 0u)
		return ParticleLookAt(emitter, life);
	return ParticlePoint(
	    mix(emitter.colorStart, emitter.colorEnd, life),
	    vec4(life, mix(emitter.shape.x, emitter.shape.y, life), emitter.shape.w, 0.0));
}

void main()
{
	Emitter emitter = emitters[draw.materialOffset];
	uint slot = emitter.layering.x != 0.0 ? order[gl_InstanceIndex].y : uint(gl_InstanceIndex);
	uint next = (emitter.slots.z + emitter.slots.w) % emitter.slots.y;
	int birth = int((slot - emitter.slots.x + emitter.slots.y - next) % emitter.slots.y);
	Joint from = JointAt(emitter, birth);
	Joint to = JointAt(emitter, birth + 1);
	gl_Position = vec4(0.0, 0.0, -1.0, 1.0);
	fragAlong = vec2(0.0);
	fragColor = vec4(0.0);
	fragRenderPosition = vec3(0.0);
	fragVeilLight = vec3(0.0);
	fragVeilThrough = vec3(1.0);
	if (!Joined(emitter, from, to) || !RibbonShows(from.at, to.at))
		return;

	Joint before = JointAt(emitter, birth - 1);
	Joint after = JointAt(emitter, birth + 2);
	ParticlePoint fromLook = LookOf(emitter, from.life);
	ParticlePoint toLook = LookOf(emitter, to.life);
	RibbonSides fromSides = RibbonSidesAt(
	    Joined(emitter, before, from) ? RibbonBeyond(before.at, from.at, to.at) : from.at, from.at, to.at, 0.5 * fromLook.look.y);
	RibbonSides toSides = RibbonSidesAt(
	    from.at, to.at, Joined(emitter, to, after) ? RibbonBeyond(after.at, to.at, from.at) : to.at, 0.5 * toLook.look.y);

	// The first of its two triangles, and then the other, each by its corners: 0 and 1 the left and the right of the first
	// joint, 2 and 3 those of the second.
	const uint kCutRight[6] = uint[6](0u, 1u, 3u, 0u, 3u, 2u);
	const uint kCutLeft[6] = uint[6](0u, 1u, 2u, 1u, 3u, 2u);
	uint corner = RibbonCutLeft(fromSides, toSides) ? kCutLeft[gl_VertexIndex] : kCutRight[gl_VertexIndex];
	bool second = corner >= 2u;
	bool right = (corner & 1u) != 0u;
	Joint joint = second ? to : from;
	RibbonSides sides = second ? toSides : fromSides;
	ParticlePoint look = second ? toLook : fromLook;
	vec3 at = right ? sides.right : sides.left;
	vec3 viewAt = (frame.view * vec4(at, 1.0)).xyz;
	gl_Position = frame.projection * vec4(viewAt, 1.0);
	fragAlong = vec2(right ? 1.0 : -1.0, emitter.form.z - joint.age / emitter.form.y);
	fragColor = vec4(look.color.rgb * look.color.a, look.look.z) * ParticleNearFade(-viewAt.z, 0.5 * look.look.y);
	fragRenderPosition = at;
	if (kHazed)
	{
		Veil veil = VeilTo(joint.at);
		fragVeilLight = veil.light;
		fragVeilThrough = veil.through;
	}
}
