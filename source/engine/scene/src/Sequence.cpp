#include <jettison/scene/Sequence.h>

#include "Rail.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>

#include <jettison/animation/ControlFile.h>
#include <jettison/math/Spline.h>
#include <jettison/math/Vector.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/serialise/Archive.h>

namespace Jettison::Scene
{
namespace
{
// The widest field of view and the furthest roll either way, in degrees.
constexpr float kHalfTurnDegrees = 180.0f;

struct FadeKeyRecord
{
	double time{};
	float amount{};
};

struct EventRecord
{
	double time{};
	std::string name;
};

struct ShotRecord
{
	double duration{};
	double blend{};
	std::string frame;
	std::vector<glm::dvec3> rail;
	Math::Easing easing{Math::Easing::InOutCubic};
	std::string look;
	glm::dvec3 lookAt{0.0};
	std::string around;
	std::vector<float> fov;
	std::vector<float> roll;
	float aperture{};
	std::vector<float> focus;
	bool cinematicHair{};
};

struct TagRecord
{
	std::string role;
	std::string tag;
	double start{};
	double end{};
};

struct GradeRecord
{
	std::string lut;
	float strength{1.0f};
};

struct SequenceRecord
{
	float letterbox{};
	std::optional<GradeRecord> grade;
	double blendOut{};
	glm::vec3 fadeColor{0.0f};
	std::vector<FadeKeyRecord> fade;
	std::vector<ShotRecord> shots;
	std::vector<EventRecord> events;
	std::vector<TagRecord> tags;
};


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;

