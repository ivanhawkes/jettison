// The deform pass's workgroup (deform.comp), one invocation a vertex: Render::kDeformGroupSize, which
// the renderer dispatches by and compiles this beside.

#ifndef JETTISON_DEFORM_GLSL
#define JETTISON_DEFORM_GLSL

const uint kDeformGroupSize = 64u;

#endif
