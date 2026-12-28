#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require

// A plant's vertices (docs/rendering.md, "Plants"): its model turned, sized, leaned with the ground and by chance, and
// bent by the wind, now and as it was in the last frame. Built with DEPTH_PREPASS as plant_prepass, for
// depth_prepass.frag, and with RAY_QUERY as plant_rays.
#include "draw.glsl"
#include "frame.glsl"
#ifdef DEPTH_PREPASS
#include "motion.glsl"
#endif
#include "plant_data.glsl"
#ifdef DEPTH_PREPASS
#include "prepass_instance.glsl"
#endif

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;

// The opaque pass tests for the prepass's depth, so both compute it the same way.
invariant gl_Position;

#ifdef DEPTH_PREPASS
// As mesh_stage.glsl has them.
layout(location = 1) flat out uint fragInstance;
layout(location = 2) out vec3 fragViewNormal;
layout(location = 3) out vec3 fragMoved;
layout(location = 5) out vec2 fragPrepassLeave;
layout(location = 6) out vec3 fragPrepassNormal;
#else
// The ground's colour, and how much of it the plant takes here.
layout(location = 0) out vec4 fragGround;
#ifdef RAY_QUERY
layout(location = 1) out vec2 fragRayLeave;
#endif
layout(location = 2) out vec3 fragNormal;
layout(location = 3) out vec3 fragRenderPosition;
// x: how far up the plant, from its root to its top; y: how much light comes through it; z: how far it has gone over to
// the ground's look; w: the share of the light from all round that reaches it, the ground's where it has.
layout(location = 4) out vec4 fragPlant;
#endif

// How far off a plant a ray towards a light starts, in metres: past the ground at its root, which it is set into.
const float kPlantLeave = 0.03;

// How tall on the screen, in pixels, a plant's sway begins to show, and how tall it is there whole. The wind is not
// asked for where it does not.
const float kSwayFrom = 4.0;
const float kSwayWhole = 10.0;

// The least of an instance's share of the ground's colour that says all of it, a half being as much as its kind takes.
const float kTakesAll = 0.75;

void main()
{
	PlantFrame plants = PlantFrame(draw.streams);

	// The push constant of a draw's cascade is the model's place here.
	PlantModel model = plants.models.at[draw.shadowCascade];
	PlantInstance plant = plants.instances.at[gl_InstanceIndex];
	vec4 ground = unpackSnorm4x8(plant.ground);
	vec2 turned = unpackUnorm2x16(plant.turn);
	vec2 turn = vec2(cos(turned.x * kWindTurn), sin(turned.x * kWindTurn));
	vec2 lean = unpackSnorm2x16(plant.lean);
	float size = plant.root.w;
	vec3 groundNormal =
	    vec3(ground.x, sqrt(max(1.0 - dot(ground.xy, ground.xy), 0.01)), ground.y);

	vec2 aside = vec2(
	                inPosition.x * turn.x - inPosition.z * turn.y,
	                inPosition.x * turn.y + inPosition.z * turn.x) *
	            (size * ground.z * kPlantBroadest);
	float up = inPosition.y * size;

	// Bent more the further up, and no longer for it.
	vec2 blown = vec2(0.0);
	vec2 lastBlown = vec2(0.0);
	float tall = model.look.w * size * abs(frame.projection[1][1]) * frame.clusterTile.w * 0.5 /
	             max(length(plant.root.xyz), 0.01);
	if (tall > kSwayFrom)
	{
		float own = plant.root.w * 7.0 + turn.x;
		float give = up * up / max(model.look.w, 0.01) * model.look.z *
		             smoothstep(kSwayFrom, kSwayWhole, tall);
		float most = up * 0.7;
		blown = WindAt(plant.root.xz, own, frame.wind) * give;
		lastBlown = WindAt(plant.root.xz, own, frame.lastWind) * give;
		blown *= min(1.0, most / max(length(blown), 1.0e-4));
		lastBlown *= min(1.0, most / max(length(lastBlown), 1.0e-4));
	}
	float dropped = -dot(ground.xy, aside) / groundNormal.y;
	vec3 at = plant.root.xyz +
	          vec3(aside.x + lean.x * up, dropped + up - dot(blown, blown) / max(2.0 * up, 1.0e-3),
	               aside.y + lean.y * up);
	vec3 position = at + vec3(blown.x, 0.0, blown.y);
	gl_Position = frame.projection * frame.view * vec4(position, 1.0);

	vec3 normal = vec3(
	    inNormal.x * turn.x - inNormal.z * turn.y, inNormal.y,
	    inNormal.x * turn.y + inNormal.z * turn.x);
	normal = normalize(mix(normal, groundNormal, ground.w));
#ifdef DEPTH_PREPASS
	fragViewNormal = mat3(frame.view) * normal;
	fragPrepassNormal = fragViewNormal;
	fragPrepassLeave = vec2(kPlantLeave, dot(mat3(frame.view) * position, fragPrepassNormal));
	float fallen = (dot(blown, blown) - dot(lastBlown, lastBlown)) / max(2.0 * up, 1.0e-3);
	fragMoved = plants.moved.xyz + vec3(lastBlown.x - blown.x, fallen, lastBlown.y - blown.y);
	fragInstance = PrepassInstanceOf(0u, jitter.z);
#else
	float high = clamp(inPosition.y / max(model.look.w, 0.01), 0.0, 1.0);
	vec4 colour = unpackUnorm4x8(plant.colour);
	float tint = colour.a > kTakesAll ? 1.0 : min(2.0 * colour.a, 1.0) * mix(mix(1.0, model.look.x, high), 1.0, ground.w);
	fragGround = vec4(colour.rgb * colour.rgb, tint);
	fragNormal = normal;
	fragRenderPosition = position;
	fragPlant = vec4(high, model.look.y, ground.w, mix(1.0, turned.y, ground.w));
#ifdef RAY_QUERY
	fragRayLeave = vec2(kPlantLeave, dot(position, normal));
#endif
#endif
}
