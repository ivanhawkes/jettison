// What the depth prepass's vertices hand its pixels of the instance they are of, in one uint: a vertex costs by how
// much it hands on (docs/rendering.md, "Drawing meshlets"). Of most it is all there is to know, the object ID and how
// many frames of history it may keep. Of one that is fading, or whose ID is longer for its outline, it is where the
// instance is, and the pixels read the rest there.

#ifndef JETTISON_PREPASS_INSTANCE_GLSL
#define JETTISON_PREPASS_INSTANCE_GLSL

#include "instance.glsl"
#include "meshlet_cull.glsl"

// The object ID's bits, with the frames above them; or, by the highest bit, the instance's place in the frame's, with
// the cuts its meshlet is in above that.
const uint kPrepassObjectBits = 16u;
const uint kPrepassLooksUp = 1u << 31u;
const uint kPrepassPlaceBits = 29u;
const uint kPrepassCuts = 3u;

uint PrepassInstanceOf(uint object, float frames)
{
	return object | (uint(frames) << kPrepassObjectBits);
}

uint PackPrepassInstance(uint place, Instance instance, uint cuts, float frames)
{
	vec2 share = CutShare(vec2(instance.fadeFrom, instance.fadeIn), instance.cutFade, cuts);
	bool whole = share.x <= 0.0 && share.y >= 1.0;
	return whole && instance.skin.w < (1u << kPrepassObjectBits) ? PrepassInstanceOf(instance.skin.w, frames)
	                                                             : kPrepassLooksUp | (cuts << kPrepassPlaceBits) | place;
}

bool PrepassLooksUp(uint packed)
{
	return (packed & kPrepassLooksUp) != 0u;
}

uint PrepassPlace(uint packed)
{
	return packed & ((1u << kPrepassPlaceBits) - 1u);
}

uint PrepassObject(uint packed)
{
	return PrepassLooksUp(packed) ? instances[PrepassPlace(packed)].skin.w
	                              : packed & ((1u << kPrepassObjectBits) - 1u);
}

// The share of the dither's range it draws (fade_in.glsl).
vec2 PrepassShare(uint packed)
{
	if (!PrepassLooksUp(packed))
		return vec2(0.0, 1.0);
	uint place = PrepassPlace(packed);
	return CutShare(
	    vec2(instances[place].fadeFrom, instances[place].fadeIn), instances[place].cutFade,
	    (packed >> kPrepassPlaceBits) & kPrepassCuts);
}

#ifdef JETTISON_MOTION_GLSL
float PrepassFrames(uint packed)
{
	return PrepassLooksUp(packed) ? motions[PrepassPlace(packed)].frames : float(packed >> kPrepassObjectBits);
}
#endif

#endif
