// What a pane leaves of a light that comes through it (docs/rendering.md, "Coloured shadows"): by the ray that meets it,
// or, for one whose material reads no texture and no vertex's colour, worked out once a frame by the processor and kept
// in its geometry's record, where a ray has it with nothing else read.
//
// It is written in the subset of GLSL that GLM also compiles as C++, as brdf.glsl is.

#ifndef JETTISON_PANES_GLSL
#define JETTISON_PANES_GLSL

// The parameters and slots it is read by, of mesh.program.yaml's layout; glass has its tint where mesh has its base
// colour, and none of the rest.
const uint kPaneColour = 0u;
const uint kPaneTransmission = 10u;
const uint kPaneThickness = 11u;
const uint kPaneVolume = 12u;
const uint kPaneAlphaBlend = 17u;
const uint kPaneAlphaTest = 18u;
const uint kPaneDoubleSided = 19u;
const uint kPaneColourTexture = 0u;
const uint kPaneTransmissionTexture = 12u;

// A geometry's materialOffset (rays.glsl's RayGeometry) that is no block's place but a pane's tint, a byte a colour, and
// whether it tints from both sides.
const uint kPlainPane = 0x80000000u;
const uint kPlainPaneBothFaces = 0x40000000u;

uint PackPane(vec3 tint, bool bothFaces)
{
	return packUnorm4x8(vec4(tint, 0.0f)) | kPlainPane | (bothFaces ? kPlainPaneBothFaces : 0u);
}

#ifndef __cplusplus
vec3 UnpackPane(uint packed)
{
	return vec3(unpackUnorm4x8(packed));
}
#endif

// The share of the light by colour that comes through a surface of a colour, which covers so much of what is behind it
// and transmits so much of the light on it, over a way through its volume (KHR_materials_volume's colour and distance).
vec3 PaneThrough(vec3 colour, float covers, float transmission, vec4 volume, float thickness)
{
	vec3 through = vec3(0.0f);
	if (transmission > 0.0f)
	{
		through = colour * transmission;
		float depths = thickness / volume.w;
		if (depths > 0.0f)
			through *= pow(vec3(volume), vec3(depths));
	}
	return mix(vec3(1.0f), through, covers);
}

#endif
