// GPU particles (docs/rendering-effects.md, "Particles"): what a particle is in the pool, what its
// emitter tells the GPU each frame, and how one is born and moves. particles.comp steps every slot of
// an emitter once a frame, particles_sort.comp puts a smoky emitter's slots in order, and
// particle.vert draws them in the transparent pass.
//
// A particle lives in its emitter's frame (Scene::ParticleEmitterComponent), the entity it is at rest
// in, in metres along that entity's axes and without its scale: a station's exhaust stays where it
// was left as the station moves, and a nozzle's glow keeps to its nozzle. Positions are small numbers
// there, so they keep their millimetres as a float wherever the frame is in the system.
//
// Written in the subset of GLSL that GLM also compiles: render/Particles.h runs this source as C++,
// which the render suite checks.

#ifndef JETTISON_PARTICLES_GLSL
#define JETTISON_PARTICLES_GLSL

#include "constants.glsl"

// A slot of the pool, std430: Render::GpuParticle (render/FrameData.h).
struct Particle
{
	// xyz: where it is in its frame, in metres; w: its age, in seconds, below 0 by as much once it lies
	// where it landed (particle_landing.glsl).
	vec4 positionAge;
	// xyz: its velocity in its frame, in metres a second; w: its lifetime, 0 for a slot holding none.
	vec4 velocityLifetime;
};

// A particle stepped, and xyz: where it came down on a surface on its way, in its frame, w: 1 if it did, 0 if not.
struct Landing
{
	Particle particle;
	vec4 met;
};

// The most points a particle's look goes through (Scene::kMostParticlePoints).
const uint kMostParticlePoints = 6u;

// How a particle looks so far through its life.
struct ParticlePoint
{
	// rgb: linear colour, a: intensity.
	vec4 color;
	// x: how far through its life, from 0 to 1; y: the diameter; z: the opacity.
	vec4 look;
};

// One emitter this frame, std430: Render::GpuEmitter, which Render::ParticlePool fills.
struct Emitter
{
	// The frame the particles are at rest in, to render space: a turn and a move, no scale.
	mat4 frameToRender;
	// xyz: the emitter now, in the frame; w: the radius of the sphere particles are born within.
	vec4 origin;
	// xyz: the emitter at the last frame, in the frame; w: the seconds since it.
	vec4 previous;
	// xyz: the way particles are sent, unit length, in the frame; w: the cosine of the cone's
	// half-angle.
	vec4 axis;
	// x: speed at birth, y: the share it is slowed by at random, z: drag a second, w: lifetime.
	vec4 motion;
	// xyz: the emitter's own velocity in the frame, which each particle is born with as well; w: the
	// share a lifetime is shortened by at random.
	vec4 inherited;
	// x, y: the diameter at birth and at death; z: the stretch in seconds; w: the opacity, the most of its
	// points' where it has them.
	vec4 shape;
	// rgb: linear colour, a: intensity, at birth and at death.
	vec4 colorStart;
	vec4 colorEnd;
	// rgb: the albedo, a: 1 when it is lit.
	vec4 albedo;
	// x: 1 when its slots are drawn in the order particles_sort.comp puts them in, y: the metres over
	// which a particle fades where it nears a surface behind it, 0 for none; z: 1 where they are
	// passing (Render::GpuEmitter); w: what one does where it meets a surface, kLandingPasses and those
	// after it.
	vec4 layering;
	// xyz: what pulls on its particles, in metres a second squared, in the frame; w: how long before now
	// its last birth this frame was, in seconds.
	vec4 pull;
	// x: its first slot in the pool, y: its slots, z: the slot of its first birth this frame, as an
	// index into its own, w: the births this frame.
	uvec4 slots;
	// x: the serial number of its first birth this frame, y: its seed, z: 1 when its slots are to be
	// emptied before anything is born in them, which a new emitter's are, w: the bits of the float
	// seconds a slot no birth reaches is stepped by, the frame's, where previous.w is the births'.
	uvec4 spawn;
	// x: how many points its particles' look goes through, 0 for the two ends above; y: where its picture's
	// material is in the frame's (material_block.glsl); z: not 0 when it has one; w: 1 when its light is worked out at
	// each pixel, or a volume gone through at each (Render::IRenderer::SetFineSmoke), and of a ribbon when it has a material.
	uvec4 picture;
	// x: the share of the wind that reaches its particles; y: how far a picture's top is carried over its foot by a
	// metre a second of it, as a share of its height.
	vec4 wind;
	ParticlePoint points[kMostParticlePoints];
	// x: the first of the frame's fields that reach its particles (fields.glsl), y: how many do; z: one more than which
	// of the frame's emitters its own leave particles in, 0 for none; w: where they do, kLeavesLanding or kLeavesDeath.
	uvec4 pushed;
	// Of a ribbon (ribbon.glsl), x: the most seconds between two it joins, y: those its picture covers, z: how much of a picture
	// has gone by at the emitter, w: 1 where it reaches to the emitter. Of debris, x: how far over what it lies on its middle
	// is, as a share of how far it is across.
	vec4 form;
};

