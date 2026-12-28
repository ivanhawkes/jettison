// The light of a heat in a particle's sheet (docs/rendering-effects.md, "The colour of fire"), by its material's ramps.
// After material_block.glsl and particle_sheet.glsl.

#ifndef JETTISON_PARTICLE_HEAT_GLSL
#define JETTISON_PARTICLE_HEAT_GLSL

// The light of a heat, by the ramp whose first of its even heats is given.
vec3 HeatLight(uint material, uint ramp, float heat)
{
	float at = clamp(heat, 0.0, 1.0) * float(kParticleHeatSteps - 1u);
	uint first = min(uint(at), kParticleHeatSteps - 2u);
	return mix(
	    MaterialParameterOf(material, ramp + first).rgb, MaterialParameterOf(material, ramp + first + 1u).rgb,
	    at - float(first));
}

#endif
