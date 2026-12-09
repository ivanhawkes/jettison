// A full-screen post pass's push constants (Renderer::RecordFullscreen): the pass's own values in
// parameters, which each pass says the meaning of, and a second vector, unused.

#ifndef JETTISON_POST_PASS_GLSL
#define JETTISON_POST_PASS_GLSL

layout(push_constant) uniform Post
{
	vec4 parameters;
	vec4 unused;
} post;

#endif
