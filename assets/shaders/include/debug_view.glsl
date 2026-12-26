// What the lit programs and the output pass show, by frame.counts.y: Render::DebugView's values,
// which the renderer compiles this beside. The lit surface, the lights-per-cluster heat map, the shadow
// cascade each surface selects, the ambient access it is shaded with, or its normal; each wrinkle
// map's weight as red, green and blue, which mesh's WRINKLES variant shows itself; and the exposed
// scene clamped with no tonemap (output.frag), for comparing with another renderer's frame; what
// rays are traced against, which rays_view.frag draws over the shaded scene; how many rays each
// surface traces for the local lights' shadows; how far each pixel moved over the last frame, which
// temporal.frag shows; and the share of the sun each surface's shadow lets reach it.

#ifndef JETTISON_DEBUG_VIEW_GLSL
#define JETTISON_DEBUG_VIEW_GLSL

const uint kDebugViewShaded = 0u;
const uint kDebugViewClusterHeat = 1u;
const uint kDebugViewShadowCascades = 2u;
const uint kDebugViewAmbientAccess = 3u;
const uint kDebugViewNormals = 4u;
const uint kDebugViewWrinkles = 5u;
const uint kDebugViewLinear = 6u;
const uint kDebugViewRays = 7u;
const uint kDebugViewShadowRays = 8u;
const uint kDebugViewMotion = 9u;
const uint kDebugViewSunShadow = 10u;

#endif
