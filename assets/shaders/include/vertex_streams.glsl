#ifndef JETTISON_VERTEX_STREAMS_GLSL
#define JETTISON_VERTEX_STREAMS_GLSL

// A model's texture coordinate and colour sets, fetched by address (vertex pulling): its stream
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

#endif