		// The easings by the names of easings.net, which nothing else reads from a file yet.
		RegisterEnum<Math::Easing>("Math.Easing")
		    .Value<Math::Easing::Linear>("linear")
		    .Value<Math::Easing::InQuad>("inQuad")
		    .Value<Math::Easing::OutQuad>("outQuad")
		    .Value<Math::Easing::InOutQuad>("inOutQuad")
		    .Value<Math::Easing::InCubic>("inCubic")
		    .Value<Math::Easing::OutCubic>("outCubic")
		    .Value<Math::Easing::InOutCubic>("inOutCubic")
		    .Value<Math::Easing::OutBack>("outBack")
		    .Value<Math::Easing::OutElastic>("outElastic");
		RegisterType<FadeKeyRecord>("Scene.SequenceFadeKey")
		    .Field<&FadeKeyRecord::time>("time", Attribute::Saved)
		    .Field<&FadeKeyRecord::amount>("amount", Attribute::Saved);
		RegisterType<EventRecord>("Scene.SequenceEvent")
		    .Field<&EventRecord::time>("time", Attribute::Saved)
		    .Field<&EventRecord::name>("name", Attribute::Saved);
		RegisterType<ShotRecord>("Scene.SequenceShot")
		    .Field<&ShotRecord::duration>("duration", Attribute::Saved)
		    .Field<&ShotRecord::blend>("blend", Attribute::Saved)
		    .Field<&ShotRecord::frame>("frame", Attribute::Saved)
		    .Field<&ShotRecord::rail>("rail", Attribute::Saved)
		    .Field<&ShotRecord::easing>("easing", Attribute::Saved)
		    .Field<&ShotRecord::look>("look", Attribute::Saved)
		    .Field<&ShotRecord::lookAt>("lookAt", Attribute::Saved)
		    .Field<&ShotRecord::around>("around", Attribute::Saved)
		    .Field<&ShotRecord::fov>("fov", Attribute::Saved)
		    .Field<&ShotRecord::roll>("roll", Attribute::Saved)
		    .Field<&ShotRecord::aperture>("aperture", Attribute::Saved)
		    .Field<&ShotRecord::focus>("focus", Attribute::Saved)
		    .Field<&ShotRecord::cinematicHair>("cinematicHair", Attribute::Saved);
		RegisterType<TagRecord>("Scene.SequenceTag")
		    .Field<&TagRecord::role>("role", Attribute::Saved)
		    .Field<&TagRecord::tag>("tag", Attribute::Saved)
		    .Field<&TagRecord::start>("start", Attribute::Saved)
		    .Field<&TagRecord::end>("end", Attribute::Saved);
		RegisterType<GradeRecord>("Scene.SequenceGrade")
		    .Field<&GradeRecord::lut>("lut", Attribute::Saved)
		    .Field<&GradeRecord::strength>("strength", Attribute::Saved);
		RegisterType<SequenceRecord>("Scene.Sequence")
		    .Field<&SequenceRecord::letterbox>("letterbox", Attribute::Saved)
		    .Field<&SequenceRecord::grade>("grade", Attribute::Saved)
		    .Field<&SequenceRecord::blendOut>("blendOut", Attribute::Saved)
		    .Field<&SequenceRecord::fadeColor>("fadeColor", Attribute::Saved)
		    .Field<&SequenceRecord::fade>("fade", Attribute::Saved)
		    .Field<&SequenceRecord::shots>("shots", Attribute::Saved)
		    .Field<&SequenceRecord::events>("events", Attribute::Saved)
		    .Field<&SequenceRecord::tags>("tags", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


[[noreturn]] void Refuse(std::string_view file, const std::string &what)
{
	throw Serialise::FormatError(std::format("Sequence '{}': {}", file, what));
}


// The role's index, added to the sequence's roles if it is new; none for no name.
std::size_t RoleIndex(Sequence &sequence, const std::string &role)
{
	if (role.empty())
		return kNoRole;
	const auto found = std::ranges::find(sequence.roles, role);
	if (found != sequence.roles.end())
		return static_cast<std::size_t>(found - sequence.roles.begin());
	sequence.roles.push_back(role);
	return sequence.roles.size() - 1;
}


SequenceShot ToShot(
    Sequence &sequence, const ShotRecord &record, std::size_t index, std::string_view file)
{
	const std::string where = std::format("shot {}", index + 1);
	if (!std::isfinite(record.duration) || !(record.duration > 0.0))
		Refuse(file, where + " has no duration: it lasts more than no seconds");
	if (!std::isfinite(record.blend) || record.blend < 0.0 || record.blend > record.duration)
		Refuse(file, where + " blends in for longer than it lasts, or for less than no time");
	if (record.rail.empty())
		Refuse(file, where + " has no rail: a point at least, where the camera is");
	for (std::size_t point = 0; point < record.rail.size(); ++point)
	{
		if (!Math::IsFinite(record.rail[point]))
			Refuse(file, where + " has a rail point that is not finite");
		if (point > 0 && record.rail[point] == record.rail[point - 1])
			Refuse(file, std::format("{} has rail point {} twice in a row", where, point + 1));
	}
	if (!Math::IsFinite(record.lookAt))
		Refuse(file, where + " looks at a point that is not finite");
	if (record.fov.size() > 2 ||
	    std::ranges::any_of(
	        record.fov, [](float fov) { return !(fov > 0.0f) || !(fov < kHalfTurnDegrees); }))
		Refuse(
		    file, where + " has a field of view of other than one or two angles from 0 to 180 degrees");
	if (record.roll.size() > 2 ||
	    std::ranges::any_of(
	        record.roll, [](float roll) { return !(std::abs(roll) <= kHalfTurnDegrees); }))
		Refuse(file, where + " has a roll of other than one or two angles from -180 to 180 degrees");
	// An aperture of 0 is none.
	if (record.aperture != 0.0f && (std::isnan(record.aperture) || record.aperture < kLeastFNumber ||
	                                record.aperture > kMostFNumber))
		Refuse(
		    file, std::format(
		              "{} has an aperture that is not a real lens's f-number, from f/{} to f/{}", where,
		              kLeastFNumber, kMostFNumber));
	if (record.focus.size() > 2 ||
	    std::ranges::any_of(
	        record.focus, [](float focus)
	        { return std::isnan(focus) || focus < kNearestFocus || focus > kFarthestFocus; }))
		Refuse(
		    file,
		    std::format(
		        "{} has a focus of other than one or two distances a real lens focuses at, from {} "
		        "to {} metres",
		        where, kNearestFocus, kFarthestFocus));
	if (!record.focus.empty() && record.aperture == 0.0f)
		Refuse(file, where + " has a focus but no aperture: a depth of field is an f-number's");

	SequenceShot shot;
	shot.duration = record.duration;
	shot.blend = record.blend;
	shot.frame = RoleIndex(sequence, record.frame);
	shot.look = RoleIndex(sequence, record.look);
	shot.around = RoleIndex(sequence, record.around);
	shot.rail = record.rail;
	shot.easing = record.easing;
	shot.lookAt = record.lookAt;
	if (!record.fov.empty())
	{
		shot.fovFrom = record.fov.front();
		shot.fovTo = record.fov.back();
	}
	if (!record.roll.empty())
	{
		shot.rollFrom = record.roll.front();
		shot.rollTo = record.roll.back();
	}
	shot.cinematicHair = record.cinematicHair;
	shot.fNumber = record.aperture;
	if (!record.focus.empty())
	{
		shot.focusFrom = record.focus.front();
		shot.focusTo = record.focus.back();
	}

	// The length along the spline at each sample, which RailPoint walks to fly it evenly.
	shot.lengths.push_back(0.0);
	for (std::size_t span = 0; span + 1 < shot.rail.size(); ++span)
	{
		glm::dvec3 last = shot.rail[span];
		for (std::size_t sample = 1; sample <= kRailSamples; ++sample)
		{
			const glm::dvec3 point = Math::CatmullRomSpan(
			    shot.rail, span, static_cast<double>(sample) / static_cast<double>(kRailSamples));
			shot.lengths.push_back(shot.lengths.back() + glm::length(point - last));
			last = point;
		}
	}
	return shot;
}

// A role's frame: its origin and its rotation, without the scale; the scene's origin for no role.
CameraPose FrameOf(std::size_t role, std::span<const glm::dmat4> roles)
{
	return role == kNoRole ? CameraPose{} : PoseOf(roles[role]);
}

// A pose and the point it looks at, which a blend moves along a line as it moves the camera, so what a
// shot frames stays framed while it is blended to or from.
struct ShotPose
{
	CameraPose pose;
	glm::dvec3 target{0.0};
	float fov{0.0f};

	// What the orientation is made of: the up it is aimed with, and the roll about its view that
	// follows, in radians. A blend moves each, rather than slerping orientations whose up can then lie
	// along the blended view.
	glm::dvec3 up{0.0, 1.0, 0.0};
	double roll{0.0};

	// The lens: its focus in metres, its f-number, and how much of its depth of field is shown.
	float focus{0.0f};
	float fNumber{0.0f};
	float depthOfField{0.0f};
	bool cinematicHair{false};
};


// Nearer its target than this, in metres, a camera has no direction to it.
constexpr double kNoAim = 1.0e-9;


// Looking along the aim with that up, then turned by the roll about the view, the reverse of the
// camera's +Z: a positive turn is anticlockwise as it sees. A camera at its target, whose aim is
// nothing, looks as the rotation given does.
glm::dquat Aimed(const glm::dvec3 &aim, const glm::dquat &otherwise, const glm::dvec3 &up, double roll)
{
	const glm::dvec3 forward = glm::length(aim) > kNoAim ? aim : otherwise * glm::dvec3{0.0, 0.0, -1.0};
	return LookRotation(forward, up) * glm::angleAxis(roll, glm::dvec3{0.0, 0.0, 1.0});
}


ShotPose PoseAt(const SequenceShot &shot, double time, std::span<const glm::dmat4> roles, float gameFov)
{
	// An easing that goes past its end is held there, as the rail is: past it a zoom can reach no
	// angle.
	const double share = std::clamp(
	    Math::Ease(shot.easing, static_cast<float>(std::clamp(time / shot.duration, 0.0, 1.0))), 0.0f,
	    1.0f);
	const CameraPose frame = FrameOf(shot.frame, roles);
	const CameraPose lookFrame = shot.look == kNoRole ? frame : FrameOf(shot.look, roles);
	const glm::dvec3 position = frame.position + frame.orientation * RailPoint(shot, share);
	const glm::dvec3 target = lookFrame.position + lookFrame.orientation * shot.lookAt;
	const glm::dvec3 up = frame.orientation * glm::dvec3{0.0, 1.0, 0.0};
	const float fov = shot.fovFrom > 0.0f
	                      ? shot.fovFrom + (shot.fovTo - shot.fovFrom) * static_cast<float>(share)
	                      : gameFov;

	const double roll = glm::radians(
	    static_cast<double>(shot.rollFrom + (shot.rollTo - shot.rollFrom) * static_cast<float>(share)));
	ShotPose pose{
	    {position, Aimed(target - position, frame.orientation, up, roll)}, target, fov, up, roll};
	pose.cinematicHair = shot.cinematicHair;
	if (shot.fNumber > 0.0f)
	{
		pose.fNumber = shot.fNumber;
		pose.depthOfField = 1.0f;

		// std::lerp ends on the end's own value; from + (to - from) loses a near end after a far one.
		pose.focus = shot.focusFrom > 0.0f
		                 ? std::lerp(shot.focusFrom, shot.focusTo, static_cast<float>(share))
		                 : static_cast<float>(glm::length(target - position));
	}
	return pose;
}


// The game's camera as a shot is blended from or to: the point it looks at taken along its view, as
// far off as the shot's subject is from the shot's camera.
ShotPose GamePose(const CameraPose &game, float fov, const ShotPose &shot)
{
	const double reach = std::max(glm::length(shot.target - shot.pose.position), 1.0);
	return {
	    game, game.position + game.orientation * glm::dvec3{0.0, 0.0, -reach}, fov,
	    game.orientation * glm::dvec3{0.0, 1.0, 0.0}, 0.0};
}


// A cross product this short is of two directions along one line, which name no plane to turn in.
constexpr double kAlongOneLine = 1.0e-9;

// The point between two on an arc round a centre: the direction from the centre turned from one's to
// the other's, and the distance between theirs, so the camera is never nearer it than the nearer end.
// Two opposite directions turn round the up, as a camera swings round what it circles.
glm::dvec3 SwungRound(
    const glm::dvec3 &from, const glm::dvec3 &to, const glm::dvec3 &centre, const glm::dvec3 &up,
    double share)
{
	const double fromDistance = glm::length(from - centre);
	const double toDistance = glm::length(to - centre);
	if (!(fromDistance > 0.0) || !(toDistance > 0.0))
		return from + (to - from) * share;
	const glm::dvec3 fromDirection = (from - centre) / fromDistance;
	const glm::dvec3 toDirection = (to - centre) / toDistance;
	glm::dvec3 axis = glm::cross(fromDirection, toDirection);
	if (glm::length(axis) < kAlongOneLine)
		axis = up - fromDirection * glm::dot(up, fromDirection);
	if (glm::length(axis) < kAlongOneLine)
		axis = glm::cross(fromDirection, glm::dvec3{1.0, 0.0, 0.0});
	if (glm::length(axis) < kAlongOneLine)
		axis = glm::cross(fromDirection, glm::dvec3{0.0, 0.0, 1.0});
	const double angle = std::acos(std::clamp(glm::dot(fromDirection, toDirection), -1.0, 1.0));
	return centre + glm::angleAxis(angle * share, glm::normalize(axis)) * fromDirection *
	                    std::lerp(fromDistance, toDistance, share);
}


// The camera along the line between the two, or on the arc round a centre, looking at the point along
// the line between their targets, with its up turned from one's to the other's.
ShotPose Blend(
    const ShotPose &from, const ShotPose &to, double share, const glm::dvec3 *pAround = nullptr)
{
	const glm::dvec3 target = from.target + (to.target - from.target) * share;
	const glm::dvec3 up = from.up + (to.up - from.up) * share;
	const glm::dvec3 position =
	    pAround != nullptr ? SwungRound(from.pose.position, to.pose.position, *pAround, up, share)
	                       : from.pose.position + (to.pose.position - from.pose.position) * share;
	const double roll = from.roll + (to.roll - from.roll) * share;
	ShotPose blended{
	    {position, Aimed(target - position, from.pose.orientation, up, roll)},
	    target,
	    from.fov + (to.fov - from.fov) * static_cast<float>(share),
	    up,
	    roll};

	blended.cinematicHair = from.cinematicHair || to.cinematicHair;

	// A lens blends to a lens; to or from none, the one there is, its blur shown by its share.
	const auto lensShare = static_cast<float>(share);
	blended.depthOfField = from.depthOfField + (to.depthOfField - from.depthOfField) * lensShare;
	if (from.depthOfField > 0.0f && to.depthOfField > 0.0f)
	{
		blended.focus = std::lerp(from.focus, to.focus, lensShare);
		blended.fNumber = std::lerp(from.fNumber, to.fNumber, lensShare);
	}
	else
	{
		const ShotPose &lens = to.depthOfField > 0.0f ? to : from;
		blended.focus = lens.focus;
		blended.fNumber = lens.fNumber;
	}
	return blended;
}


double BlendShare(double elapsed, double length)
{
	return Math::Ease(Math::Easing::InOutCubic, static_cast<float>(elapsed / length));
}


float FadeAt(const Sequence &sequence, double time)
{
	const std::vector<SequenceFadeKey> &keys = sequence.fade;
	if (keys.empty())
		return 0.0f;
	const auto next = std::ranges::upper_bound(keys, time, {}, &SequenceFadeKey::time);
	if (next == keys.begin())
		return keys.front().amount;
	if (next == keys.end())
		return keys.back().amount;
	const SequenceFadeKey &before = *(next - 1);
	const auto share = static_cast<float>((time - before.time) / (next->time - before.time));
	return before.amount + (next->amount - before.amount) * share;
}
} // namespace


Sequence ReadSequence(std::string_view text, std::string_view name)
{
	RegisterTypes();
	const auto record = Serialise::YamlArchive::ReadNamed<SequenceRecord>(
	    text, Serialise::FormatVersion{kSequenceVersion}, std::format("Sequence '{}'", name));
	Sequence sequence;
	if (record.shots.empty())
		Refuse(name, "it has no shots");
	for (std::size_t index = 0; index < record.shots.size(); ++index)
	{
		sequence.shots.push_back(ToShot(sequence, record.shots[index], index, name));
		sequence.duration += sequence.shots.back().duration;
	}
	if (!std::isfinite(record.blendOut) || record.blendOut < 0.0 || record.blendOut > sequence.duration)
		Refuse(name, "its blend out is longer than it is, or less than no time");
	sequence.blendOut = record.blendOut;
	if (!(record.letterbox >= 0.0f) || !(record.letterbox < 0.5f))
		Refuse(name, "its letterbox's bars are each from none to under half the frame");
	sequence.letterbox = record.letterbox;
	if (record.grade)
	{
		if (record.grade->lut.empty() || !(record.grade->strength >= 0.0f) ||
		    !(record.grade->strength <= 1.0f))
			Refuse(name, "its grade names a table, and its strength is from 0 to 1");
		sequence.gradeLut = record.grade->lut;
		sequence.gradeStrength = record.grade->strength;
	}
	if (!Math::IsFinite(record.fadeColor) || glm::any(glm::lessThan(record.fadeColor, glm::vec3{0.0f})))
		Refuse(name, "its fade's colour is not a colour");
	sequence.fadeColor = record.fadeColor;
	for (std::size_t key = 0; key < record.fade.size(); ++key)
	{
		const FadeKeyRecord &fade = record.fade[key];
		if (!std::isfinite(fade.time) || fade.time < 0.0 || fade.time > sequence.duration ||
		    (key > 0 && !(fade.time > record.fade[key - 1].time)))
			Refuse(name, "its fade's times are not rising within it");
		if (!(fade.amount >= 0.0f) || !(fade.amount <= 1.0f))
			Refuse(name, "its fade has an amount other than from 0 to 1");
		sequence.fade.push_back({fade.time, fade.amount});
	}
	for (const EventRecord &event : record.events)
	{
		if (event.name.empty())
			Refuse(name, "it has an event of no name");
		if (!std::isfinite(event.time) || event.time < 0.0 || event.time > sequence.duration)
			Refuse(name, std::format("its event '{}' is not within it", event.name));
		sequence.events.push_back({event.time, event.name});
	}

	// In time order, which playback crosses them in; events at one time keep the file's order.
	std::ranges::stable_sort(sequence.events, {}, &SequenceEvent::time);
	for (const TagRecord &tag : record.tags)
	{
		if (tag.role.empty() || !Animation::IsTag(tag.tag))
			Refuse(
			    name, std::format(
			              "its tag track '{}' on role '{}' has no role or is not a tag (dotted names: "
			              "face.mood)",
			              tag.tag, tag.role));
		if (!std::isfinite(tag.start) || !std::isfinite(tag.end) || tag.start < 0.0 ||
		    !(tag.end > tag.start) || tag.end > sequence.duration)
			Refuse(name, std::format("its tag track '{}' is not a span within it", tag.tag));
		sequence.tags.push_back({RoleIndex(sequence, tag.role), tag.tag, tag.start, tag.end});
	}
	return sequence;
}


glm::dvec3 RailPoint(const SequenceShot &shot, double share)
{
	if (shot.rail.size() == 1)
		return shot.rail.front();
	const double length = std::clamp(share, 0.0, 1.0) * shot.lengths.back();

	// The samples either side of the length, and the share of the way between them.
	const auto after = std::ranges::upper_bound(shot.lengths, length);
	const auto sample = static_cast<std::size_t>(
	    std::clamp<std::ptrdiff_t>(after - shot.lengths.begin(), 1, std::ssize(shot.lengths) - 1));
	const double from = shot.lengths[sample - 1];
	const double to = shot.lengths[sample];
	const double between = to > from ? (length - from) / (to - from) : 0.0;
	const double parameter =
	    (static_cast<double>(sample - 1) + between) / static_cast<double>(kRailSamples);
	const std::size_t span = std::min(static_cast<std::size_t>(parameter), shot.rail.size() - 2);
	return Math::CatmullRomSpan(shot.rail, span, parameter - static_cast<double>(span));
}


SequenceView SampleSequence(
    const Sequence &sequence, double time, std::span<const glm::dmat4> roles, const CameraPose &game,
    float gameFovDegrees)
{
	SequenceView view;
	view.fade = FadeAt(sequence, time);
	if (!(time >= 0.0) || !(time < sequence.duration))
	{
		view.pose = game;
		view.verticalFovDegrees = gameFovDegrees;
		return view;
	}
	std::size_t index = 0;
	double start = 0.0;
	while (index + 1 < sequence.shots.size() && time >= start + sequence.shots[index].duration)
		start += sequence.shots[index++].duration;
	const SequenceShot &shot = sequence.shots[index];
	const double local = time - start;
	ShotPose pose = PoseAt(shot, local, roles, gameFovDegrees);
	double weight = 1.0;
	if (local < shot.blend)
	{
		// From the game's camera, or from the shot before, held where it ended.
		const double share = BlendShare(local, shot.blend);
		const ShotPose from = index == 0
		                          ? GamePose(game, gameFovDegrees, pose)
		                          : PoseAt(
		                                sequence.shots[index - 1], sequence.shots[index - 1].duration,
		                                roles, gameFovDegrees);
		const glm::dvec3 around = FrameOf(shot.around, roles).position;
		pose = Blend(from, pose, share, shot.around != kNoRole ? &around : nullptr);
		if (index == 0)
			weight = share;
	}
	if (const double left = sequence.duration - time; left < sequence.blendOut)
	{
		const double share = BlendShare(left, sequence.blendOut);
		pose = Blend(GamePose(game, gameFovDegrees, pose), pose, share);
		weight *= share;
	}
	view.pose = pose.pose;
	view.verticalFovDegrees = pose.fov;
	view.weight = static_cast<float>(weight);
	view.letterbox = sequence.letterbox * view.weight;
	view.focus = pose.focus;
	view.fNumber = pose.fNumber;
	view.depthOfField = pose.depthOfField;
	view.cinematicHair = pose.cinematicHair;
	return view;
}


void RegisterSequenceLoader(Resource::ResourceManager &resources)
{
	// Before any decode on the worker, which reads the reflection tables.
	RegisterTypes();
	resources.RegisterTextLoader<Sequence>(&ReadSequence);
}
} // namespace Jettison::Scene
