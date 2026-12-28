// How a particle is stepped that a field reaches, and what one leaves in another emitter where it lands or goes out
// (docs/rendering-effects.md, "Fields" and "What a particle leaves"). An emitter with neither is stepped without this.
//
// Needs particles.glsl and fields.glsl, FieldOf(uint index): one of the frame's fields, and with LANDS
// particle_landing.glsl.
//
// Written in the subset of GLSL that GLM also compiles, as particles.glsl is, for the render suite.

#ifndef JETTISON_PARTICLE_PUSHED_GLSL
#define JETTISON_PARTICLE_PUSHED_GLSL

// The longest a field is taken to hold for, in seconds: a frame's, at twenty a second. What a warm emitter's first frame
// makes up for is stepped so, and the most steps are twenty seconds of it.
// shortcut: one that lives longer is stepped coarser in that one frame; more steps where that shows.
const float kPushedStep = 0.05f;
const uint kMostPushedSteps = 400u;

// A particle moved on by some seconds, each step in closed form with the fields as they are halfway along it, so
// that a whirl neither winds one in nor throws it out by how the frames fall.
Landing StepPushedParticle(Emitter emitter, Particle particle, float seconds, uint serial)
{
	uint steps = clamp(uint(ceil(seconds / kPushedStep)), 1u, kMostPushedSteps);
	float step = seconds / float(steps);
	float drag = emitter.motion.z;
	vec3 own = vec3(emitter.pull);
	Landing landing = Landing(particle, vec4(0.0f));
	for (uint taken = 0u; taken < steps; ++taken)
	{
		particle = landing.particle;
		if (particle.velocityLifetime.w <= 0.0f)
			break;
		vec3 halfway = vec3(particle.positionAge) + vec3(particle.velocityLifetime) * (0.5f * step);
		vec3 pull = own;
		for (uint field = 0u; field < emitter.pushed.y; ++field)
		{
			Push push = PushAt(FieldOf(emitter.pushed.x + field), halfway);
			pull = pull + push.pull + push.air * drag;
		}
		emitter.pull = vec4(pull, emitter.pull.w);
		vec4 met = landing.met;
#ifdef LANDS
		landing = StepLandingParticle(emitter, particle, step, serial);
#else
		landing.particle = StepParticle(particle, step, drag, pull);
#endif
		if (landing.met.w == 0.0f)
			landing.met = met;
	}
	return landing;
}

// Where one leaves another, xyz, in its emitter's frame; w: 0 where it does not.
vec4 LeavesAt(Emitter emitter, Landing landing)
{
	if (emitter.pushed.w == kLeavesLanding)
		return landing.met;
	return vec4(
	    vec3(landing.particle.positionAge), landing.particle.velocityLifetime.w <= 0.0f ? 1.0f : 0.0f);
}

const uint kNoSlot = 0xffffffffu;

// The slot of the other emitter's that one of an emitter's leaves its own in, each its own, so that none waits on
// another and the same is left every run; none where the other has fewer, which are shared out evenly.
uint LeftSlot(uint local, uint slots, uint leftSlots)
{
	uint scaled = local * leftSlots;
	return scaled % slots < leftSlots ? scaled / slots : kNoSlot;
}

// What is left in an emitter, at a place in render space: sent as its own are, and at rest.
Particle LeftParticle(Emitter left, uint serial, vec3 at)
{
	vec3 place = transpose(mat3(left.frameToRender)) * (at - vec3(left.frameToRender[3]));
	left.origin = vec4(place, left.origin.w);
	left.inherited = vec4(0.0f, 0.0f, 0.0f, left.inherited.w);
	return BornParticle(left, serial, 0u, 1u);
}

#endif
