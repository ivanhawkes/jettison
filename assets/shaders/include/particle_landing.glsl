// What a particle does where it meets a surface (docs/rendering-effects.md, "Particles that land"): it
// passes through, as without this, dies there, bounces off, slides along it or sticks, by its emitter's own setting. The surfaces are those the
// camera sees this frame, by the prepass's depth and normals, so one that is off the screen or behind something meets
// nothing.
//
// Needs particles.glsl, and before it SurfaceAt(vec3 at): the plane of the surface seen in the pixel a point of
// render space is drawn in, xyz its normal and w what makes dot(xyz, p) + w a point p's height over it, or all 0 for none.
//
// Written in the subset of GLSL that GLM also compiles, as particles.glsl is, for the render suite.

#ifndef JETTISON_PARTICLE_LANDING_GLSL
#define JETTISON_PARTICLE_LANDING_GLSL

// How far off a surface's plane, in metres, is still on it: more than a pixel's depth and normal are out by, and
// less than the breadth of most of what a particle passes behind.
const float kLandingSlack = 0.02f;

// Of a particle's speed into a surface, the share it leaves it with, and the most of that share its own draw takes; of
// its speed along the surface, the share it keeps; and of its speed into it, the most it is thrown aside by. No draw
// of them adds to its speed, which the emitter's bounds rest on (Render::ParticlePool).
const float kBounceUp = 0.4f;
const float kBounceUpLost = 0.5f;
const float kBounceAlong = 0.65f;
const float kBounceScatter = 0.35f;

// The share of the life it had left that a particle keeps at each landing: it cools faster once it has touched something.
const float kLandedLife = 0.6f;

// The same of debris, which does not cool: a little, for the next landing's draws to be others.
const float kLandedDebrisLife = 0.98f;

// The hop, in seconds, too short to be seen as one: a particle that would make a shorter lies where it is.
const float kShortestHop = 0.05f;

// The share of its speed into a surface that one which slides loses of its speed along it: what holds it on a slope of
// less than some 22 degrees.
const float kSlideGrip = 0.4f;

// How far over a surface one was, in metres, that comes down on it: nearer, it was on it already.
const float kTouching = 0.001f;

// The surface seen where a point of an emitter's frame is, in that frame.
vec4 SurfaceInFrame(Emitter emitter, vec3 at)
{
	vec4 plane = SurfaceAt(vec3(emitter.frameToRender * vec4(at, 1.0f)));
	return vec4(
	    transpose(mat3(emitter.frameToRender)) * vec3(plane),
	    plane.w + dot(vec3(plane), vec3(emitter.frameToRender[3])));
}

// How far a particle's edge is over a surface.
float HeightOver(vec4 surface, Particle particle, Emitter emitter)
{
	float life = ParticleLife(particle);
	float radius = emitter.picture.z == kParticleDebris ? emitter.form.x * ParticleDiameter(emitter, life)
	                                                    : 0.5f * mix(emitter.shape.x, emitter.shape.y, life);
	return dot(vec3(surface), vec3(particle.positionAge)) + surface.w - radius;
}

// A particle put at a surface's height, however little it is over or under it.
Particle OnSurface(Particle particle, vec4 surface, float height)
{
	particle.positionAge = particle.positionAge - vec4(vec3(surface) * height, 0.0f);
	return particle;
}

// A particle that stays where it is until it goes out: its age below 0 says so. Debris keeps the way its surface faces in
// place of a velocity, to lie flat on it (Render::DebrisChips).
Particle LyingParticle(Emitter emitter, Particle particle, vec3 normal)
{
	particle.positionAge.w = -particle.positionAge.w;
	vec3 faces = emitter.picture.z == kParticleDebris ? normal : vec3(0.0f);
	particle.velocityLifetime = vec4(faces, particle.velocityLifetime.w);
	return particle;
}

// One that has met a surface sent along it, less what the surface holds back by how hard it is pressed: each frame's pull
// presses it anew, so it slows by the time it slides and not by the frames.
Particle SlidingParticle(Emitter emitter, Particle particle, vec3 normal)
{
	vec3 velocity = vec3(particle.velocityLifetime);
	float into = -dot(velocity, normal);
	vec3 along = velocity + normal * into;
	float speed = length(along);
	float kept = speed - kSlideGrip * into;
	if (kept <= 0.0f)
		return LyingParticle(emitter, particle, normal);
	particle.velocityLifetime = vec4(along * (kept / speed), particle.velocityLifetime.w);
	return particle;
}

