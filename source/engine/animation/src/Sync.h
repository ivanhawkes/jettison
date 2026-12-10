#pragma once

#include <cstddef>
#include <vector>

#include <jettison/animation/BlendSpace.h>
#include <jettison/animation/Clip.h>
#include <jettison/animation/Rig.h>

namespace Jettison::Animation
{
// A blend space's clips on a rig, kept in step (docs/characters.md, "Sync markers and clip speed"):
// for each sample, its clip, null for one the rig lacks, and its sync markers' times
// (kLeftFootEvent, kRightFootEvent) in the order of the group's, the first sample's with markers:
// from the marker of its first's name, round the clip. A clip with none, with other markers or with
// two at one moment has none here and follows the group in normalised time. A clip of no length is a
// held pose, sampled at its start, with no travel and no events.
struct SyncClip
{
	const Clip *pClip{nullptr};
	std::vector<float> markers;
};

// The group's segments, between one marker and the next round the lap, one for a group with none.
struct SyncGroup
{
	std::vector<SyncClip> clips;
	std::size_t segments{1};
};

SyncGroup MakeSyncGroup(const Rig &rig, const BlendSpace &space);

// The time in seconds the sample's clip plays at the phase, from 0 up to the group's segments: its
// marker of the phase's whole part and on into the segment after it by the fraction, or the phase's
// share of the lap for a clip with no markers. Exactly the marker's own time at a whole phase.
float SyncTime(const SyncGroup &group, std::size_t sample, float phase);
} // namespace Jettison::Animation
