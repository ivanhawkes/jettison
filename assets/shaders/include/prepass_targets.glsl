// What the depth prepass leaves for the passes that read it at sample zero: its depth, normals and object
// IDs, multisampled, or of one sample a pixel under temporal anti-aliasing, for which a program that reads
// them is built again with SINGLE_SAMPLE (Render::kSingleSampleSuffix). texelFetch's last argument is the
// sample of the one and the level of the other, so 0 reads either.

#ifndef JETTISON_PREPASS_TARGETS_GLSL
#define JETTISON_PREPASS_TARGETS_GLSL

#ifdef SINGLE_SAMPLE
#define PrepassTarget sampler2D
#define PrepassSamples(target) 1
#define PrepassSize(target) textureSize(target, 0)
#else
#define PrepassTarget sampler2DMS
#define PrepassSamples(target) textureSamples(target)
#define PrepassSize(target) textureSize(target)
#endif

#endif