// A particle that has met a surface sent off it. Its draws are by the life it has, which each landing shortens, so each
// scatters it another way, and the same one however the frames fell about it.
Particle BounceParticle(Emitter emitter, Particle particle, uint serial, vec3 normal)
{
	uint seed = emitter.spawn.y ^ floatBitsToUint(particle.velocityLifetime.w);
	vec3 velocity = vec3(particle.velocityLifetime);
	float into = -dot(velocity, normal);
	float up = into * kBounceUp * (1.0f - kBounceUpLost * ParticleRandom(seed, serial, 0u));
	vec3 aside = InUnitSphere(
	    ParticleRandom(seed, serial, 1u), ParticleRandom(seed, serial, 2u),
	    ParticleRandom(seed, serial, 3u));
	aside = aside - normal * dot(aside, normal);
	vec3 along = (velocity + normal * into) * kBounceAlong + aside * (into * kBounceScatter);

	// Its age and its lifetime both, so its colour goes on from where it was.
	float kept = emitter.picture.z == kParticleDebris ? kLandedDebrisLife : kLandedLife;
	particle.positionAge.w *= kept;
	float lifetime = particle.velocityLifetime.w * kept;

	particle.velocityLifetime = vec4(along + normal * up, lifetime);

	// One that what pulls on it would have back at once lies there.
	if (2.0f * up < -dot(vec3(emitter.pull), normal) * kShortestHop)
		return LyingParticle(emitter, particle, normal);
	return particle;
}

// StepParticle, but for what the particle meets on its way. It has met the surface seen where it ends up only if it
// was in front of that surface's plane and is now behind it, which one behind a pillar never was; and only if what is
// seen where it crossed the plane is that far off too, which past a table's edge it is not.
//
// shortcut: it meets one surface a frame, and one hidden by something nearer the camera not at all; a ray for each, where
// a view needs those (J145c).
Landing StepLandingParticle(Emitter emitter, Particle particle, float seconds, uint serial)
{
	float drag = emitter.motion.z;
	vec3 pull = vec3(emitter.pull);
	if (particle.positionAge.w < 0.0f)
	{
		particle.positionAge.w -= seconds;
		if (-particle.positionAge.w >= particle.velocityLifetime.w)
			particle.velocityLifetime.w = 0.0f;
		return Landing(particle, vec4(0.0f));
	}
	Particle moved = StepParticle(particle, seconds, drag, pull);
	Landing none = Landing(moved, vec4(0.0f));

	// A frame drawn again, its time standing, lands nothing: how often it is depends on what had yet to load.
	if (moved.velocityLifetime.w <= 0.0f || seconds <= 0.0f)
		return none;
	vec4 surface = SurfaceInFrame(emitter, vec3(moved.positionAge));
	float before = HeightOver(surface, particle, emitter);
	float after = HeightOver(surface, moved, emitter);
	if (vec3(surface) == vec3(0.0f) || after >= 0.0f || before < -kLandingSlack)
		return none;
	float share = before > 0.0f ? before / (before - after) : 0.0f;
	Particle landed = StepParticle(particle, seconds * share, drag, pull);
	surface = SurfaceInFrame(emitter, vec3(landed.positionAge));
	float height = HeightOver(surface, landed, emitter);
	if (vec3(surface) == vec3(0.0f) || abs(height) > kLandingSlack ||
	    dot(vec3(landed.velocityLifetime), vec3(surface)) >= 0.0f)
		return none;
	vec4 met = vec4(vec3(landed.positionAge), before > kTouching ? 1.0f : 0.0f);
	uint does = uint(emitter.layering.w);
	if (does == kLandingDies)
	{
		landed.velocityLifetime.w = 0.0f;
		return Landing(landed, met);
	}
	landed = OnSurface(landed, surface, height);
	if (does == kLandingBounces)
		landed = BounceParticle(emitter, landed, serial, vec3(surface));
	else
		landed = does == kLandingSlides ? SlidingParticle(emitter, landed, vec3(surface))
		                                : LyingParticle(emitter, landed, vec3(surface));

	// The rest of the frame, in which a low hop may be over: it is then at the surface, and lands in the next.
	if (landed.positionAge.w < 0.0f)
		return Landing(landed, met);
	landed = StepParticle(landed, seconds * (1.0f - share), drag, pull);
	return Landing(OnSurface(landed, surface, min(HeightOver(surface, landed, emitter), 0.0f)), met);
}

#endif
