// The sun's light through a thin leaf, for a plant's surface and a leaf's (plant.frag, mesh.frag).

#ifndef JETTISON_THROUGH_GLSL
#define JETTISON_THROUGH_GLSL

// The least a leaf faces the sun by: it is lit on whichever of its sides does, and so none is dark all over.
const float kLeastFacing = 0.15;

// How narrowly the light through a leaf goes on the way it came, and how much brighter that is than what the leaf sends
// back, being all but its pigment's.
const float kThroughNarrow = 4.0;
const float kThroughBright = 2.5;

// How much brighter the sun is for a surface that lets the share given of it through, seen against it, over what it is.
// What comes through is then lit as the rest is, and shadowed with it. Its normal is turned to face the sun by the least.
// Front is how much the sun is on the side seen, which alone mirrors it.
float SunThrough(inout vec3 normal, vec3 renderPosition, vec3 toSun, float through, out float front)
{
	float facing = dot(normal, toSun);
	front = clamp(facing / kLeastFacing, 0.0, 1.0);
	normal = normalize(normal + toSun * max(kLeastFacing - facing, 0.0));
	facing = max(facing, kLeastFacing);
	float against = pow(max(dot(normalize(renderPosition), toSun), 0.0), kThroughNarrow);
	return through * kThroughBright * against / max(facing, 0.3);
}

#endif
