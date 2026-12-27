// What a pipeline's fragment stage reads of what its vertices hand it (docs/rendering.md, "Drawing meshlets"),
// as bits. A vertex costs by how much it hands on, whether or not a pixel comes of it, and the driver leaves
// out what no stage reads, so what a material is sure not to need is not read. Render::RenderState's reads,
// which Geometry::VertexReads finds for a material on a mesh, is of these.

#ifndef JETTISON_VERTEX_READS_GLSL
#define JETTISON_VERTEX_READS_GLSL

// The colour, white where it is not read.
const uint kReadsColour = 1u;
// The texture coordinate sets past the first.
const uint kReadsSets = 2u;
// The instance's scale on its glow, for a material that glows.
const uint kReadsGlow = 4u;
const uint kReadsTangent = 8u;
// The prepass's: where a soft shadow's ray may leave the surface.
const uint kReadsLeave = 16u;
const uint kReadsAll = 31u;

#ifndef __cplusplus
layout(constant_id = 4) const uint kVertexReads = kReadsAll;
#endif

#endif
