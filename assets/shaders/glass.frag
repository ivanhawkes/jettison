#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#ifdef RAY_QUERY
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_ray_query : require
#define REFLECTIONS
#endif

#include "alpha_test.glsl"
#include "draw.glsl"
#include "fade_in.glsl"
#include "frame.glsl"
#include "hazed.glsl"
#include "material.glsl"
#ifdef RAY_QUERY
#include "normal_map.glsl"
#include "vertex_streams.glsl"
#include "rays.glsl"
#endif
#include "lighting.glsl"
#include "mesh_tex_coords.glsl"

// Glass (docs/rendering-effects.md, "Transparency"): a thin dielectric pane, a canopy or a window, drawn
// in the transparent pass. Its surface reflects as any dielectric does, through the one lighting
// include, with no diffuse lobe: the sun's highlight, the clusters' lights and the environment. What
// it does not reflect it lets through, tinted, as the second output, which BlendMode::Transmissive
// multiplies what is behind it by, by colour; nothing bends on its way through. A sheet of the mesh is a
// whole pane, both of its surfaces, and is drawn from either side, with its normal turned to the camera: so a
// canopy is two panes from outside and one from inside, and since each pane's light is added and what
// is behind multiplied, the order of the two changes only how much of the far one's reflection the
// near one tints. Its vertex stage is mesh.vert, built as glass.vert.
const uint kTintTexture = 0u;

// rgb: what it lets through at normal incidence, by colour, multiplied by the texture.
const uint kTint = 0u;
// x: perceptual roughness, frosted the rougher.
const uint kSurface = 1u;
// rgb: colour, a: luminance in nits: light from within it, a lit display or a frame's glow.
const uint kEmissive = 2u;
// x: the roughness its reflections are traced up to (reflections.glsl).
const uint kReflectionRoughness = 3u;

layout(location = 0) in vec4 fragColor;
layout(location = 2) in vec3 fragNormal;
layout(location = 3) in vec3 fragRenderPosition;
layout(location = 9) flat in vec4 fragEmissiveScale;
// The share of the dither's range the draw draws (fade_in.glsl): a pane fades by the dither the
// opaque draws do, so a model of glass and other materials fades in as one.
layout(location = 14) flat in vec2 fragFade;
#ifdef RAY_QUERY
layout(location = 1) in vec2 fragRayLeave;
#endif

#ifdef LENS_LAYER
#include "lens_layer.glsl"
#else
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outThrough;
#endif

void main()
{
	vec3 normal = normalize(fragNormal);
	if (!gl_FrontFacing)
		normal = -normal;
#ifdef RAY_QUERY
	LeaveSurface(fragRenderPosition, fragNormal, fragRayLeave);
#endif
	Surface surface =
	    Surface(vec3(0.0), 0.0, clamp(MaterialParameter(kSurface).x, 0.0, 1.0));
#ifdef RAY_QUERY
	Mirror(MaterialParameter(kReflectionRoughness).x, 1.0, normal, normal);
#endif
	vec3 reflected = ShadeTransparentSurface(surface, normal, fragRenderPosition);
	vec3 reflectance = SpecularReflectance(surface, normal, fragRenderPosition);

	// A pane's two surfaces send back 2r / (1 + r) where one sends back r, by all the light goes between them.
	vec3 bothSurfaces = 2.0 / (1.0 + reflectance);
	reflected *= bothSurfaces;
	reflectance *= bothSurfaces;
	vec3 tint = MaterialParameter(kTint).rgb *
	            MaterialTexture(kTintTexture, MaterialTexCoord(kTintTexture)).rgb;
	vec4 emissive = MaterialParameter(kEmissive) * fragEmissiveScale;
	vec3 light = reflected + Exposed(emissive.rgb * emissive.a);
#ifdef LENS_LAYER
	// By what it shows of itself, and not by its tint: what is seen through dark glass is still what is behind it.
	LayLens(gl_FragCoord.z, light, LaidOver(reflectance));
#else
	vec3 through = tint * (vec3(1.0) - reflectance);
	if (kHazed)
		light = Hazed(VeilTo(fragRenderPosition), light, through);
	outColor = vec4(light, LaidOver(light));
	outThrough = vec4(through, 1.0);
#endif
	if (FadedOut(fragFade))
		discard;
}
