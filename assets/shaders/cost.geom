#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require

// The views of cost's geometry stage (docs/rendering.md, "The views of cost"), for what meshlet.mesh does not draw: each
// triangle as it came, with what it covers of the picture.

#include "cost.glsl"

layout(triangles) in;
layout(triangle_strip, max_vertices = 3) out;

invariant gl_Position;

layout(location = 1) flat in uint inObject[];
layout(location = 2) flat in float inSpread[];
layout(location = 10) in vec4 inTexCoordSets[][4];
layout(location = 1) flat out uint fragObject;
layout(location = 2) flat out float fragSpread;
layout(location = 10) out vec4 fragTexCoordSets[4];

void main()
{
	int covers = CostTriangle(gl_in[0].gl_Position, gl_in[1].gl_Position, gl_in[2].gl_Position);
	for (int corner = 0; corner < 3; ++corner)
	{
		gl_Position = gl_in[corner].gl_Position;
		gl_PrimitiveID = covers;
		fragObject = inObject[corner];
		fragSpread = inSpread[corner];
		fragTexCoordSets = inTexCoordSets[corner];
		EmitVertex();
	}
	EndPrimitive();
}
