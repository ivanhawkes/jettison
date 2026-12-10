// The mesh vertex's position, normal and tangent, as Render::Vertex lays them out (render/Mesh.h), at
// rest: a deformed draw reads its own from the deform pass's output (DeformedPosition, DeformedNormal,
// DeformedTangent). The tangent's w is the bitangent's sign, and its xyz zero for a mesh with none. The
// meshlets' stages (MESHLETS) have no vertex input, and fetch theirs from the page (meshlets.glsl).
#ifndef MESHLETS
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inTangent;
#endif

// The model's texture coordinate and colour sets, fetched by address (vertex pulling): its stream
// table, at the draw's streams, is Render's GpuVertexStream for each texture coordinate set and then
// each colour set, kVertexSets places each, and a stream's values are at its offset from the table, a
// vertex every stride bytes, each component a float or 16 bits normalised, unsigned or signed, two to
// a word. A meshlet page's table has the same entries and two more, its position and normal
// (meshlets.glsl). A program that includes this enables GL_EXT_buffer_reference and
// GL_EXT_buffer_reference_uvec2.
const uint kVertexSets = 8u;
const uint kStreamUnorm16 = 1u;
const uint kStreamSnorm16 = 2u;

struct VertexStream
{
	uint offset;
	uint stride;
	uint components;
	uint type;
	// A texture coordinate set's offset (xy) and scale (zw), from a value to the set's own.
	vec4 dequant;
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer VertexStreams
{
	VertexStream streams[];
};

layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer VertexWords
{
	uint words[];
};

vec2 UnpackStream16(uint word, uint type)
{
	return type == kStreamSnorm16 ? unpackSnorm2x16(word) : unpackUnorm2x16(word);
}

// A stream's value at a vertex, through the stream table at the address, its missing components 0
// and a missing alpha 1.
vec4 FetchStream(uvec2 table, uint stream, uint vertex)
{
	VertexStream entry = VertexStreams(table).streams[stream];
	VertexWords values = VertexWords(table);
	uint word = (entry.offset + vertex * entry.stride) / 4u;
	vec4 value = vec4(0.0, 0.0, 0.0, 1.0);
	if (entry.type == kStreamUnorm16 || entry.type == kStreamSnorm16)
	{
		value.xy = UnpackStream16(values.words[word], entry.type);
		if (entry.components > 2u)
		{
			vec2 high = UnpackStream16(values.words[word + 1u], entry.type);
			value.z = high.x;
			if (entry.components > 3u)
				value.w = high.y;
		}
	}
	else
	{
		for (uint component = 0u; component < entry.components; ++component)
			value[component] = uintBitsToFloat(values.words[word + component]);
	}
	return value;
}

vec2 FetchTexCoord(uvec2 table, uint set, uint vertex)
{
	vec4 dequant = VertexStreams(table).streams[set].dequant;
	return dequant.xy + dequant.zw * FetchStream(table, set, vertex).xy;
}

vec4 FetchColor(uvec2 table, uint set, uint vertex)
{
	return FetchStream(table, kVertexSets + set, vertex);
}

// The frame's instances: every draw is instanced, and an instance's transform and skin are here,
// found by gl_InstanceIndex, which counts from the draw's first instance. The C++ side is
// Render::GpuInstance (render/vulkan/FrameData.h).
struct Instance
{
	// Object space to render space.
	mat4 model;
	// x: where the instance's deformed vertices start in the frame's, y: 1 when it is deformed,
	// z: one more than its body's index in the frame's body list, 0 for none (frame.glsl), w: its
	// object ID, which the depth prepass writes (post.glsl's ObjectOutline).
	uvec4 skin;
	// A scale on the material's glow, by channel: rgb a tint, a the intensity's scale.
	vec4 emissiveScale;
	// What its meshlets are culled with (meshlet_cull.glsl): x the transform's largest scale, y its
	// cones (MeshletCones); z, as bits, its first of the meshlet check's (meshlets.glsl's MeshletKept).
	vec4 meshlet;
	// One more than the skin palette's matrix that holds its wrinkle regions' weights, 0 for none
	// (wrinkles.glsl).
	uint wrinkles;
	// The share of its pixels it draws, by the dither's value at each, from fadeFrom to fadeIn
	// (fade_in.glsl): how far it has faded in since it was first drawn, and for a level it is changing
	// from, the rest of what its new one leaves.
	float fadeIn;
	float fadeFrom;
	// How far its model's meshlets have cross-faded from the cut before its last pages came to the one
	// now (meshlet.mesh), 1 where they are not, and for a draw on the indexed path.
	float cutFade;
};

layout(std430, set = 0, binding = 11) readonly buffer Instances
{
	Instance instances[];
};

// The frame's deformed vertices, as the deform pass left them (deform.comp, frame.glsl): a deformed
// instance's own, at its model's vertex indices from where its skin.x says.
layout(std430, set = 0, binding = 17) readonly buffer DeformedVertices
{
	float deformedVertices[];
};

vec3 DeformedPosition(Instance instance, uint vertex)
{
	uint at = (instance.skin.x + vertex) * kDeformedVertexFloats;
	return vec3(deformedVertices[at], deformedVertices[at + 1u], deformedVertices[at + 2u]);
}

vec3 DeformedNormal(Instance instance, uint vertex)
{
	uint at = (instance.skin.x + vertex) * kDeformedVertexFloats + 3u;
	return vec3(deformedVertices[at], deformedVertices[at + 1u], deformedVertices[at + 2u]);
}

vec4 DeformedTangent(Instance instance, uint vertex)
{
	uint at = (instance.skin.x + vertex) * kDeformedVertexFloats + 6u;
	return vec4(
	    deformedVertices[at], deformedVertices[at + 1u], deformedVertices[at + 2u],
	    deformedVertices[at + 3u]);
}
