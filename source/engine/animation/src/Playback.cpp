#include <jettison/animation/Playback.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

#include <glm/gtc/constants.hpp>

#include <jettison/core/Assert.h>
#include <jettison/geometry/GltfFile.h>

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


// Calls visit with the tag's parents, shortest first, then the tag.
template <typename Visit> void ForEachLevel(std::string_view tag, Visit &&visit)
{
	for (std::size_t dot = tag.find('.'); dot != std::string_view::npos; dot = tag.find('.', dot + 1))
		visit(tag.substr(0, dot));
	visit(tag);
}


float Value(const ControlFade &fade)
{
	return fade.left > 0.0f ? glm::mix(fade.to, fade.from, fade.left / fade.length) : fade.to;
}


// From where the fade has the value now, to the value given over length seconds.
void Start(ControlFade &fade, float to, float length)
{
	fade.from = Value(fade);
	fade.to = to;
	fade.length = length;
	fade.left = length;
}


void Advance(ControlFade &fade, float frameTime)
{
	fade.left = std::max(fade.left - frameTime, 0.0f);
}
} // namespace


void AdvanceRotation(RotationAnimationComponent &animation, float frameTime)
{
	animation.angle =
	    std::fmod(animation.angle + animation.rotationSpeed * frameTime, glm::two_pi<float>());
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


void PosePlayer(
    const Rig &rig, AnimationPlayerComponent &player, float frameTime,
    std::vector<std::string> *pEvents)
{
	const Clip *pClip = player.clipName.empty() ? nullptr : FindClip(rig.clips, player.clipName);
	if (player.clipName != player.posedClip)
	{
		std::swap(player.fadeFrom, player.pose);
		player.fadeLength = std::max(player.fadeTime, 0.0f);
		player.fadeLeft = player.fadeLength;
		player.posedClip = player.clipName;
	}
	if (pClip != nullptr && player.playing)
	{
		std::vector<std::size_t> crossed;
		player.time =
		    AdvanceClip(*pClip, player.time, frameTime * player.playbackSpeed, player.looping, crossed);
		if (pEvents != nullptr)
			for (const std::size_t event : crossed)
				pEvents->push_back(pClip->events[event].name);
	}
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


void HoldTag(AnimationTagsComponent &tags, std::string_view tag)
{
	JETTISON_ASSERT(IsTag(tag));
	if (const auto held = tags.tags.find(tag); held != tags.tags.end())
		++held->second;
	else
		tags.tags.emplace(tag, 1);
	ForEachLevel(tag, [&](std::string_view level) { ++tags.held[Core::StringId{level}.Hash()]; });
}


bool ReleaseTag(AnimationTagsComponent &tags, std::string_view tag)
{
	const auto held = tags.tags.find(tag);
	if (held == tags.tags.end())
		return false;
	if (--held->second == 0)
		tags.tags.erase(held);
	ForEachLevel(
	    tag,
	    [&](std::string_view level)
	    {
		    const auto count = tags.held.find(Core::StringId{level}.Hash());
		    if (--count->second == 0)
			    tags.held.erase(count);
	    });
	return true;
}


bool HasTag(const AnimationTagsComponent &tags, Core::StringId query)
{
	return tags.held.contains(query.Hash());
}


void RunControl(
    const ControlFile &file, std::uint32_t revision, const AnimationTagsComponent *pTags,
    AnimationControlComponent &control, float frameTime)
{
	if (revision != control.revision || control.layers.size() != file.layers.size() ||
	    control.shapes.size() != file.shapes.size())
	{
		control.revision = revision;
		control.started = false;
		control.layers.assign(file.layers.size(), {});
		for (std::size_t index = 0; index < file.layers.size(); ++index)
		{
			control.layers[index].layer.joints = file.layers[index].joints;
			control.layers[index].layer.shapes = file.layers[index].shapes;
		}
		control.shapes.assign(file.shapes.size(), {});
		for (std::size_t index = 0; index < file.shapes.size(); ++index)
			control.shapes[index].name = file.shapes[index];
	}
	const bool cut = !control.started;
	control.started = true;

	const auto has = [&](Core::StringId tag) { return pTags != nullptr && HasTag(*pTags, tag); };
	std::vector<std::uint8_t> holds(file.rules.size());
	for (std::size_t index = 0; index < file.rules.size(); ++index)
	{
		const ControlRule &rule = file.rules[index];
		holds[index] = std::ranges::all_of(rule.all, has) &&
		               (rule.any.empty() || std::ranges::any_of(rule.any, has)) &&
		               std::ranges::none_of(rule.none, has);
	}

	// The fade into the rule that wins, or out of the one that held, which is there when none wins.
	const auto fadeOf = [&](std::size_t to, std::size_t from)
	{ return cut ? 0.0f : file.rules[to != kNoRule ? to : from].fade; };
	for (std::size_t index = 0; index < control.layers.size(); ++index)
	{
		ControlLayer &state = control.layers[index];
		std::size_t winner = kNoRule;
		for (std::size_t rule = 0; rule < file.rules.size() && winner == kNoRule; ++rule)
			if (holds[rule] != 0 && file.rules[rule].layer == index)
				winner = rule;
		if (winner != state.rule)
		{
			const float fade = fadeOf(winner, state.rule);
			AnimationPlayerComponent &player = state.layer.player;
			const std::string &clip = winner != kNoRule ? file.rules[winner].clip : std::string{};
			if (player.clipName != clip)
			{
				player.clipName = clip;
				player.time = 0.0f;
			}
			player.fadeTime = fade;
			if (winner != kNoRule)
			{
				player.playbackSpeed = file.rules[winner].speed;
				player.looping = file.rules[winner].loop;
			}
			Start(
			    state.weight, winner != kNoRule ? file.rules[winner].weight : Value(state.weight),
			    state.rule != kNoRule ? fade : 0.0f);
			state.rule = winner;
		}
		Advance(state.weight, frameTime);
		state.layer.weight = Value(state.weight);
	}
	for (std::size_t index = 0; index < control.shapes.size(); ++index)
	{
		ControlShape &state = control.shapes[index];
		std::size_t winner = kNoRule;
		float weight = 0.0f;
		for (std::size_t rule = 0; rule < file.rules.size() && winner == kNoRule; ++rule)
		{
			if (holds[rule] == 0)
				continue;
			const auto &shapes = file.rules[rule].shapes;
			const auto set = std::ranges::find(shapes, index, &std::pair<std::size_t, float>::first);
			if (set != shapes.end())
			{
				winner = rule;
				weight = set->second;
			}
		}
		if (winner != state.rule)
		{
			const float fade = fadeOf(winner, state.rule);
			Start(
			    state.value, winner != kNoRule ? weight : Value(state.value),
			    state.rule != kNoRule ? fade : 0.0f);
			Start(state.amount, winner != kNoRule ? 1.0f : 0.0f, fade);
			state.rule = winner;
		}
		Advance(state.value, frameTime);
		Advance(state.amount, frameTime);
	}
}


void PoseRig(
    const Rig &rig, AnimationPlayerComponent *pPlayer, AnimationControlComponent *pControl,
    AnimationLayersComponent *pLayers, const ShapeWeightsComponent *pShapeWeights, float frameTime,
    SkeletonComponent &skeleton)
{
	rig.RestPose(skeleton.pose);
	skeleton.events.clear();
	if (pPlayer != nullptr)
	{
		PosePlayer(rig, *pPlayer, frameTime, &skeleton.events);
		ApplyLayer(pPlayer->pose, 1.0f, {}, {}, skeleton.pose);
	}
	std::vector<std::uint8_t> mask;
	std::vector<std::vector<std::uint8_t>> shapeMask;
	const auto lay = [&](AnimationLayer &layer)
	{
		PosePlayer(rig, layer.player, frameTime, layer.weight > 0.0f ? &skeleton.events : nullptr);
		rig.JointMask(layer.joints, mask);
		rig.ShapeMask(layer.shapes, shapeMask);
		ApplyLayer(layer.player.pose, layer.weight, mask, shapeMask, skeleton.pose);
	};
	if (pControl != nullptr)
		for (ControlLayer &layer : pControl->layers)
			lay(layer.layer);
	if (pLayers != nullptr)
		for (AnimationLayer &layer : pLayers->layers)
			lay(layer);
	if (pControl == nullptr)
	{
		rig.MeshPoses(skeleton.pose, skeleton.meshes, pShapeWeights);
		return;
	}

	// A wrinkle region's set value is added to its weight as MeshPoses weighs it, so the control's go
	// in with the game's; a shape's is mixed into the pose, under the game's.
	ShapeWeightsComponent withRegions;
	bool regions = false;
	for (const ControlShape &shape : pControl->shapes)
	{
		const float amount = Value(shape.amount);
		if (!(amount > 0.0f))
			continue;
		const float value = Value(shape.value);
		if (shape.name.starts_with(Geometry::kWrinkleShapePrefix))
		{
			if (!regions && pShapeWeights != nullptr)
				withRegions = *pShapeWeights;
			regions = true;
			withRegions.weights[shape.name] += value * amount;
			continue;
		}
		for (std::size_t mesh = 0; mesh < rig.meshes.size(); ++mesh)
			if (const auto found = std::ranges::find(rig.meshes[mesh].shapes, shape.name);
			    found != rig.meshes[mesh].shapes.end())
			{
				float &weight = skeleton.pose.weights[mesh][static_cast<std::size_t>(
				    found - rig.meshes[mesh].shapes.begin())];
				weight = amount >= 1.0f ? value : glm::mix(weight, value, amount);
			}
	}
	rig.MeshPoses(skeleton.pose, skeleton.meshes, regions ? &withRegions : pShapeWeights);
}
} // namespace Jettison::Animation
