#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef PICTURE
#extension GL_EXT_nonuniform_qualifier : require
#ifdef RAY_QUERY
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_ray_query : require
#endif
#endif

// The particles drawn (docs/rendering-effects.md, "Particles"): one instance a slot of an emitter's share
// of the pool, six vertices each, two triangles of a quad facing the camera. A slot holding none is
// every vertex at one point, which draws nothing. A stretched particle is drawn out behind it along
// its path, by the stretch's seconds of its motion, as a streak or a spark. A sorted emitter's
// instances are its slots in the order particles_sort.comp put them in, furthest first. Built with
// LIGHT_ALONE as particle_light, for a frame temporally anti-aliased already (particle.frag): without the
// jitter the scene was drawn with. Built with PICTURE as particle_picture, for an emitter whose particles have a
// picture (particle_picture.frag): which of its frames each shows, the way it is turned, and the light on it,
// worked out once for the whole of it.

#include "draw.glsl"
#include "frame.glsl"
#include "hazed.glsl"
#include "particles.glsl"
#ifdef LIGHT_ALONE
#include "motion.glsl"
#endif
#ifdef PICTURE
#define HITS_ALONE
#include "material_block.glsl"
#include "particle_sheet.glsl"
#include "puff_light.glsl"
#endif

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

#ifdef PICTURE
// Where in the picture the fragment is, from 0 to 1 across it and down it.
layout(location = 0) out vec2 fragWithin;
#else
// Where in the particle the fragment is, in metres: along its streak, its head at 0 and its tail at
// -streak, and across it.
layout(location = 0) out vec2 fragLocal;
#endif
// x: its radius, y: its streak's length, both in metres.
layout(location = 1) flat out vec2 fragExtent;
// rgb: the light it adds at its middle, a: the share of what is behind it it hides there.
layout(location = 2) flat out vec4 fragColor;
layout(location = 3) out vec3 fragRenderPosition;
#ifdef PICTURE
// The picture's way to the right and up, unit length, in render space.
layout(location = 4) flat out vec3 fragAcross;
layout(location = 5) flat out vec3 fragUp;
// The frames it shows, x: how much of the second, and y: of its heats' light as it ends, how much.
layout(location = 6) flat out uvec2 fragFrames;
layout(location = 7) flat out vec2 fragShare;
// The light on it (puff_light.glsl), where that is worked out for the whole of it.
layout(location = 8) flat out vec3 fragEven;
layout(location = 9) flat out mat3 fragLean;
#endif
// The veil before it (hazed.glsl), taken once for the whole of it: the light it adds, and what it lets through.
layout(location = 12) flat out vec3 fragVeilLight;
layout(location = 13) flat out vec3 fragVeilThrough;

const vec2 kCorners[6] = vec2[6](
    vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0), vec2(1.0, 1.0),
    vec2(-1.0, 1.0));

#ifdef PICTURE
// Each triangle's first vertex, whose flat outputs it is drawn with.
const uint kTriangleVertices = 3u;

// The way the emitter sends, on the screen, from a place in view space: up where it sends at the camera or away.
vec2 SentOnScreen(vec3 viewAxis, vec3 viewCentre)
{
	vec2 sent = viewCentre.xy * viewAxis.z - viewAxis.xy * viewCentre.z;
	return length(sent) > 1.0e-4 * abs(viewCentre.z) ? normalize(sent) : vec2(0.0, 1.0);
}

vec2 Turned(vec2 way, float angle)
{
	return way * cos(angle) + vec2(-way.y, way.x) * sin(angle);
}

// The cluster of the lights that reach a puff's middle: the nearest tile's where that is off the screen.
uint CentreCluster(vec3 viewCentre)
{
	vec4 clip = frame.projection * vec4(viewCentre, 1.0);
	vec2 pixel = (clip.xy / max(clip.w, 1.0e-6) * 0.5 + 0.5) * frame.clusterTile.zw;
	return ClusterAt(
	    pixel, -viewCentre.z, frame.clusterTile.xy, frame.clusterDepth.x, frame.clusterDepth.y);
}
#endif

void NoParticle()
{
	gl_Position = vec4(0.0, 0.0, -1.0, 1.0);
	fragExtent = vec2(1.0, 0.0);
	fragColor = vec4(0.0);
	fragRenderPosition = vec3(0.0);
	fragVeilLight = vec3(0.0);
	fragVeilThrough = vec3(1.0);
#ifdef PICTURE
	fragWithin = vec2(0.0);
	fragAcross = vec3(0.0);
	fragUp = vec3(0.0);
	fragFrames = uvec2(0u);
	fragShare = vec2(0.0);
	fragEven = vec3(0.0);
	fragLean = mat3(0.0);
#else
	fragLocal = vec2(0.0);
#endif
}

