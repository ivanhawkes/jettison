// What the pipeline knows of besides plain lights and clear air, nothing until a scene has any
// (PipelineCache::FitLights): lights with a shape or a picture, probes, decals, the scene's haze, a body's air
// over what stands in it, the haze's grid of light, a haze in a box, and fog placed by hand. The code for them takes registers from every pixel,
// and would have one a plain lamp
// lights cost a third more.

#ifndef JETTISON_FITS_GLSL
#define JETTISON_FITS_GLSL

const uint kFitsShapes = 1u << 0u;
const uint kFitsProbes = 1u << 1u;
const uint kFitsDecals = 1u << 2u;
const uint kFitsHaze = 1u << 3u;
const uint kFitsAir = 1u << 4u;
const uint kFitsShafts = 1u << 5u;
const uint kFitsHazeBox = 1u << 6u;
const uint kFitsFogs = 1u << 7u;
layout(constant_id = 5) const uint kFitsLights =
    kFitsShapes | kFitsProbes | kFitsDecals | kFitsHaze | kFitsAir | kFitsShafts | kFitsHazeBox | kFitsFogs;

#endif
