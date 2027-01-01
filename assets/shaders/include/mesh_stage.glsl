// The mesh programs' vertex outputs, and how a vertex makes them: shared by the vertex stage
// (mesh.vert) and the meshlets' mesh stage (meshlet.mesh), so the two compute every output the same
// way, gl_Position above all. With MESHLETS each output is an array over the meshlet's vertices,
// written at outVertex; without, it is the vertex stage's own, and outVertex is not read. A program
// that includes this includes draw.glsl, frame.glsl, material_block.glsl and mesh_vertex.glsl first.

#ifndef JETTISON_MESH_STAGE_GLSL
#define JETTISON_MESH_STAGE_GLSL

#ifdef MESHLETS
#define PER_VERTEX []
#define VERTEX_OUT(name) name[outVertex]
#define VERTEX_POSITION gl_MeshVerticesEXT[outVertex].gl_Position
#else
#define PER_VERTEX
#define VERTEX_OUT(name) name
#define VERTEX_POSITION gl_Position
#endif

// Built as shadow_depth with SHADOW_DEPTH, the sun's shadow pass: the same position, deformed the
// same way, into the cascade the draw names, with no fragment stage. Built as depth_prepass with
// DEPTH_PREPASS, the opaque depth prepass: the same position into the view, and for its fragment
// stage (depth_prepass.frag) the view-space normal and the object's ID. Each built with ALPHA_TEST too,
// as shadow_depth_masked and depth_prepass_masked, for an alpha-tested material, whose fragment stage
// reads its base colour's alpha through the sets and colour the lit stages are given.
//
// Built as cost with COSTS, for cost.frag: the position, the sets, the object's ID and how much its instance spreads it.
#if defined(SHADOW_DEPTH) || defined(DEPTH_PREPASS) || defined(COSTS)
#define DEPTH_ONLY
#endif

// The prepass's depths are what the opaque pass tests its own against for equality, so every variant
// has to compute the position the same way, whatever else it computes.
#ifdef MESHLETS
out gl_MeshPerVertexEXT
{
	invariant vec4 gl_Position;
} gl_MeshVerticesEXT[];
#else
invariant gl_Position;
#endif

// Built as planet with PLANET, for planet.frag, which works out its texture coordinates and normal
// from the direction out of the body's centre, and so takes neither these nor the vertex normal. The
// colour is the material's colour set's with its alpha, white for none; the texture coordinate sets are the ones the
// material's slots read, fetched from the model's streams, two to a vec4 and zeros for the rest
// (mesh_tex_coords.glsl).
#if (!defined(DEPTH_ONLY) || defined(ALPHA_TEST) || defined(COSTS)) && !defined(PLANET)
#define PULLS_SETS
#ifdef COSTS
layout(location = 1) flat out uint fragObject PER_VERTEX;
// How many square metres a square unit of the model's surface is, a box's sides exactly.
layout(location = 2) flat out float fragSpread PER_VERTEX;

float Spread(Instance instance)
{
	vec3 axes = vec3(
	    length(instance.model[0].xyz), length(instance.model[1].xyz), length(instance.model[2].xyz));
	return (axes.x * axes.y + axes.y * axes.z + axes.z * axes.x) / 3.0;
}
#else
layout(location = 0) out vec4 fragColor PER_VERTEX;
#endif
layout(location = 10) out vec4 fragTexCoordSets PER_VERTEX[4];
#endif
#if !defined(UNLIT) && !defined(DEPTH_ONLY)
// Built as unlit with UNLIT, for a program that is not lit and so takes neither.
#ifndef PLANET
layout(location = 2) out vec3 fragNormal PER_VERTEX;
#endif
// Where it is, for the programs that do not find it from their depth, as mesh.frag does.
#if defined(PLANET) || defined(GLASS) || defined(WATER)
#define RENDER_POSITION
layout(location = 3) out vec3 fragRenderPosition PER_VERTEX;
#endif
#endif
// The tangent frame a normal map reads (normal_map.glsl): the tangent and its sign, for the programs that
// take a map. Glass (GLASS), water (WATER) and the triplanar program, which project or read none, do not.
#if !defined(UNLIT) && !defined(DEPTH_ONLY) && !defined(PLANET) && !defined(TRIPLANAR) && !defined(GLASS) && \
    !defined(WATER)
