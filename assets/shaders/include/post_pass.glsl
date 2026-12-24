// A full-screen post pass's push constants (Renderer::RecordFullscreen): the pass's own values in
// parameters and more, which each pass that reads them says the meaning of.

#ifndef JETTISON_POST_PASS_GLSL
#define JETTISON_POST_PASS_GLSL

layout(push_constant) uniform Post
{
	vec4 parameters;
	vec4 more;
} post;

#endif
