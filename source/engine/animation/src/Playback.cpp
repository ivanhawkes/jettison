#include <jettison/animation/Playback.h>

#include "PoseTargets.h"
#include "Sync.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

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


// The events a looping clip meets from one time in it to another, passing its end wraps times, negative
// for back: the event where it stops is the next advance's, and past a whole lap each is met once.
void CrossLooping(const Clip &clip, float from, float to, int wraps, std::vector<std::size_t> &crossed)
{
	if (wraps == 0)
	{
		Cross(clip, from, to, true, false, crossed);
		return;
	}

	// Through the end and the start, which are one moment.
	const bool forwards = wraps > 0;
	const float end = forwards ? clip.duration : 0.0f;
	const float start = forwards ? 0.0f : clip.duration;
	const float lap = forwards ? std::min(from, to) : std::max(from, to);
	Cross(clip, from, end, true, true, crossed);
	Cross(clip, start, std::abs(wraps) > 1 ? from : lap, true, false, crossed);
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


// Below this speed, in metres a second, a blend's travel is standing: its heaviest clip plays at its
// own rate, so an idle with a sliver of a walk in it plays as authored rather than at a rate set by the
// sliver.
constexpr float kStillSpeed = 0.05f;


bool IsMarker(const ClipEvent &event)
{
	return event.name == kLeftFootEvent || event.name == kRightFootEvent;
}


// The sample's clip's length of the segment from its marker of that place to the next, round the lap.
float SegmentLength(const SyncGroup &group, std::size_t sample, std::size_t segment)
{
	const SyncClip &clip = group.clips[sample];
	if (clip.pClip == nullptr)
		return 0.0f;
	const float duration = clip.pClip->duration;
	if (clip.markers.empty())
		return duration / static_cast<float>(group.segments);
	const float from = clip.markers[segment];
	const float to = clip.markers[(segment + 1) % clip.markers.size()];
	return to > from ? to - from : to + duration - from;
}


// Where in its clip a sample is at a phase: the time it is posed at (SyncTime), and the times it has
// passed the clip's end since the first marker.
struct ClipPlace
{
	float time{0.0f};
	int wraps{0};
};


ClipPlace PlaceAt(const SyncGroup &group, std::size_t sample, float phase)
{
	const SyncClip &clip = group.clips[sample];
	if (clip.pClip == nullptr)
		return {};
	const float duration = clip.pClip->duration;
	if (clip.markers.empty())
		return {std::min(phase / static_cast<float>(group.segments) * duration, duration)};
	const auto segment = std::min(static_cast<std::size_t>(phase), group.segments - 1);
	const float fraction = phase - static_cast<float>(segment);
	const float from = clip.markers[segment];
	const float to = clip.markers[(segment + 1) % clip.markers.size()];
	const int wraps = from < clip.markers.front() ? 1 : 0;
	if (fraction == 0.0f)
		return {from, wraps};

	// Held to the next marker, which rounding could pass.
	const float time = from + (fraction * SegmentLength(group, sample, segment));
	if (to > from || time < duration)
		return {to > from ? std::min(time, to) : time, wraps};
	return {std::min(time - duration, to), wraps + 1};
}


// The phase's rate, in segments a second, at which the weighed samples' travel matches the velocity
// (PosePlayer).
float PhaseRate(
    const BlendSpace &space, const SyncGroup &group, std::span<const float> weights, std::size_t leader,
    std::size_t segment, const glm::vec3 &velocity)
{
	glm::vec3 travel{0.0f};
	for (std::size_t sample = 0; sample < weights.size(); ++sample)
		if (weights[sample] > 0.0f && group.clips[sample].pClip != nullptr)
			travel += weights[sample] * group.clips[sample].pClip->velocity *
			          SegmentLength(group, sample, segment);
	const float leading = SegmentLength(group, leader, segment);
	const float length = glm::length(travel);

	// Travel too short to set the rate: the heaviest clip plays at its own, a held pose (an idle of one
	// key) at none.
	if (!(length > kStillSpeed * leading))
		return leading > 0.0f ? 1.0f / leading : 0.0f;
	if (std::ranges::find(space.axes, BlendAxis::Speed) != space.axes.end())
		return glm::length(velocity) / length;
	return glm::dot(velocity, travel) / (length * length);
}


// Moves the phase through time seconds, negative for back, each segment at its own rate, so the
// same time in one frame or many comes to the same phase. Returns the laps wrapped, signed, and those
// past the first full one left out, as AdvanceClip fires each event once however many there are.
int AdvancePhase(std::size_t segments, const auto &rateOf, float time, float &phase)
{
	const auto lap = static_cast<float>(segments);
	int laps = 0;
	std::size_t markers = 0;
	float lapTime = 0.0f;
	while (time != 0.0f)
	{
		auto segment = static_cast<std::size_t>(phase);
		float rate = rateOf(segment);
		const bool forwards = rate * time > 0.0f;

		// Going back from a marker plays the segment before it.
		float from = phase;
		if (!forwards && phase == static_cast<float>(segment))
		{
			from = segment == 0 ? lap : phase;
			segment = static_cast<std::size_t>(from) - 1;
			rate = rateOf(segment);
		}

		// No rate, one not a number, or at a marker whose segments either side both play towards it.
		if ((!forwards && !(rate * time < 0.0f)) || !std::isfinite(rate))
			break;
		if (from != phase)
			--laps;
		const auto end = static_cast<float>(forwards ? segment + 1 : segment);
		const float needed = (end - from) / rate;
		const bool reaches = std::abs(time) >= std::abs(needed);
		phase = reaches ? end : from + (rate * time);
		if (phase >= lap)
		{
			phase = 0.0f;
			++laps;
		}
		if (!reaches)
			break;
		time -= needed;
		if (markers > 0)
			lapTime += needed;
		if (++markers == segments + 1)
			time = std::fmod(time, lapTime);
	}
	return laps;
}


// Plays the player's blend space (PosePlayer) into out.
void PlayBlend(
    const Rig &rig, const BlendSpace &space, AnimationPlayerComponent &player, float frameTime,
    const glm::vec3 &velocity, std::vector<std::string> *pEvents, Pose &out)
{
	const SyncGroup group = MakeSyncGroup(rig, space);
	std::vector<float> weights;
	BlendWeights(space, BlendPoint(space, velocity), weights);
	const auto segments = static_cast<float>(group.segments);

	// A file read again may have fewer segments; NaN is caught by the first test.
	if (!std::isfinite(player.phase) || player.phase < 0.0f || player.phase >= segments)
		player.phase = std::isfinite(player.phase) ? std::fmod(std::abs(player.phase), segments) : 0.0f;
	const auto leader = static_cast<std::size_t>(std::ranges::max_element(weights) - weights.begin());
	if (player.playing)
	{
		const float from = player.phase;
		const int laps = AdvancePhase(
		    group.segments, [&](std::size_t segment)
		    { return PhaseRate(space, group, weights, leader, segment, velocity); },
		    player.playbackSpeed * frameTime, player.phase);
		const Clip *pLead = group.clips[leader].pClip;
		if (pEvents != nullptr && pLead != nullptr && pLead->duration > 0.0f)
		{
			const ClipPlace start = PlaceAt(group, leader, from);
			const ClipPlace end = PlaceAt(group, leader, player.phase);
			std::vector<std::size_t> crossed;
			CrossLooping(*pLead, start.time, end.time, laps + end.wraps - start.wraps, crossed);
			for (const std::size_t event : crossed)
				pEvents->push_back(pLead->events[event].name);
		}
	}

	// Each weighed sample at its time, summed by weight, a tie by the file's order.
	const auto weighed = static_cast<std::size_t>(
	    std::ranges::count_if(weights, [](float weight) { return weight > 0.0f; }));
	std::vector<Pose> poses(weighed);
	std::vector<WeightedPose> blend;
	for (std::size_t sample = 0; sample < weights.size(); ++sample)
	{
		if (!(weights[sample] > 0.0f))
			continue;
		Pose &pose = poses[blend.size()];
		SampleOrRest(rig, group.clips[sample].pClip, SyncTime(group, sample, player.phase), pose);
		blend.push_back({&pose, weights[sample], sample});
	}
	BlendPoses(blend, out);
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


// Has the player play a clip or a blend space, or nothing for neither: from its start, faded in, if it
// is another, or if it is to play again.
void Play(
    AnimationPlayerComponent &player, const std::string &clip, const std::string &blend, float fade,
    bool again)
{
	if (again && player.clipName == clip && player.blendSpace == blend)
	{
		// What it last posed forgotten, the same clip fades in as another would (PosePlayer).
		player.posedClip.clear();
		player.posedBlend.clear();
	}
	if (again || player.clipName != clip)
	{
		player.clipName = clip;
		player.time = 0.0f;
	}
	if (again || player.blendSpace != blend)
	{
		player.blendSpace = blend;
		player.phase = 0.0f;
	}
	player.fadeTime = fade;
	player.ended = false;
}


void PlayState(
    const ControlMachine &machine, std::size_t index, float fade, bool again, ControlLayer &layer)
{
	const ControlState &state = machine.states[index];
	Play(layer.layer.player, state.clip, state.blend, fade, again);
	layer.layer.player.playbackSpeed = state.speed;
	layer.layer.player.looping = state.loop;
	layer.machine = machine.name;
	layer.state = state.name;
	layer.stateIndex = index;
	layer.held.assign(state.ways.size(), 0.0f);
}


// What a layer is doing, by the state's name or the rule's place in the file, for its changes.
std::string DoingOf(const ControlLayer &layer)
{
	if (!layer.state.empty())
		return layer.state;
	return layer.rule != kNoRule ? std::format("rule {}", layer.rule + 1) : "no rule";
}


void NoteChange(std::string from, std::string why, ControlLayer &layer)
{
	if (layer.changes.size() == kControlChanges)
		layer.changes.erase(layer.changes.begin());
	layer.changes.push_back({std::move(from), DoingOf(layer), std::move(why), layer.seconds});
	layer.seconds = 0.0f;
}


// Whether all a way asks is so now, whatever time it asks it for.
bool Asked(
    const ControlWay &way, const Cues::TagsComponent *pTags, const ControlValues &values,
    const ControlLayer &layer)
{
	if (way.at == kClipEnd
	        ? !layer.layer.player.ended
	        : !way.at.empty() && std::ranges::find(layer.events, way.at) == layer.events.end())
		return false;
	for (const ControlLimit &limit : way.limits)
	{
		float value = 0.0f;
		if (limit.axis)
			value = AlongAxis(*limit.axis, values.velocity);
		else if (values.pSet != nullptr)
			if (const auto set = values.pSet->values.find(limit.value);
			    set != values.pSet->values.end())
				value = set->second;
		if (!(limit.above ? value > limit.limit : value < limit.limit))
			return false;
	}
	return Cues::Holds(way.when, pTags);
}


// The first of its state's ways that is open taken, if any is.
void TakeWay(
    const ControlMachine &machine, const Cues::TagsComponent *pTags, const ControlValues &values,
    float frameTime, ControlLayer &layer)
{
	const std::vector<ControlWay> &ways = machine.states[layer.stateIndex].ways;
	const bool settled = !layer.whole || !(layer.layer.player.fadeLeft > 0.0f);
	for (std::size_t index = 0; index < ways.size(); ++index)
	{
		const ControlWay &way = ways[index];
		float &held = layer.held[index];
		if (!Asked(way, pTags, values, layer))
		{
			held = 0.0f;
			continue;
		}
		const bool open = held >= way.after;
		held += frameTime;
		if (!open || !settled)
			continue;
		std::string from = DoingOf(layer);
		layer.whole = way.whole;
		PlayState(machine, way.to, way.fade, true, layer);
		NoteChange(std::move(from), way.why, layer);
		return;
	}
}


// A MetaHuman's eyes, by the ends of their joints' and their look controls' names.
constexpr std::string_view kEyeJointPrefix = "FACIAL_";
constexpr std::string_view kEyeJointSuffix = "_Eye";
constexpr std::string_view kLookControlPrefix = "CTRL_expressions.eyeLook";
constexpr std::array<std::string_view, 2> kEyeSides{"L", "R"};
constexpr std::array<std::string_view, 4> kLookWays{"Up", "Down", "Left", "Right"};

// A control that turns its eye less than this, in radians, does not turn it: a twentieth of a degree.
constexpr float kLeastGaze = 1.0e-3f;


// The eyes the rig's look controls turn, and how far (BindControlRig).
void BindGazes(const Rig &rig, BoundControlRig &bound)
{
	ControlRigState &state = bound.state;
	const std::vector<std::string> &joints = state.Rig().Joints();
	for (const std::string_view side : kEyeSides)
	{
		std::string name{kEyeJointPrefix};
		name.append(side).append(kEyeJointSuffix);
		const auto joint = static_cast<std::size_t>(std::ranges::find(joints, name) - joints.begin());
		if (joint == joints.size() || bound.nodes[joint] == kNoNode)
			continue;
		ControlRigGaze gaze{bound.nodes[joint], {}};
		const NodePlace rest = PlaceNode(rig.nodes, gaze.node);

		// Where the eye looks, straight ahead at rest, with every control where it starts but one.
		const auto look = [&](std::optional<std::size_t> control)
		{
			state.ResetControls();
			if (control)
				state.SetControl(*control, 1.0f);
			state.Evaluate();
			const auto driven = std::ranges::find(state.Joints(), joint, &DrivenJoint::joint);
			return driven != state.Joints().end() ? driven->rotation : rig.nodes[gaze.node].rotation;
		};
		const glm::quat neutral = look(std::nullopt);
		const glm::quat parent = rest.rotation * glm::conjugate(rig.nodes[gaze.node].rotation);
		for (const std::string_view way : kLookWays)
		{
			name.assign(kLookControlPrefix).append(way).append(side);
			const std::optional<std::size_t> control = state.Rig().FindControl(name);
			if (!control)
				continue;
			const glm::quat turn = parent * look(control) * glm::conjugate(parent * neutral);
			const glm::vec2 angles = FacingAngles(turn * glm::vec3{0.0f, 0.0f, 1.0f});
			if (glm::length(angles) > kLeastGaze)
				gaze.controls.push_back({*control, angles});
		}
		if (!gaze.controls.empty())
			bound.gazes.push_back(std::move(gaze));
	}
	state.ResetControls();
}


// The eye's look controls set to its turn, each by its share of how far it turns the eye its way.
void SetGaze(ControlRigState &state, const ControlRigGaze &gaze, const EyeTurn &turn)
{
	for (const ControlRigGazeControl &control : gaze.controls)
	{
		const int way = std::abs(control.turn.x) > std::abs(control.turn.y) ? 0 : 1;
		const float value = std::clamp(turn.angles[way] / control.turn[way], 0.0f, 1.0f);
		state.SetControl(control.control, glm::mix(state.Control(control.control), value, turn.weight));
	}
}


// One control rig driven over the pose (PoseRig).
void DriveControlRig(
    BoundControlRig &bound, std::uint16_t level, const ShapeWeightsComponent *pShapeWeights,
    std::span<const EyeTurn> eyes, Pose &pose, const auto &addRegion)
{
	ControlRigState &state = bound.state;
	state.ResetControls();
	for (const ControlRigShape &channel : bound.channels)
		if (pose.weightCover[channel.mesh][channel.shape] > 0.0f)
			state.SetControl(channel.index, pose.weights[channel.mesh][channel.shape]);

	// A solver's or a twist's quaternion is its joint's rotation from its neutral as the pose has it so
	// far, earlier control rigs included, over any channel's, so a corrective follows the joint drawn.
	// It is the delta on the side RigLogic composes its own (neutral * delta), so a twist's axis is the
	// joint's own. Its sign is the pose's, not made w's positive: a twist angle RBF solver tells a turn
	// past half a revolution by it.
	for (const QuaternionInput &input : state.Rig().QuaternionInputs())
	{
		const std::size_t node = bound.nodes[input.joint];
		if (node == kNoNode)
			continue;
		const glm::quat delta = glm::conjugate(input.neutral) * pose.nodes[node].rotation;
		const auto &[x, y, z, w] = input.controls;
		state.SetControl(x, delta.x);
		state.SetControl(y, delta.y);
		state.SetControl(z, delta.z);
		state.SetControl(w, delta.w);
	}
	for (const ControlRigGaze &gaze : bound.gazes)
		if (const auto eye = std::ranges::find(eyes, gaze.node, &EyeTurn::node); eye != eyes.end())
			SetGaze(state, gaze, *eye);
	if (pShapeWeights != nullptr)
		for (const auto &[name, weight] : pShapeWeights->weights)
			if (name.starts_with(Geometry::kControlShapePrefix))
				if (const auto control = state.Rig().FindControl(
				        std::string_view{name}.substr(Geometry::kControlShapePrefix.size())))
					state.SetControl(*control, weight);
	if (state.Level() != level)
		state.SetLevel(level);
	state.Evaluate();

	for (const DrivenJoint &joint : state.Joints())
	{
		const std::size_t node = bound.nodes[joint.joint];
		if (node == kNoNode)
			continue;
		RigNode &posed = pose.nodes[node];
		posed.translation = joint.translation;
		posed.rotation = joint.rotation;
		posed.scale = joint.scale;
		pose.nodeCover[node] = 1.0f;
	}
	const std::span<const float> shapes = state.ShapeWeights();
	for (const ControlRigShape &shape : bound.shapes)
	{
		pose.weights[shape.mesh][shape.shape] = shapes[shape.index];
		pose.weightCover[shape.mesh][shape.shape] = 1.0f;
	}
	const std::span<const float> maps = state.MapWeights();
	for (const auto &[map, region] : bound.regions)
		addRegion(region, maps[map]);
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

	const int direction = delta > 0.0f ? 1 : -1;
	if (std::abs(delta) >= duration)
	{
		CrossLooping(clip, time, time, direction, crossed);
		const float to = std::fmod(time + delta, duration);
		return to < 0.0f ? to + duration : to;
	}
	float to = time + delta;
	const bool wraps = to < 0.0f || to >= duration;
	if (wraps)
		to -= static_cast<float>(direction) * duration;
	CrossLooping(clip, time, to, wraps ? direction : 0, crossed);
	return to;
}


SyncGroup MakeSyncGroup(const Rig &rig, const BlendSpace &space)
{
	SyncGroup group;
	group.clips.resize(space.samples.size());
	std::vector<std::vector<const ClipEvent *>> own(space.samples.size());
	const std::vector<const ClipEvent *> *pReference = nullptr;
	for (std::size_t sample = 0; sample < space.samples.size(); ++sample)
	{
		const Clip *pClip = FindClip(rig.clips, space.samples[sample].clip);
		if (pClip == nullptr)
			continue;
		group.clips[sample].pClip = pClip;
		if (!(pClip->duration > 0.0f))
			continue;
		std::vector<const ClipEvent *> &markers = own[sample];
		for (const ClipEvent &event : pClip->events)
			if (IsMarker(event))
				markers.push_back(&event);

		// Two markers at one moment, both feet landing together, bound no segment: the clip follows
		// the group in normalised time.
		const auto time = [](const ClipEvent *pEvent) { return pEvent->time; };
		if (std::ranges::adjacent_find(markers, {}, time) != markers.end() ||
		    (markers.size() > 1 && !(markers.back()->time - markers.front()->time < pClip->duration)))
			markers.clear();
		if (pReference == nullptr && !markers.empty())
			pReference = &own[sample];
	}
	if (pReference == nullptr)
		return group;
	const std::vector<const ClipEvent *> &reference = *pReference;
	group.segments = reference.size();
	for (std::size_t sample = 0; sample < space.samples.size(); ++sample)
	{
		const std::vector<const ClipEvent *> &markers = own[sample];
		if (markers.size() != group.segments)
			continue;
		for (std::size_t turn = 0; turn < markers.size(); ++turn)
		{
			const auto at = [&](std::size_t place) { return markers[(place + turn) % markers.size()]; };
			bool same = true;
			for (std::size_t place = 0; place < markers.size() && same; ++place)
				same = at(place)->name == reference[place]->name;
			if (!same)
				continue;
			for (std::size_t place = 0; place < markers.size(); ++place)
				group.clips[sample].markers.push_back(at(place)->time);
			break;
		}
	}
	return group;
}


float SyncTime(const SyncGroup &group, std::size_t sample, float phase)
{
	return PlaceAt(group, sample, phase).time;
}


void PosePlayer(
    const Rig &rig, AnimationPlayerComponent &player, float frameTime,
    std::vector<std::string> *pEvents, const BlendInputs *pBlends)
{
	const BlendSpace *pSpace = !player.blendSpace.empty() && pBlends != nullptr && pBlends->find
	                               ? pBlends->find(player.blendSpace)
	                               : nullptr;
	const Clip *pClip = player.blendSpace.empty() && !player.clipName.empty()
	                        ? FindClip(rig.clips, player.clipName)
	                        : nullptr;
	if (player.clipName != player.posedClip || player.blendSpace != player.posedBlend)
	{
		std::swap(player.fadeFrom, player.pose);
		player.fadeLength = std::max(player.fadeTime, 0.0f);
		player.fadeLeft = player.fadeLength;
		player.posedClip = player.clipName;
		player.posedBlend = player.blendSpace;
	}

	// The player's own pose this frame, advanced, before any fade.
	const auto play = [&](Pose &pose)
	{
		player.ended = false;
		if (pSpace != nullptr)
		{
			PlayBlend(rig, *pSpace, player, frameTime, pBlends->velocity, pEvents, pose);
			return;
		}
		if (pClip != nullptr && player.playing)
		{
			std::vector<std::size_t> crossed;
			player.time = AdvanceClip(
			    *pClip, player.time, frameTime * player.playbackSpeed, player.looping, crossed);
			if (pEvents != nullptr)
				for (const std::size_t event : crossed)
					pEvents->push_back(pClip->events[event].name);
		}
		player.ended = pClip != nullptr ? !player.looping && player.time >= pClip->duration
		                                : !player.clipName.empty() && player.blendSpace.empty();
		SampleOrRest(rig, pClip, player.time, pose);
	};
	player.fadeLeft = std::max(player.fadeLeft - frameTime, 0.0f);
	if (!(player.fadeLeft > 0.0f) || !Fits(rig, player.fadeFrom))
	{
		player.fadeLeft = 0.0f;
		play(player.pose);
		return;
	}
	Pose sampled;
	play(sampled);
	const float from = player.fadeLeft / player.fadeLength;
	const std::array<WeightedPose, 2> poses{{{&player.fadeFrom, from, 0}, {&sampled, 1.0f - from, 1}}};
	BlendPoses(poses, player.pose);
}


bool AtRest(const AnimationPlayerComponent &player)
{
	return player.clipName.empty() && player.posedClip.empty() && player.blendSpace.empty() &&
	       player.posedBlend.empty() && !(player.fadeLeft > 0.0f);
}


void RunControl(
    const ControlFile &file, std::uint32_t revision, const Cues::TagsComponent *pTags,
    AnimationControlComponent &control, float frameTime, const SpeechComponent *pSpeech,
    const ControlValues &values)
{
	if (control.file != control.builtFile || revision != control.revision ||
	    control.layers.size() != file.layers.size() || control.shapes.size() != file.shapes.size())
	{
		// The layers of a file edited keep what their machines were at, to go on from there.
		std::vector<ControlLayer> before;
		if (control.file == control.builtFile)
			before = std::move(control.layers);
		control.builtFile = control.file;
		control.revision = revision;
		control.started = false;
		control.seconds = 0.0f;
		control.checkedRig = 0;
		control.unset.reset();
		control.layers.assign(file.layers.size(), {});
		for (std::size_t index = 0; index < file.layers.size(); ++index)
		{
			ControlLayer &layer = control.layers[index];
			const auto old = std::ranges::find(before, file.layers[index].name, &ControlLayer::name);
			if (old != before.end() && !old->state.empty())
			{
				layer = std::move(*old);
				layer.rule = kNoRule;
			}
			layer.name = file.layers[index].name;
			layer.layer.joints = file.layers[index].joints;
			layer.layer.shapes = file.layers[index].shapes;
		}
		control.shapes.assign(file.shapes.size(), {});
		for (std::size_t index = 0; index < file.shapes.size(); ++index)
			control.shapes[index].name = file.shapes[index];
	}
	const bool cut = !control.started;
	control.started = true;
	control.seconds += frameTime;

	std::vector<std::uint8_t> holds(file.rules.size());
	for (std::size_t index = 0; index < file.rules.size(); ++index)
	{
		const ControlRule &rule = file.rules[index];
		holds[index] = (!rule.voice || pSpeech != nullptr) && Cues::Holds(rule.when, pTags);
	}

	// The fade into the rule that wins, or out of the one that held, which is there when none wins.
	const auto fadeOf = [&](std::size_t to, std::size_t from)
	{ return cut ? 0.0f : file.rules[to != kNoRule ? to : from].fade; };
	for (std::size_t index = 0; index < control.layers.size(); ++index)
	{
		ControlLayer &state = control.layers[index];
		state.seconds += frameTime;
		std::size_t winner = kNoRule;
		for (std::size_t rule = 0; rule < file.rules.size() && winner == kNoRule; ++rule)
			if (holds[rule] != 0 && file.rules[rule].layer == index)
				winner = rule;

		// A machine kept from a file whose rules play it no longer is let go as a change of rule is.
		if (winner != state.rule || (winner == kNoRule && !state.state.empty()))
		{
			const float fade = fadeOf(winner, state.rule);
			AnimationPlayerComponent &player = state.layer.player;
			std::string from = DoingOf(state);
			bool goesOn = false;
			if (winner != kNoRule && file.rules[winner].machine != kNoMachine)
			{
				const ControlMachine &machine = file.machines[file.rules[winner].machine];
				const auto at =
				    state.machine == machine.name
				        ? std::ranges::find(machine.states, state.state, &ControlState::name)
				        : machine.states.end();
				goesOn = at != machine.states.end();
				if (!goesOn)
					state.whole = false;
				PlayState(
				    machine,
				    goesOn ? static_cast<std::size_t>(at - machine.states.begin()) : std::size_t{0},
				    fade, false, state);
			}
			else
			{
				state.machine.clear();
				state.state.clear();
				Play(
				    player, winner != kNoRule ? file.rules[winner].clip : std::string{},
				    winner != kNoRule ? file.rules[winner].blend : std::string{}, fade, false);
				if (winner != kNoRule)
				{
					player.playbackSpeed = file.rules[winner].speed;
					player.looping = file.rules[winner].loop;
				}
			}
			player.playing = winner == kNoRule || !file.rules[winner].voice;
			const bool shown = state.rule != kNoRule || player.fadeLeft > 0.0f;
			Start(
			    state.weight, winner != kNoRule ? file.rules[winner].weight : Value(state.weight),
			    shown ? fade : 0.0f);
			state.rule = winner;
			if (!goesOn)
				NoteChange(std::move(from), {}, state);
		}
		else if (!state.state.empty())
			TakeWay(file.machines[file.rules[winner].machine], pTags, values, frameTime, state);
		if (winner != kNoRule && file.rules[winner].voice)
		{
			AnimationPlayerComponent &player = state.layer.player;
			if (!player.clipName.empty() && player.clipName != pSpeech->clip)
				player.fadeTime = file.rules[winner].fade;
			player.clipName = pSpeech->clip;
			player.time = pSpeech->time;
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
			    Value(state.amount) > 0.0f ? fade : 0.0f);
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
    SkeletonComponent &skeleton, const BlendInputs *pBlends, ControlRigComponent *pControlRigs,
    const TargetInputs *pTargets)
{
	rig.RestPose(skeleton.pose);
	skeleton.events.clear();
	if (pPlayer != nullptr)
	{
		PosePlayer(rig, *pPlayer, frameTime, &skeleton.events, pBlends);
		ApplyLayer(pPlayer->pose, 1.0f, {}, {}, skeleton.pose);
	}
	std::vector<std::uint8_t> mask;
	std::vector<std::vector<std::uint8_t>> shapeMask;
	const auto lay = [&](AnimationLayer &layer, std::vector<std::string> *pEvents)
	{
		// A machine hears its layer's events whatever the layer weighs; what listens for clips' does
		// not.
		const auto before = static_cast<std::ptrdiff_t>(skeleton.events.size());
		PosePlayer(rig, layer.player, frameTime, &skeleton.events, pBlends);
		if (pEvents != nullptr)
			pEvents->assign(skeleton.events.begin() + before, skeleton.events.end());
		if (!(layer.weight > 0.0f))
			skeleton.events.erase(skeleton.events.begin() + before, skeleton.events.end());
		rig.JointMask(layer.joints, mask);
		rig.ShapeMask(layer.shapes, shapeMask);
		ApplyLayer(layer.player.pose, layer.weight, mask, shapeMask, skeleton.pose);
	};
	if (pControl != nullptr)
		for (ControlLayer &layer : pControl->layers)
			lay(layer.layer, &layer.events);
	if (pLayers != nullptr)
		for (AnimationLayer &layer : pLayers->layers)
			lay(layer, nullptr);

	// A wrinkle region's set value is added to its weight as MeshPoses weighs it, so the control's and
	// the control rigs' go in with the game's; a shape's is mixed into the pose, under the game's.
	ShapeWeightsComponent withRegions;
	bool regions = false;
	const auto addRegion = [&](const std::string &name, float weight)
	{
		if (!regions && pShapeWeights != nullptr)
			withRegions = *pShapeWeights;
		regions = true;
		withRegions.weights[name] += weight;
	};
	if (pControl != nullptr)
		for (const ControlShape &shape : pControl->shapes)
		{
			const float amount = Value(shape.amount);
			if (!(amount > 0.0f))
				continue;
			const float value = Value(shape.value);
			if (shape.name.starts_with(Geometry::kWrinkleShapePrefix))
			{
				addRegion(shape.name, value * amount);
				continue;
			}
			for (std::size_t mesh = 0; mesh < rig.meshes.size(); ++mesh)
				if (const auto found = std::ranges::find(rig.meshes[mesh].shapes, shape.name);
				    found != rig.meshes[mesh].shapes.end())
				{
					const auto at = static_cast<std::size_t>(found - rig.meshes[mesh].shapes.begin());
					float &weight = skeleton.pose.weights[mesh][at];
					weight = amount >= 1.0f ? value : glm::mix(weight, value, amount);

					// Covered as a layer covers what it moves, so a control's channel the rule sets,
					// ctrl.<control>, is read by the control rigs (DriveControlRig) as a clip's is.
					float &cover = skeleton.pose.weightCover[mesh][at];
					cover = glm::mix(cover, 1.0f, std::min(amount, 1.0f));
				}
		}
	std::vector<EyeTurn> eyes;
	if (pTargets != nullptr)
	{
		eyes = ReachTargets(rig, pTargets->file, pTargets->targets, frameTime, skeleton.pose.nodes);
		const auto byControls = [&](const EyeTurn &eye)
		{
			return pControlRigs != nullptr &&
			       std::ranges::any_of(
			           pControlRigs->rigs,
			           [&](const BoundControlRig &bound)
			           {
				           return std::ranges::find(bound.gazes, eye.node, &ControlRigGaze::node) !=
				                  bound.gazes.end();
			           });
		};
		for (const EyeTurn &eye : eyes)
			if (!byControls(eye))
				TurnEye(rig, eye, skeleton.pose.nodes);
	}
	if (pControlRigs != nullptr)
		for (BoundControlRig &bound : pControlRigs->rigs)
			DriveControlRig(bound, pControlRigs->level, pShapeWeights, eyes, skeleton.pose, addRegion);
	rig.MeshPoses(skeleton.pose, skeleton.meshes, regions ? &withRegions : pShapeWeights);
}


BoundControlRig BindControlRig(
    const Rig &rig, std::shared_ptr<const ControlRig> pControlRig, std::uint32_t revision)
{
	const ControlRig &controlRig = *pControlRig;
	BoundControlRig bound{ControlRigState{std::move(pControlRig)}, revision, {}, {}, {}, {}, {}, {}};

	// Every mesh node's shapes by name, in the meshes' order.
	std::unordered_map<std::string_view, std::vector<std::pair<std::size_t, std::size_t>>> shapes;
	for (std::size_t mesh = 0; mesh < rig.meshes.size(); ++mesh)
		for (std::size_t shape = 0; shape < rig.meshes[mesh].shapes.size(); ++shape)
			shapes[rig.meshes[mesh].shapes[shape]].emplace_back(mesh, shape);
	std::string channel{Geometry::kControlShapePrefix};
	for (std::size_t control = 0; control < controlRig.Controls().size(); ++control)
	{
		channel.resize(Geometry::kControlShapePrefix.size());
		channel += controlRig.Controls()[control];
		if (const auto found = shapes.find(channel); found != shapes.end())
			bound.channels.push_back(
			    {control, found->second.front().first, found->second.front().second});
	}
	for (std::size_t shape = 0; shape < controlRig.Shapes().size(); ++shape)
		if (const auto found = shapes.find(controlRig.Shapes()[shape]); found != shapes.end())
			for (const auto &[mesh, at] : found->second)
				bound.shapes.push_back({shape, mesh, at});

	std::unordered_map<std::string_view, std::size_t> nodes;
	for (std::size_t node = 0; node < rig.nodeNames.size(); ++node)
		if (!rig.nodeNames[node].empty())
			nodes.try_emplace(rig.nodeNames[node], node);
	for (const std::string &joint : controlRig.Joints())
	{
		const auto found = nodes.find(joint);
		bound.nodes.push_back(found != nodes.end() ? found->second : kNoNode);
	}

	for (std::size_t map = 0; map < controlRig.Maps().size(); ++map)
	{
		const std::string &name = controlRig.Maps()[map];
		if (std::ranges::any_of(
		        rig.meshes,
		        [&](const RigMesh &mesh)
		        {
			        return std::ranges::find(mesh.regions, name, &RigRegion::name) !=
			               mesh.regions.end();
		        }))
			bound.regions.emplace_back(map, std::string{Geometry::kWrinkleShapePrefix} + name);
	}
	BindGazes(rig, bound);
	return bound;
}
} // namespace Jettison::Animation