#define TANGENT_FRAME
layout(location = 6) out vec4 fragTangent PER_VERTEX;
// Where the instance's wrinkle regions' weights are (Instance's wrinkles), for mesh's WRINKLES
// variant (wrinkles.glsl).
layout(location = 7) flat out uint fragWrinkles PER_VERTEX;
// The skin's thickness behind the vertex in metres, as the cook baked it (J105), or -1 for none.
layout(location = 15) out float fragThickness PER_VERTEX;
#endif
#ifdef TRIPLANAR
// Triplanar mapping projects along the object's own axes, in the rest pose before deforming, so the
// texture stays on the surface as the object moves and turns. The position is in metres along
// those axes - object space times the transform's scale - so a box stretched to a 60-metre hull
// takes its plating at one size on every face, and the repeat rate is per metre.
layout(location = 4) out vec3 fragObjectPosition PER_VERTEX;
layout(location = 5) out vec3 fragObjectNormal PER_VERTEX;
#endif
#ifdef WATER
// Where it is on the water: from the object's origin, in metres along the world's axes.
layout(location = 4) out vec3 fragWaterPlace PER_VERTEX;
#ifndef DEPTH_PREPASS
// How steep the swell is there along x and z, and how far apart the vertices are; and how far round its waves are, by fours
// (water.glsl).
layout(location = 5) out vec3 fragSwell PER_VERTEX;
layout(location = 16) flat out vec4 fragSwellRounds PER_VERTEX[4];
#endif
#endif
#ifdef DEPTH_PREPASS
layout(location = 2) out vec3 fragViewNormal PER_VERTEX;
// Its object ID, its history and its share of the dither's range (prepass_instance.glsl), written beside what
// WriteVertex does.
layout(location = 1) flat out uint fragInstance PER_VERTEX;
#endif
#ifdef MOTION
// The prepass's are built with MOTION too, for temporal anti-aliasing (motion.glsl): how far the vertex moved over the last frame, as where it was less where it
// is, each from the camera then.
layout(location = 3) out vec3 fragMoved PER_VERTEX;
// As fragRayLeave below and the lit programs' fragNormal have them, but in view space: for the soft shadows'
// rays, which start from what the prepass leaves, and where a lit program's own would.
layout(location = 5) out vec2 fragPrepassLeave PER_VERTEX;
layout(location = 6) out vec3 fragPrepassNormal PER_VERTEX;
#endif
#ifdef PLANET
// The direction out of the body's centre in its own axes, +Y its spin axis, and the rotation from
// those axes to render space for the tangent frame built from it. A body is scaled evenly, so its
// rotation is the model matrix's columns at unit length.
layout(location = 4) out vec3 fragBodyDirection PER_VERTEX;
layout(location = 5) flat out mat3 fragBodyToRender PER_VERTEX;
// One more than the body's index in the frame's body list (frame.glsl), 0 for a body with neither
// air nor rings.
layout(location = 8) flat out uint fragBody PER_VERTEX;
#endif
#ifndef DEPTH_ONLY
// The instance's scale on its material's glow, which every program drawn with this stage takes at
// this location and multiplies its emissive parameter by.
layout(location = 9) flat out vec4 fragEmissiveScale PER_VERTEX;
#endif
#ifdef SHOWS_VIEW
// The lit programs' variants that show a view (surface_view.glsl).
layout(location = 1) flat out uint fragObject PER_VERTEX;
#endif
#ifdef RAY_QUERY
// Where a ray may leave the surface, for the lit programs' variants that trace the sun's shadow
// (lighting.glsl's LeaveSurface): how far the triangles it is traced against may stray from the
// instance's as drawn, in metres; and the vertex's tangent plane, as its position's length along its
// normal, which between the vertices tells how far the smooth surface stands off the flat triangle.
layout(location = 1) out vec2 fragRayLeave PER_VERTEX;
#endif
#ifndef DEPTH_ONLY
// The share of the dither's range the instance draws, from x to y, which the prepass and the opaque
// programs leave the rest of out (fade_in.glsl). The shadow pass has no fragment stage, so a model's
// shadow is whole from its first frame.
layout(location = 14) flat out vec2 fragFade PER_VERTEX;
#endif

// What turns a normal as the transform turns the surface it is of, by a length of no meaning: the transform's
// inverse, turned over, over its determinant's size.
mat3 NormalAxes(mat3 axes)
{
	mat3 turned = mat3(cross(axes[1], axes[2]), cross(axes[2], axes[0]), cross(axes[0], axes[1]));
	return dot(axes[0], turned[0]) < 0.0 ? -turned : turned;
}

