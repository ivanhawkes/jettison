// The level of detail a sampler takes for a footprint whose two axes span these texels, filtering
// with at most `anisotropy` (the Vulkan specification's level-of-detail operation, before its bias and
// clamps): the longer axis over as many taps as the axes' ratio, no more than the anisotropy. Written
// in the subset of GLSL that GLM also accepts, so the render suite runs it.

#ifndef JETTISON_TEXTURE_LOD_GLSL
#define JETTISON_TEXTURE_LOD_GLSL

float FootprintLod(vec2 texelsDx, vec2 texelsDy, float anisotropy)
{
	float alongX = length(texelsDx);
	float alongY = length(texelsDy);
	float longer = max(alongX, alongY);
	return log2(longer / min(longer / min(alongX, alongY), anisotropy));
}

#endif
