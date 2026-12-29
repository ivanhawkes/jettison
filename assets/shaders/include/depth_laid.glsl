#ifndef JETTISON_DEPTH_LAID_GLSL
#define JETTISON_DEPTH_LAID_GLSL

// The surface's depth is the prepass's (PipelineCache.h's kDepthLaidConstant), which faded it out already and left what the
// passes between know of it.
layout(constant_id = 1) const bool kDepthLaid = false;

#endif
