#version 450
#extension GL_GOOGLE_include_directive : require

#include "colour.glsl"
#include "frame.glsl"
#include "post.glsl"
#include "tonemap.glsl"

// The resolved HDR target, linear light; the bloom chain's top level, which holds every level's
// light (post.glsl's ApplyBloom); the stencil, where post-processing leaves a pixel alone; and the
// colour grade's tables, from the display's encoded colours to the graded ones (render/ColourGrade.h):
// the scene's grade blended from, and the one it blends to; depth of field's blur, at half size
// (depth_of_field.frag), and the resolved depth it is mixed in by; and a sequence's own grade.
layout(set = 1, binding = 0) uniform sampler2D hdrColor;
layout(set = 1, binding = 1) uniform sampler2D bloom;
layout(set = 1, binding = 2) uniform usampler2D stencil;
layout(set = 1, binding = 3) uniform sampler3D gradeFrom;
layout(set = 1, binding = 4) uniform sampler3D grade;
layout(set = 1, binding = 5) uniform sampler2D depthOfField;
layout(set = 1, binding = 6) uniform sampler2D sceneDepth;
layout(set = 1, binding = 7) uniform sampler3D sequenceGrade;

layout(push_constant) uniform Output
{
	// A colour over the scene and how much of it, from 0 to 1: a jump's effect.
	vec4 fade;
	// x: the exposure, y: the bloom's strength, 0 for none; z: 1 when the swapchain is UNORM and this
	// pass has to do the sRGB encoding itself; w: the strength of the grade blended to, 0 for none.
	vec4 settings;
	// x: the letterbox's bars, each a share of the frame's height; y: the strength of the grade blended
	// from, 0 for none; z: the share of the grade blended to in the mix, 1 for all of it.
	vec4 frame;
	// Depth of field: x the focus in metres, y the f-number, z how much of it is shown, 0 for none.
	vec4 lens;
	// A sequence's own grade: x its strength, y its weight over the scene's, 0 for none.
	vec4 sequenceGrade;
} outputSettings;

layout(location = 0) in vec2 fragUv;
layout(location = 0) out vec4 outColor;

const uint kStencilUnprocessed = 4u;
// The debug view (frame.counts.y, Render::DebugView::Linear) that shows the exposed scene clamped, with
// no tonemap, for comparing with another renderer's frame.
const uint kDebugViewLinear = 6u;

void main()
{
	vec3 scene = texture(hdrColor, fragUv).rgb;
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	float strength = outputSettings.settings.y;
	float lensShown = outputSettings.lens.z;
	if ((strength > 0.0 || lensShown > 0.0) &&
	    (texelFetch(stencil, pixel, 0).r & kStencilUnprocessed) == 0u)
	{
		// The blur by this pixel's own circle, so an edge in focus is as sharp as the frame's.
		if (lensShown > 0.0)
		{
			float verticalScale = frame.projection[1][1];
			vec3 lens = DofLens(
			    outputSettings.lens.y, outputSettings.lens.x, verticalScale, frame.clusterTile.w);
			float radius = DofRadius(texelFetch(sceneDepth, pixel, 0).r, frame.clusterDepth.x, lens);
			scene = mix(scene, texture(depthOfField, fragUv).rgb, DofBlend(radius) * lensShown);
		}
		if (strength > 0.0)
			scene = ApplyBloom(scene, texture(bloom, fragUv).rgb, strength);
	}
	vec3 exposed = max(scene * outputSettings.settings.x, vec3(0.0));
	bool linear = frame.counts.y == kDebugViewLinear;
	vec3 display = clamp(linear ? exposed : TonemapPbrNeutral(exposed), 0.0, 1.0);
	// Graded as the display shows it, encoded, as a grading tool grades a screenshot.
	float gradeStrength = outputSettings.settings.w;
	float gradeFromStrength = outputSettings.frame.y;
	float gradeMix = outputSettings.frame.z;
	float sequenceStrength = outputSettings.sequenceGrade.x;
	float sequenceWeight = outputSettings.sequenceGrade.y;
	if (gradeStrength > 0.0 || gradeFromStrength > 0.0 || sequenceWeight > 0.0)
	{
		vec3 encoded = LinearToSrgb(display);
		vec3 shown = encoded;
		if (gradeStrength > 0.0)
			shown = mix(
			    encoded,
			    texture(grade, LutCoordinate(encoded, float(textureSize(grade, 0).x))).rgb,
			    gradeStrength);
		// Over a blend, the colour the grade blended from gave, with none a grade of strength 0.
		if (gradeMix < 1.0)
		{
			vec3 from = encoded;
			if (gradeFromStrength > 0.0)
				from = mix(
				    encoded,
				    texture(gradeFrom, LutCoordinate(encoded, float(textureSize(gradeFrom, 0).x))).rgb,
				    gradeFromStrength);
			shown = mix(from, shown, gradeMix);
		}

		// A sequence's grade over the scene's, which goes on blending under it.
		if (sequenceWeight > 0.0)
		{
			vec3 own = encoded;
			float sequenceSize = float(textureSize(sequenceGrade, 0).x);
			if (sequenceStrength > 0.0)
				own = mix(
				    encoded, texture(sequenceGrade, LutCoordinate(encoded, sequenceSize)).rgb,
				    sequenceStrength);
			shown = mix(shown, own, sequenceWeight);
		}
		display = SrgbToLinear(clamp(shown, 0.0, 1.0));
	}
	display = mix(display, outputSettings.fade.rgb, outputSettings.fade.a);
	// Whole rows, so a bar's edge is the same on every frame of a sequence that holds it.
	float height = float(textureSize(hdrColor, 0).y);
	float bar = floor(outputSettings.frame.x * height + 0.5);
	if (gl_FragCoord.y < bar || gl_FragCoord.y > height - bar)
		display = vec3(0.0);
	outColor = vec4(outputSettings.settings.z != 0.0 ? LinearToSrgb(display) : display, 1.0);
}
