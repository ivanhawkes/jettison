// The fields a scene's entities push light things with (Scene::ForceFieldComponent, docs/rendering-effects.md, "Fields"):
// a wind along one way, a pull to a point, a whirl about an axis and a turbulence, each within a reach and faded to
// nothing at its edge. Air goes round and does not end there, or dust would heap up where it did. A field knows nothing of what reads it: a place is given in a frame of the reader's own, which
// the field's matrix is from, so what a particle and a leaf are told of one place is the same.
//
// Written in the subset of GLSL that GLM also compiles: render/Fields.h runs this source as C++, which the render suite
// checks.

#ifndef JETTISON_FIELDS_GLSL
#define JETTISON_FIELDS_GLSL

#include "constants.glsl"

// Scene::ForceFieldKind.
const uint kFieldWind = 0u;
const uint kFieldPull = 1u;
const uint kFieldWhirl = 2u;
const uint kFieldTurbulence = 3u;

// A field this frame, std430: Render::GpuField (render/Fields.h).
struct Field
{
	// The reader's frame to the field's own: a turn and a move, its -Z the way its entity points.
	mat4 toOwn;
	// x: its kind; y: its reach, in metres; z: its strength, in metres a second, or of a pull in metres a second squared;
	// w: how far across a turbulence's largest eddies are, in metres.
	vec4 shape;
	// x: how far a turbulence is through its turn, from 0 to 1.
	vec4 moment;
};

// What a field does at a place, in the reader's frame: how fast the air goes there, which carries a thing by its drag,
// and what pulls on it whatever it weighs, in metres a second squared.
struct Push
{
	vec3 air;
	vec3 pull;
};

// The share of its reach in which a field but a wind has the whole of its strength.
const float kFieldWhole = 0.5f;

// Within this share of its reach a pull weakens towards its middle, or it would turn about there from one step to the next.
const float kPullCore = 0.1f;

// How far from its axis a whirl is fastest, as a share of its reach.
const float kWhirlCore = 0.25f;

// A turbulence is waves of air, each square to its own way, so that it neither gathers what it carries nor thins it: how
// many, how much shorter each is than the last, and the share of the last's speed it has, by Kolmogorov's third
// of a power of its length.
const uint kEddies = 6u;
const float kEddyShorter = 0.7f;
const float kEddySlower = 0.8879f;

// The sum of their shares, so that all at once are the strength.
const float kEddyShares = 4.550f;

// The turn between one's way and the next's, by which any number of them lie evenly about a sphere.
const float kGoldenAngle = 2.3999632f;

// How many times the largest eddy comes round in a turn, and each after it one more: whole numbers, or it would jump as
// the turn ends.
const uint kEddyTurns = 3u;

// The air of a turbulence of a strength of one: the sum of its waves, each a screw of air along its own way.
vec3 EddiesAt(vec3 at, float size, float turn)
{
	vec3 air = vec3(0.0f);
	float share = 1.0f / kEddyShares;
	float around = kTwoPi / size;
	for (uint eddy = 0u; eddy < kEddies; ++eddy)
	{
		float up = 1.0f - (2.0f * float(eddy) + 1.0f) / float(kEddies);
		float ring = sqrt(1.0f - up * up);
		float angle = float(eddy) * kGoldenAngle;
		vec3 way = vec3(ring * cos(angle), ring * sin(angle), up);
		vec3 side = vec3(-sin(angle), cos(angle), 0.0f);
		float phase = dot(way, at) * around + turn * kTwoPi * float(kEddyTurns + eddy);
		air = air + (side * cos(phase) + cross(way, side) * sin(phase)) * share;
		share *= kEddySlower;
		around /= kEddyShorter;
	}
	return air;
}

// The air of a wind of a strength of one: whole at its middle, slower the further on, and back round its sides at a
// quarter of that or so, the curl of half the way it blows across the place, faded: so it takes as much in as it gives out.
vec3 JetAt(vec3 at, float reach)
{
	float share = length(at) / reach;
	float back = 3.0f * share * share * (1.0f - share);
	vec3 way = vec3(0.0f, 0.0f, -1.0f);
	vec3 aside = way + at * (at.z / max(dot(at, at), 1.0e-12f));
	return way * (1.0f - smoothstep(0.0f, 1.0f, share)) - aside * back;
}

// What a field does at a place of the reader's frame. The air is never faster than its strength, nor a pull stronger,
// which the bounds of what they push rest on (Render::ParticlePool).
Push PushAt(Field field, vec3 place)
{
	Push push = Push(vec3(0.0f), vec3(0.0f));
	vec3 at = vec3(field.toOwn * vec4(place, 1.0f));
	float reach = field.shape.y;
	float away = length(at);
	if (away >= reach)
		return push;
	float strength = field.shape.z * (1.0f - smoothstep(kFieldWhole, 1.0f, away / reach));
	uint kind = uint(field.shape.x);
	vec3 own = vec3(0.0f);
	if (kind == kFieldWind)
		own = JetAt(at, reach) * field.shape.z;
	else if (kind == kFieldPull)
		own = at * (-strength / max(away, kPullCore * reach));
	else if (kind == kFieldWhirl)
	{
		// Its air turns as a wheel does near its axis and slower the further off beyond (Kaufmann's vortex).
		float core = kWhirlCore * reach;
		float outward = (at.x * at.x + at.y * at.y) / (core * core);
		own = vec3(at.y, -at.x, 0.0f) * (2.0f * strength / (core * (1.0f + outward)));
	}
	else if (kind == kFieldTurbulence)
		own = EddiesAt(at, field.shape.w, field.moment.x) * strength;
	own = transpose(mat3(field.toOwn)) * own;
	if (kind == kFieldPull)
		push.pull = own;
	else
		push.air = own;
	return push;
}

#endif