// The workgroup particles.comp steps an emitter's slots in.
const uint kParticleGroupSize = 64u;

// The workgroup particles_sort.comp sorts in, and the run of an emitter's slots one sorts in shared
// memory, two an invocation.
const uint kParticleSortGroupSize = 256u;
const uint kParticleSortBlock = 2u * kParticleSortGroupSize;

// What a dispatch of particles_sort.comp does (Render::ParticleSortKind): every run of
// kParticleSortBlock slots sorted whole, its keys read from the pool; one step of a merge whose
// pairs are in different runs; or the steps of a merge whose pairs are within a run.
const uint kParticleSortBlocks = 0u;
const uint kParticleSortAcross = 1u;
const uint kParticleSortWithin = 2u;

// What a particle does where it meets a surface (Scene::ParticleLanding, particle_landing.glsl).
const uint kLandingPasses = 0u;
const uint kLandingDies = 1u;
const uint kLandingBounces = 2u;
const uint kLandingSlides = 3u;
const uint kLandingSticks = 4u;

// Where a particle leaves another (Scene::ParticleLeaving, particle_pushed.glsl).
const uint kLeavesLanding = 0u;
const uint kLeavesDeath = 1u;

// What picture.z is of an emitter whose particles are models (Render::DebrisChips).
const uint kParticleDebris = 4u;

// The key of a slot holding none: past any live particle's, so the empty slots come last.
const float kParticleNoneKey = 3.0e38f;

// What the seed is mixed with for the draws a particle's picture takes: where its frames start, how it is turned and
// how it goes on turning. An arbitrary constant.
const uint kPictureSeed = 0x50c7u;
const uint kPictureStart = 0u;
const uint kPictureTurn = 1u;
const uint kPictureSpin = 2u;
const uint kPictureMirror = 3u;
const uint kPictureHeat = 4u;