void main()
{
	// The draw's material offset is the emitter's index, and the instance its slot, from the first
	// instance the draw gives, its first slot.
	Emitter emitter = emitters[draw.materialOffset];
	uint slot = emitter.layering.x != 0.0 ? order[gl_InstanceIndex].y : uint(gl_InstanceIndex);
	Particle particle = particles[slot];
	if (particle.velocityLifetime.w <= 0.0)
	{
		NoParticle();
		return;
	}
	float life = ParticleLife(particle);
	vec3 centre = (emitter.frameToRender * vec4(particle.positionAge.xyz, 1.0)).xyz;
	vec3 viewCentre = (frame.view * vec4(centre, 1.0)).xyz;
	vec3 viewVelocity =
	    mat3(frame.view) * (mat3(emitter.frameToRender) * particle.velocityLifetime.xyz);

	float diameter = mix(emitter.shape.x, emitter.shape.y, life);
	vec4 color = mix(emitter.colorStart, emitter.colorEnd, life);
	float opacity = emitter.shape.w;
	if (emitter.picture.x != 0u)
	{
		ParticlePoint look = ParticleLookAt(emitter, life);
		diameter = look.look.y;
		color = look.color;
		opacity = look.look.z;
	}
	float radius = 0.5 * diameter;
#ifdef PICTURE
	float near = ParticleNearFade(-viewCentre.z, radius);
	if (near <= 0.0 || (opacity <= 0.0 && color.a <= 0.0))
	{
		NoParticle();
		return;
	}
#endif
	// The streak is the particle's path over the stretch's seconds before now, in three dimensions,
	// so one coming at the camera or going away from it is drawn out in perspective, from where its
	// path points on the screen, as a light at speed is; its quad's ends are a radius past its head
	// and its tail, turned along the way the path crosses the screen.
	vec3 tail = viewCentre - viewVelocity * emitter.shape.z;
	tail.z = min(tail.z, -1.0e-3);
	float streak = length(viewCentre - tail);
	vec2 onScreen = viewCentre.xy / -viewCentre.z - tail.xy / -tail.z;
	vec2 along = length(onScreen) > 1.0e-7 ? normalize(onScreen) : vec2(1.0, 0.0);
#ifdef PICTURE
	vec4 sheet = MaterialParameterOf(emitter.picture.y, kParticleSheet);
	vec4 turn = MaterialParameterOf(emitter.picture.y, kParticleTurn);
	uint seed = emitter.spawn.y ^ kPictureSeed;
	uint serial = SerialOf(emitter, slot - emitter.slots.x);
	float age = abs(particle.positionAge.w);
	if (streak <= 0.0)
		along = Turned(
		    SentOnScreen(mat3(frame.view) * (mat3(emitter.frameToRender) * emitter.axis.xyz), viewCentre),
		    (2.0 * ParticleRandom(seed, serial, kPictureTurn) - 1.0) * turn.x +
		        (2.0 * ParticleRandom(seed, serial, kPictureSpin) - 1.0) * turn.y * age);
#endif
	vec2 side = vec2(-along.y, along.x);
#ifdef PICTURE
	if (ParticleRandom(seed, serial, kPictureMirror) < turn.z)
		side = -side;
#endif
	vec2 corner = kCorners[gl_VertexIndex];
	bool head = corner.x > 0.0;
	vec3 end = head ? viewCentre + vec3(along * radius, 0.0) : tail - vec3(along * radius, 0.0);
	vec3 viewPosition = end + vec3(side * (corner.y * radius), 0.0);
#ifdef PICTURE
	if (head && emitter.wind.y > 0.0)
	{
		vec2 wind = WindAt(centre.xz, 0.0, frame.wind) * (emitter.wind.y * diameter);
		viewPosition += mat3(frame.view) * vec3(wind.x, 0.0, wind.y);
	}
#endif
	gl_Position = frame.projection * vec4(viewPosition, 1.0);
#ifdef LIGHT_ALONE
	gl_Position.xy -= jitter.xy * 2.0 / frame.clusterTile.zw * gl_Position.w;
#endif
	float forward = head ? radius : -radius - streak;

	// A streak spreads the same light over more of the view: the share of the time a point on its path
	// is under the particle, as a moving light is in a photograph.
	float spread = radius / (radius + 0.5 * streak);
	fragColor = vec4(color.rgb * (color.a * spread), opacity * spread);
	fragExtent = vec2(radius, streak);
	fragRenderPosition = transpose(mat3(frame.view)) * viewPosition;
	fragVeilLight = vec3(0.0);
	fragVeilThrough = vec3(1.0);
	if (kHazed)
	{
		Veil veil = VeilTo(centre);
		fragVeilLight = veil.light;
		fragVeilThrough = veil.through;
	}
#ifdef PICTURE
	fragColor *= near;
	fragWithin = vec2(0.5 - 0.5 * corner.y, head ? 0.0 : 1.0);
	fragAcross = transpose(mat3(frame.view)) * vec3(-side, 0.0);
	fragUp = transpose(mat3(frame.view)) * vec3(along, 0.0);
	SheetFrames frames = SheetFramesAt(sheet, life, age, ParticleRandom(seed, serial, kPictureStart));
	fragFrames = uvec2(frames.first, frames.second);
	fragShare = vec2(
	    frames.share, life * (1.0 - MaterialParameterOf(emitter.picture.y, kParticleHeat).x *
	                                    ParticleRandom(seed, serial, kPictureHeat)));
	PuffLight light = PuffLight(vec3(0.0), mat3(0.0));
	if (emitter.albedo.a != 0.0 && emitter.picture.w == 0u && gl_VertexIndex % kTriangleVertices == 0u)
		light = PuffLightAt(centre, radius, CentreCluster(viewCentre), kPuffShadowPoints);
	fragEven = light.even;
	fragLean = light.lean;
#else
	fragLocal = vec2(forward, corner.y * radius);
#endif
}
