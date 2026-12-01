#include <jettison/animation/Playback.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include <glm/gtc/constants.hpp>

namespace Jettison::Animation
{
namespace
{
// The events between from and to, each end included or not, in the order met going from one to
// the other.
void Cross(
    const Clip &clip, float from, float to, bool includeFrom, bool includeTo,
    std::vector<std::size_t> &crossed)
{
	const std::size_t count = clip.events.size();
	const auto within = [&](float time)
	{
		const float low = std::min(from, to);
		const float high = std::max(from, to);
		if (time < low || time > high)
			return false;
		if (time == from && !includeFrom)
			return false;
		return time != to || includeTo;
	};
	if (to >= from)
	{
		for (std::size_t index = 0; index < count; ++index)
			if (within(clip.events[index].time))
				crossed.push_back(index);
	}
	else
		for (std::size_t index = count; index-- > 0;)
			if (within(clip.events[index].time))
				crossed.push_back(index);
}


// Whether the pose is of the rig's shape, so it can blend with the rig's: a player's first pose is
// empty, and a rig read again may have other nodes or shapes.
bool Fits(const Rig &rig, const Pose &pose)
{
	if (pose.nodes.size() != rig.nodes.size() || pose.weights.size() != rig.meshes.size())
		return false;
	for (std::size_t mesh = 0; mesh < rig.meshes.size(); ++mesh)
		if (pose.weights[mesh].size() != rig.meshes[mesh].weights.size())
			return false;
	return true;
}


// The clip's pose at the time, or the rest with nothing covered for no clip.
void SampleOrRest(const Rig &rig, const Clip *pClip, float time, Pose &pose)
{
	if (pClip != nullptr)
		rig.SampleClip(*pClip, time, pose);
	else
		rig.RestPose(pose);
}
} // namespace


void AdvanceRotation(RotationAnimationComponent &animation, float frameTime)
{
	animation.angle =
	    std::fmod(animation.angle + animation.rotationSpeed * frameTime, glm::two_pi<float>());
}


void AdvancePlayer(AnimationPlayerComponent &player, float duration, float frameTime)
{
	if (!player.playing || duration <= 0.0f)
		return;
	player.time += frameTime * player.playbackSpeed;
	if (player.looping)
		player.time = std::fmod(std::max(player.time, 0.0f), duration);
	else
		player.time = std::clamp(player.time, 0.0f, duration);
}


float AdvanceClip(
    const Clip &clip, float time, float delta, bool looping, std::vector<std::size_t> &crossed)
{
	const float duration = clip.duration;
	if (!(duration > 0.0f) || !std::isfinite(time))
		return 0.0f;
	if (looping)
	{
		time = std::fmod(time, duration);
		if (time < 0.0f)
			time += duration;
	}
	else
		time = std::clamp(time, 0.0f, duration);
	if (delta == 0.0f || !std::isfinite(delta))
		return time;

	if (!looping)
	{
		const float to = std::clamp(time + delta, 0.0f, duration);

		// The end reached includes the event there; anywhere short of it, the next advance has it.
		const bool reachedEnd = delta > 0.0f ? to == duration : to == 0.0f;
		if (to != time)
			Cross(clip, time, to, true, reachedEnd, crossed);
		return to;
	}

	if (std::abs(delta) >= duration)
	{
		// Passed over more than once: each event once, in the order met from where the clip was.
		const float end = delta > 0.0f ? duration : 0.0f;
		const float start = delta > 0.0f ? 0.0f : duration;
		Cross(clip, time, end, true, true, crossed);
		Cross(clip, start, time, true, false, crossed);
		const float to = std::fmod(time + delta, duration);
		return to < 0.0f ? to + duration : to;
	}
	const float to = time + delta;
	if (to >= 0.0f && to < duration)
	{
		Cross(clip, time, to, true, false, crossed);
		return to;
	}

	// Wrapped once, through the end and the start, which are one moment.
	if (delta > 0.0f)
	{
		Cross(clip, time, duration, true, true, crossed);
		Cross(clip, 0.0f, to - duration, true, false, crossed);
		return to - duration;
	}
	Cross(clip, time, 0.0f, true, true, crossed);
	Cross(clip, duration, to + duration, true, false, crossed);
	return to + duration;
}


void PosePlayer(const Rig &rig, AnimationPlayerComponent &player, float frameTime)
{
	const Clip *pClip = player.clipName.empty() ? nullptr : FindClip(rig.clips, player.clipName);
	if (player.clipName != player.posedClip)
	{
		std::swap(player.fadeFrom, player.pose);
		player.fadeLength = std::max(player.fadeTime, 0.0f);
		player.fadeLeft = player.fadeLength;
		player.posedClip = player.clipName;
	}
	AdvancePlayer(player, pClip == nullptr ? 0.0f : pClip->duration, frameTime);
	player.fadeLeft = std::max(player.fadeLeft - frameTime, 0.0f);
	if (!(player.fadeLeft > 0.0f) || !Fits(rig, player.fadeFrom))
	{
		player.fadeLeft = 0.0f;
		SampleOrRest(rig, pClip, player.time, player.pose);
		return;
	}
	Pose sampled;
	SampleOrRest(rig, pClip, player.time, sampled);
	const float from = player.fadeLeft / player.fadeLength;
	const std::array<WeightedPose, 2> poses{{{&player.fadeFrom, from, 0}, {&sampled, 1.0f - from, 1}}};
	BlendPoses(poses, player.pose);
}


bool AtRest(const AnimationPlayerComponent &player)
{
	return player.clipName.empty() && player.posedClip.empty() && !(player.fadeLeft > 0.0f);
}


void PoseRig(
    const Rig &rig, AnimationPlayerComponent *pPlayer, AnimationLayersComponent *pLayers,
    const ShapeWeightsComponent *pShapeWeights, float frameTime, SkeletonComponent &skeleton)
{
	rig.RestPose(skeleton.pose);
	if (pPlayer != nullptr)
	{
		PosePlayer(rig, *pPlayer, frameTime);
		ApplyLayer(pPlayer->pose, 1.0f, {}, skeleton.pose);
	}
	if (pLayers != nullptr)
	{
		std::vector<std::uint8_t> mask;
		for (AnimationLayer &layer : pLayers->layers)
		{
			PosePlayer(rig, layer.player, frameTime);
			rig.JointMask(layer.joints, mask);
			ApplyLayer(layer.player.pose, layer.weight, mask, skeleton.pose);
		}
	}
	rig.MeshPoses(skeleton.pose, skeleton.meshes, pShapeWeights);
}
} // namespace Jettison::Animation