// PCG's output permutation of an LCG step (Jarzynski and Olano, "Hash Functions for GPU Rendering",
// 2020): a well mixed 32 bits from 32.
uint ParticleHash(uint value)
{
	uint state = value * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

// A number from 0 to 1, below 1, for one of a particle's draws: its emitter's seed, its serial number
// and which draw it is.
float ParticleRandom(uint seed, uint serial, uint draw)
{
	uint hashed = ParticleHash(seed ^ ParticleHash(serial * 8u + draw));
	return float(hashed >> 8u) * 5.9604645e-8f;
}

// Which of this frame's births a slot of the emitter's takes, counting from the slot the first takes
// round its ring; the births or more for a slot with none.
uint BirthOf(uint slot, uint first, uint capacity)
{
	return (slot + capacity - first) % capacity;
}

// A unit vector within the cone about an axis whose half-angle has the cosine given, spread evenly
// over its cap, from two random numbers.
vec3 ConeDirection(vec3 axis, float cosHalfAngle, float u, float v)
{
	float cosTheta = 1.0f - u * (1.0f - cosHalfAngle);
	float sinTheta = sqrt(max(1.0f - cosTheta * cosTheta, 0.0f));
	float phi = kTwoPi * v;
	// Any two directions square to the axis and to each other.
	vec3 helper = abs(axis.z) < 0.9f ? vec3(0.0f, 0.0f, 1.0f) : vec3(1.0f, 0.0f, 0.0f);
	vec3 tangent = normalize(cross(helper, axis));
	vec3 bitangent = cross(axis, tangent);
	return axis * cosTheta + (tangent * cos(phi) + bitangent * sin(phi)) * sinTheta;
}

// A point within a sphere of radius one, spread evenly through it, from three random numbers.
vec3 InUnitSphere(float u, float v, float w)
{
	float z = 1.0f - 2.0f * u;
	float ring = sqrt(max(1.0f - z * z, 0.0f));
	float phi = kTwoPi * v;
	return vec3(ring * cos(phi), ring * sin(phi), z) * pow(w, 0.33333333f);
}

// The pull on an emitter's particles where the wind blows so along render space's x and z (wind.glsl). Drag towards it
// is drag towards rest and a pull of as much along it, so the path stays closed and the same however a wind that
// holds is cut into frames; a gust's change is taken at each frame's moment.
vec3 BlownPull(Emitter emitter, vec2 wind)
{
	vec3 blown = transpose(mat3(emitter.frameToRender)) * vec3(wind.x, 0.0f, wind.y);
	return vec3(emitter.pull) + blown * (emitter.wind.x * emitter.motion.z);
}

// Below this many of drag's own seconds, what a pull adds is taken by its series: the difference it is
// otherwise would lose its digits as a float.
const float kLittleDrag = 0.01f;

// A particle moved on by some seconds under drag and a pull: its speed falls as e^(-drag t) to the one
// the pull holds against the drag, and it goes the integral of that, so the path is the same however the
// seconds are cut into frames. One that reaches its lifetime is gone.
Particle StepParticle(Particle particle, float seconds, float drag, vec3 pull)
{
	vec3 velocity = vec3(particle.velocityLifetime);
	float decay = exp(-drag * seconds);
	float travelled = drag > 0.0f ? (1.0f - decay) / drag : seconds;
	float dragged = drag * seconds;
	float fallen = dragged > kLittleDrag ? (seconds - travelled) / drag
	                                     : seconds * seconds * (0.5f - dragged / 6.0f);
	Particle moved;
	moved.positionAge = vec4(
	    vec3(particle.positionAge) + velocity * travelled + pull * fallen,
	    particle.positionAge.w + seconds);
	moved.velocityLifetime =
	    vec4(velocity * decay + pull * travelled, particle.velocityLifetime.w);
	if (moved.positionAge.w >= moved.velocityLifetime.w)
		moved.velocityLifetime.w = 0.0f;
	return moved;
}

// The births of a frame are spread through the seconds since the last, the last at the end of them: how far
// through them one is, and how long ago that was.
float BirthShare(uint birth, uint births)
{
	return float(birth + 1u) / float(births);
}

float BirthAge(Emitter emitter, uint birth, uint births)
{
	return emitter.pull.w + (1.0f - BirthShare(birth, births)) * emitter.previous.w;
}

// The serial number of what an emitter's slot holds, or is born into it this frame: the births go round the ring in
// their order, so a slot this frame's do not reach was last taken a lap ago.
uint SerialOf(Emitter emitter, uint slot)
{
	uint birth = BirthOf(slot, emitter.slots.z, emitter.slots.y);
	return emitter.spawn.x + birth - (birth < emitter.slots.w ? 0u : emitter.slots.y);
}

// One of this frame's as it is born: the serial number counts every particle the emitter has made, so
// each has its own draws. It is born where the emitter was then.
Particle BornParticle(Emitter emitter, uint serial, uint birth, uint births)
{
	uint seed = emitter.spawn.y;
	float share = BirthShare(birth, births);
	vec3 at = mix(vec3(emitter.previous), vec3(emitter.origin), share) +
	          InUnitSphere(
	              ParticleRandom(seed, serial, 0u), ParticleRandom(seed, serial, 1u),
	              ParticleRandom(seed, serial, 2u)) *
	              emitter.origin.w;
	vec3 direction = ConeDirection(
	    vec3(emitter.axis), emitter.axis.w, ParticleRandom(seed, serial, 3u),
	    ParticleRandom(seed, serial, 4u));
	float speed = emitter.motion.x * (1.0f - emitter.motion.y * ParticleRandom(seed, serial, 5u));
	float lifetime =
	    emitter.motion.w * (1.0f - emitter.inherited.w * ParticleRandom(seed, serial, 6u));
	Particle born;
	born.positionAge = vec4(at, 0.0f);
	born.velocityLifetime =
	    vec4(direction * speed + vec3(emitter.inherited), max(lifetime, 1.0e-4f));
	return born;
}

// One of this frame's births, moved on since, so a moving emitter leaves an even trail rather than a clump a frame.
Particle SpawnParticle(Emitter emitter, uint serial, uint birth, uint births)
{
	return StepParticle(
	    BornParticle(emitter, serial, birth, births), BirthAge(emitter, birth, births), emitter.motion.z,
	    vec3(emitter.pull));
}

// A particle's key in its emitter's order: its depth in view space, which is negative ahead and most
// negative furthest, so the ascending order draws the furthest first. The quads face the view plane
// (particle.vert), so two drawn in this order cover each other as they stand.
float ParticleSortKey(Particle particle, Emitter emitter, mat4 view)
{
	if (particle.velocityLifetime.w <= 0.0f)
		return kParticleNoneKey;
	vec4 at = view * (emitter.frameToRender * vec4(vec3(particle.positionAge), 1.0f));
	return at.z;
}

// Whether a sorted element, x its key's bits and y its slot, goes before another: by key, then by
// slot, so equal depths are put in one order every run.
bool ParticleSortsBefore(uvec2 element, uvec2 other)
{
	float key = uintBitsToFloat(element.x);
	float otherKey = uintBitsToFloat(other.x);
	return key < otherKey || (key == otherKey && element.y < other.y);
}

// The sort is a bitonic merge sort (Batcher, 1968) in the form whose every pair is put in ascending
// order: the first step of a merge of width w pairs each element with its mirror in its run of w, and
// the steps after it each element with the one a stride on. An emitter's slots short of a power of
// two are taken as past the last, where no pair moves them, so a pair whose second is past the
// emitter's slots is left alone and nothing is padded.
//
// The first of a step's pairs, numbered from 0: the pair's number with a 0 put in at its stride's bit.
uint ParticleSortFirst(uint pair, uint stride)
{
	return (pair / stride) * 2u * stride + pair % stride;
}

// The second of the pair whose first is given, in a merge of a width and a step of a stride.
uint ParticleSortPartner(uint first, uint width, uint stride)
{
	return 2u * stride == width ? first ^ (width - 1u) : first + stride;
}

// The share of a particle drawn where it nears the surface behind it, by the metres between them:
// none at the surface, all of it its softness away, so smoke meets a floor as a haze rather than a
// seam (Lorach, "Soft Particles", 2007). All of it for a softness of 0.
float ParticleSoftFade(float behind, float softness)
{
	return softness > 0.0f ? clamp(behind / softness, 0.0f, 1.0f) : 1.0f;
}

// The share of a picture drawn as the camera nears its middle, by the depth between them: all of it its own radius
// off, and none at it, so smoke is flown into without a plane of it cut by the view.
float ParticleNearFade(float depth, float radius)
{
	return clamp(depth / max(radius, 1.0e-6f), 0.0f, 1.0f);
}

// How far through its life a particle is, from 0 to 1.
float ParticleLife(Particle particle)
{
	return clamp(abs(particle.positionAge.w) / max(particle.velocityLifetime.w, 1.0e-6f), 0.0f, 1.0f);
}

// How a particle whose emitter has points looks so far through its life: as the last it has passed and the next,
// mixed, and as the first and the last before and after them all.
ParticlePoint ParticleLookAt(Emitter emitter, float life)
{
	ParticlePoint at = emitter.points[0];
	for (uint next = 1u; next < kMostParticlePoints; ++next)
	{
		if (next >= emitter.picture.x || life <= emitter.points[next - 1u].look.x)
			break;
		vec4 from = emitter.points[next - 1u].look;
		vec4 to = emitter.points[next].look;
		float share = clamp((life - from.x) / (to.x - from.x), 0.0f, 1.0f);
		at.color = mix(emitter.points[next - 1u].color, emitter.points[next].color, share);
		at.look = mix(from, to, share);
	}
	return at;
}

// How far across a particle is so far through its life.
float ParticleDiameter(Emitter emitter, float life)
{
	return emitter.picture.x != 0u ? ParticleLookAt(emitter, life).look.y
	                               : mix(emitter.shape.x, emitter.shape.y, life);
}

#endif