// The outputs of one vertex of the instance: its position, normal and tangent in object space as it is
// drawn (deformed or not), its position and normal at rest, and its sets fetched through the stream
// table at the address, at the vertex's index in it.
void WriteVertex(uint outVertex, Instance instance, vec3 localPosition, vec3 localNormal,
                 vec4 localTangent, vec3 restPosition, vec3 restNormal, uvec2 streams, uint vertex)
{
	vec4 renderPosition = instance.model * vec4(localPosition, 1.0);
#ifdef SHOWS_VIEW
	VERTEX_OUT(fragObject) = instance.skin.w & 0xffffu;
#endif
#ifdef SHADOW_DEPTH
	VERTEX_POSITION = frame.shadowMatrices[draw.shadowCascade] * renderPosition;
#else
	VERTEX_POSITION = frame.projection * frame.view * renderPosition;
#endif
#ifdef PULLS_SETS
	uvec4 sets = MaterialSets();
#ifdef COSTS
	// Less the mark of its outline.
	VERTEX_OUT(fragObject) = instance.skin.w & 0xffffu;
	VERTEX_OUT(fragSpread) = Spread(instance);
#else
	VERTEX_OUT(fragColor) = sets.y == 0u ? vec4(1.0) : FetchColor(streams, sets.y - 1u, vertex);
#endif
	vec4 texCoordSets[4] = vec4[4](vec4(0.0), vec4(0.0), vec4(0.0), vec4(0.0));
	for (uint set = 0u; set < kVertexSets; ++set)
	{
		if ((sets.x & (1u << set)) == 0u)
			continue;
		vec2 texCoord = FetchTexCoord(streams, set, vertex);
		if (set % 2u == 0u)
			texCoordSets[set / 2u].xy = texCoord;
		else
			texCoordSets[set / 2u].zw = texCoord;
	}
	VERTEX_OUT(fragTexCoordSets) = texCoordSets;
#endif
#if !defined(UNLIT) && !defined(DEPTH_ONLY)
#ifndef PLANET
	vec3 renderNormal = normalize(NormalAxes(mat3(instance.model)) * localNormal);
	VERTEX_OUT(fragNormal) = renderNormal;
#endif
#ifdef RENDER_POSITION
	VERTEX_OUT(fragRenderPosition) = renderPosition.xyz;
#endif
#endif
#ifdef TANGENT_FRAME
	// Unit length, as the normal is, and zero for a vertex with no tangent, which the fragment stage
	// leaves its normal alone for. A transform that mirrors turns the bitangent over.
	vec3 tangent = mat3(instance.model) * localTangent.xyz;
	float mirrored = determinant(mat3(instance.model)) < 0.0 ? -1.0 : 1.0;
	VERTEX_OUT(fragTangent) =
	    vec4(dot(tangent, tangent) == 0.0 ? vec3(0.0) : normalize(tangent), localTangent.w * mirrored);
	VERTEX_OUT(fragWrinkles) = instance.wrinkles;
	uint thicknessSet = MaterialSets().z;
	VERTEX_OUT(fragThickness) =
	    thicknessSet == 0u ? -1.0 : FetchColor(streams, thicknessSet - 1u, vertex).r;
#endif
#ifndef DEPTH_ONLY
	VERTEX_OUT(fragEmissiveScale) = instance.emissiveScale;
#endif
#ifdef RAY_QUERY
	VERTEX_OUT(fragRayLeave) = vec2(instance.meshlet.w, dot(renderPosition.xyz, renderNormal));
#endif
#ifndef DEPTH_ONLY
	VERTEX_OUT(fragFade) = vec2(instance.fadeFrom, instance.fadeIn);
#endif
#ifdef DEPTH_PREPASS
	vec3 viewNormal = mat3(frame.view) * (NormalAxes(mat3(instance.model)) * localNormal);
	VERTEX_OUT(fragViewNormal) = viewNormal;
#ifdef MOTION
	vec3 unitNormal = normalize(viewNormal);
	VERTEX_OUT(fragPrepassLeave) =
	    vec2(instance.meshlet.w, dot(mat3(frame.view) * renderPosition.xyz, unitNormal));
	VERTEX_OUT(fragPrepassNormal) = unitNormal;
#endif
#endif
#ifdef TRIPLANAR
	vec3 scale = vec3(
	    length(instance.model[0].xyz), length(instance.model[1].xyz), length(instance.model[2].xyz));
	VERTEX_OUT(fragObjectPosition) = restPosition * scale;
	VERTEX_OUT(fragObjectNormal) = restNormal;
#endif
#ifdef WATER
	VERTEX_OUT(fragWaterPlace) = mat3(instance.model) * restPosition;
#endif
#ifdef PLANET
	VERTEX_OUT(fragBodyDirection) = restPosition;
	VERTEX_OUT(fragBodyToRender) = mat3(
	    normalize(instance.model[0].xyz), normalize(instance.model[1].xyz),
	    normalize(instance.model[2].xyz));
	VERTEX_OUT(fragBody) = instance.skin.z;
#endif
}

#ifdef MOTION
// The vertex's movement, from the instance's place in the frame's list and its position in object space now
// and then. Both ends are found alike, so what has not moved gives none at all.
void WriteMotion(
    uint outVertex, Instance instance, uint instanceIndex, vec3 localPosition, vec3 lastPosition)
{
	InstanceMotion motion = motions[instanceIndex];
	precise vec4 now = instance.model * vec4(localPosition, 1.0);
	precise vec4 last = motion.lastModel * vec4(lastPosition, 1.0);
	VERTEX_OUT(fragMoved) = last.xyz - now.xyz;
}
#endif

#endif
