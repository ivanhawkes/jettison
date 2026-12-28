// Which of the ground's materials show at a place (docs/terrain.md, "The paint"): the arithmetic of
// ground.glsl's blend, which the cook runs too (source/tools/cook/FarGround.cpp), so that the colour it makes of
// ground far off is what is drawn of it near. In the subset of GLSL that GLM also accepts, where an array
// is handed on by its address and inout is defined as nothing.

#ifndef JETTISON_GROUND_BLEND_GLSL
#define JETTISON_GROUND_BLEND_GLSL

const uint kGroundMaterials = 8u;

// The most that are blended at a place, and room for the next.
const uint kGroundMost = 4u;
const uint kGroundKept = kGroundMost + 1u;

// How far under the highest of what lies at a place another still shows, as a share of the relief there: less
// is a harder line between two materials, and at one they fade into each other.
const float kGroundBand = 0.2f;

// The same where nothing there has any relief, in metres: next to none, and then they fade.
const float kGroundLeastBand = 1.0e-4f;

// The most that a map laid over the ground multiplies a material's colour by, past which the grain of a dark one
// would be all that is seen; and the least mean that is divided by.
const float kGroundMostTint = 8.0f;
const float kGroundLeastMean = 1.0e-3f;

// By how much a material of that mean is multiplied under a map laid over it, given the map's colour times how
// much it covers, and that: so that where it covers whole, the material's mean is its colour, whatever lies there.
vec3 LaidTint(vec4 laid, vec3 mean)
{
	return vec3(1.0f - laid.a) + min(
	                                 vec3(laid) / max(mean, vec3(kGroundLeastMean)),
	                                 vec3(kGroundMostTint * laid.a));
}

// The strongest materials by their weights, strongest first, and their shares, which add up to one: the next
// one's weight is taken from each, so that one that loses its place among them has faded out by then.
void KeepStrongest(
    float weights[kGroundMaterials], uint count, uint blended, inout uint chosen[kGroundKept],
    inout float shares[kGroundKept])
{
	for (uint index = 0u; index < kGroundKept; ++index)
	{
		chosen[index] = 0u;
		shares[index] = 0.0f;
	}
	for (uint material = 0u; material < count; ++material)
	{
		uint moved = material;
		float weight = weights[material];
		for (uint index = 0u; index <= blended; ++index)
			if (weight > shares[index])
			{
				float lesser = shares[index];
				uint its = chosen[index];
				shares[index] = weight;
				chosen[index] = moved;
				weight = lesser;
				moved = its;
			}
	}
	float next = shares[blended];
	float whole = 0.0f;
	for (uint index = 0u; index < blended; ++index)
	{
		shares[index] -= next;
		whole += shares[index];
	}

	// All as strong as the next: any of them will do.
	if (whole <= 0.0f)
		shares[0] = whole = 1.0f;
	for (uint index = 0u; index < blended; ++index)
		shares[index] /= whole;
}

// How much of each shows, given how high each is there, in metres with its surface at nought, and the relief
// there, theirs by their shares. Each is lifted by its share of the relief, so the stronger comes to the top, its
// high places first (Mishkinis, "Advanced Terrain Texture Splatting"). Its share weighs what shows too, or one
// of next to none would have its highest stones stand in full.
void ShowHighest(
    float heights[kGroundMost], float shares[kGroundKept], float relief, uint blended,
    inout float shown[kGroundMost])
{
	float top = -1.0e9f;
	for (uint index = 0u; index < blended; ++index)
		if (shares[index] > 0.0f)
			top = max(top, heights[index] + relief * shares[index]);
	float band = max(relief * kGroundBand, kGroundLeastBand);
	for (uint index = 0u; index < blended; ++index)
		shown[index] =
		    shares[index] * max(heights[index] + relief * shares[index] - top + band, 0.0f);
}

#endif
