#include <jettison/scene/Sequence.h>

#include "FlickerFile.h"
#include "Rail.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <optional>
#include <string_view>
#include <type_traits>

#include <jettison/animation/ControlFile.h>
#include <jettison/animation/Rig.h>
#include <jettison/core/Text.h>
#include <jettison/math/Random.h>
#include <jettison/math/Spline.h>
#include <jettison/math/Vector.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/serialise/Archive.h>

namespace Jettison::Scene
{
namespace
{
// What a shot's exposure says in a value's place to have it adapt as an eye does.
constexpr std::string_view kEyeExposure = "eye";

// The widest field of view and the furthest roll either way, in degrees.
constexpr float kHalfTurnDegrees = 180.0f;

// The widest a dolly zoom opens, in degrees, as the camera comes up to what it holds: past it a
// perspective's edges are too stretched to be a picture.
constexpr double kWidestDollyZoom = 150.0;

// How far off a shot that looks at nothing is taken to look, in metres, for a blend to or from it to
// have a point to move.
constexpr double kFreeReach = 10.0;

// The most of a handheld camera's strength and its speed: ten times a steady hand's is past any
// picture that can be watched.
constexpr float kMostHandheld = 10.0f;

// A hand's sway at a strength of 1, a best guess at a steady operator's: the furthest it turns about
// each axis (up, across and the view), in degrees, and drifts along each of the frame's, in metres.
constexpr glm::dvec3 kSwayDegrees{0.6, 0.6, 0.3};
constexpr double kDriftMetres = 0.015;

// The waves a sway is the sum of, each in turns a second at a speed of 1 and with its share of the
// whole: a slow drift, a breath, and a tremor.
struct SwayWave
{
	double rate;
	double share;
};
constexpr std::array kSwayWaves{SwayWave{0.25, 0.6}, SwayWave{0.7, 0.3}, SwayWave{1.9, 0.1}};

// How far a seed moves a wave's rate either way, as a share of it, so no two channels keep step.
constexpr double kSwaySpread = 0.2;

struct FadeKeyRecord
{
	double time{};
	float amount{};
};

struct EventRecord
{
	double time{};
	std::string name;
	std::string role;
};

// A key of each of a shot's tracks, its value given alone where it has no time (Attribute::Alone).
struct NumberKeyRecord
{
	std::optional<double> time;
	float value{};
	std::optional<Math::Easing> easing;
};

struct RailKeyRecord
{
	std::optional<double> time;
	glm::dvec3 at{0.0};
	std::optional<Math::Easing> easing;
};

struct AimKeyRecord
{
	std::optional<double> time;
	std::string role;
	glm::dvec3 at{0.0};
	std::optional<Math::Easing> easing;
};

struct FocusKeyRecord
{
	std::optional<double> time;
	float value{};
	std::string role;
	std::optional<glm::dvec3> at;
	std::optional<Math::Easing> easing;
};

struct ColorKeyRecord
{
	std::optional<double> time;
	glm::vec3 value{0.0f};
	std::optional<Math::Easing> easing;
};

struct LightTrackRecord
{
	std::vector<std::string> roles;
	double delay{};
	std::vector<NumberKeyRecord> brightness;
	std::vector<ColorKeyRecord> color;
	std::optional<Math::Flicker> flicker;
	bool hold{};
};

struct HandheldRecord
{
	float strength{1.0f};
	float speed{1.0f};
	std::uint64_t seed{};
};

struct ShotRecord
{
	double duration{};
	double blend{};
	std::string frame;
	std::string follow;
	double lag{};
	std::vector<RailKeyRecord> rail;
	Math::Easing easing{Math::Easing::InOutCubic};
	std::string look;
	std::vector<AimKeyRecord> lookAt;
	std::vector<NumberKeyRecord> pan;
	std::vector<NumberKeyRecord> tilt;
	std::string around;
	std::vector<NumberKeyRecord> fov;
	std::optional<float> dollyZoom;
	std::optional<glm::vec2> framing;
	std::vector<NumberKeyRecord> roll;
	float aperture{};
	std::vector<FocusKeyRecord> focus;
	std::optional<HandheldRecord> handheld;
	std::string camera;
	float shutter{};
	float flares{};
	bool cinematicHair{};
	std::optional<std::string> exposure;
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
	std::string blendOutAround;
	SequenceLoop loop{SequenceLoop::Once};
	glm::vec3 fadeColor{0.0f};
	std::vector<FadeKeyRecord> fade;
	std::vector<ShotRecord> shots;
	std::vector<EventRecord> events;
	std::vector<TagRecord> tags;
	std::vector<LightTrackRecord> lights;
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
		    .Value<Math::Easing::OutElastic>("outElastic")
		    .Value<Math::Easing::Step>("step");
		RegisterType<FadeKeyRecord>("Scene.SequenceFadeKey")
		    .Field<&FadeKeyRecord::time>("time", Attribute::Saved)
		    .Field<&FadeKeyRecord::amount>("amount", Attribute::Saved);
		RegisterType<EventRecord>("Scene.SequenceEvent")
		    .Field<&EventRecord::time>("time", Attribute::Saved)
		    .Field<&EventRecord::name>("name", Attribute::Saved)
		    .Field<&EventRecord::role>("role", Attribute::Saved);
		RegisterEnum<SequenceLoop>("Scene.SequenceLoop")
		    .Value<SequenceLoop::Once>("once")
		    .Value<SequenceLoop::Round>("round")
		    .Value<SequenceLoop::Back>("back");
		RegisterType<NumberKeyRecord>("Scene.SequenceKey")
		    .Field<&NumberKeyRecord::time>("time", Attribute::Saved)
		    .Field<&NumberKeyRecord::value>("value", Attribute::Saved | Attribute::Alone)
		    .Field<&NumberKeyRecord::easing>("easing", Attribute::Saved);
		RegisterType<RailKeyRecord>("Scene.SequenceRailKey")
		    .Field<&RailKeyRecord::time>("time", Attribute::Saved)
		    .Field<&RailKeyRecord::at>("at", Attribute::Saved | Attribute::Alone)
		    .Field<&RailKeyRecord::easing>("easing", Attribute::Saved);
		RegisterType<AimKeyRecord>("Scene.SequenceAimKey")
		    .Field<&AimKeyRecord::time>("time", Attribute::Saved)
		    .Field<&AimKeyRecord::role>("role", Attribute::Saved)
		    .Field<&AimKeyRecord::at>("at", Attribute::Saved | Attribute::Alone)
		    .Field<&AimKeyRecord::easing>("easing", Attribute::Saved);
		RegisterType<FocusKeyRecord>("Scene.SequenceFocusKey")
		    .Field<&FocusKeyRecord::time>("time", Attribute::Saved)
		    .Field<&FocusKeyRecord::value>("value", Attribute::Saved | Attribute::Alone)
		    .Field<&FocusKeyRecord::role>("role", Attribute::Saved)
		    .Field<&FocusKeyRecord::at>("at", Attribute::Saved)
		    .Field<&FocusKeyRecord::easing>("easing", Attribute::Saved);
		RegisterType<ColorKeyRecord>("Scene.SequenceColorKey")
		    .Field<&ColorKeyRecord::time>("time", Attribute::Saved)
		    .Field<&ColorKeyRecord::value>("value", Attribute::Saved | Attribute::Alone)
		    .Field<&ColorKeyRecord::easing>("easing", Attribute::Saved);
		RegisterFlicker();
		RegisterType<LightTrackRecord>("Scene.SequenceLight")
		    .Field<&LightTrackRecord::roles>("roles", Attribute::Saved)
		    .Field<&LightTrackRecord::delay>("delay", Attribute::Saved)
		    .Field<&LightTrackRecord::brightness>("brightness", Attribute::Saved)
		    .Field<&LightTrackRecord::color>("color", Attribute::Saved)
		    .Field<&LightTrackRecord::flicker>("flicker", Attribute::Saved)
		    .Field<&LightTrackRecord::hold>("hold", Attribute::Saved);
		RegisterType<HandheldRecord>("Scene.SequenceHandheld")
		    .Field<&HandheldRecord::strength>("strength", Attribute::Saved | Attribute::Alone)
		    .Field<&HandheldRecord::speed>("speed", Attribute::Saved)
		    .Field<&HandheldRecord::seed>("seed", Attribute::Saved);
		RegisterType<ShotRecord>("Scene.SequenceShot")
		    .Field<&ShotRecord::duration>("duration", Attribute::Saved)
		    .Field<&ShotRecord::blend>("blend", Attribute::Saved)
		    .Field<&ShotRecord::frame>("frame", Attribute::Saved)
		    .Field<&ShotRecord::follow>("follow", Attribute::Saved)
		    .Field<&ShotRecord::lag>("lag", Attribute::Saved)
		    .Field<&ShotRecord::rail>("rail", Attribute::Saved)
		    .Field<&ShotRecord::easing>("easing", Attribute::Saved)
		    .Field<&ShotRecord::look>("look", Attribute::Saved)
		    .Field<&ShotRecord::lookAt>("lookAt", Attribute::Saved)
		    .Field<&ShotRecord::pan>("pan", Attribute::Saved)
		    .Field<&ShotRecord::tilt>("tilt", Attribute::Saved)
		    .Field<&ShotRecord::around>("around", Attribute::Saved)
		    .Field<&ShotRecord::fov>("fov", Attribute::Saved)
		    .Field<&ShotRecord::dollyZoom>("dollyZoom", Attribute::Saved)
		    .Field<&ShotRecord::framing>("framing", Attribute::Saved)
		    .Field<&ShotRecord::roll>("roll", Attribute::Saved)
		    .Field<&ShotRecord::aperture>("aperture", Attribute::Saved)
		    .Field<&ShotRecord::focus>("focus", Attribute::Saved)
		    .Field<&ShotRecord::handheld>("handheld", Attribute::Saved)
		    .Field<&ShotRecord::camera>("camera", Attribute::Saved)
		    .Field<&ShotRecord::shutter>("shutter", Attribute::Saved, Reflect::kShare)
		    .Field<&ShotRecord::flares>("flares", Attribute::Saved, Reflect::kShare)
		    .Field<&ShotRecord::cinematicHair>("cinematicHair", Attribute::Saved)
		    .Field<&ShotRecord::exposure>("exposure", Attribute::Saved);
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
		    .Field<&SequenceRecord::blendOutAround>("blendOutAround", Attribute::Saved)
		    .Field<&SequenceRecord::loop>("loop", Attribute::Saved)
		    .Field<&SequenceRecord::fadeColor>("fadeColor", Attribute::Saved)
		    .Field<&SequenceRecord::fade>("fade", Attribute::Saved)
		    .Field<&SequenceRecord::shots>("shots", Attribute::Saved)
		    .Field<&SequenceRecord::events>("events", Attribute::Saved)
		    .Field<&SequenceRecord::tags>("tags", Attribute::Saved)
		    .Field<&SequenceRecord::lights>("lights", Attribute::Saved);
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


// Whether the keys are timed, their times rising within the shot; nothing for keys that are neither
// timed nor all values alone.
template <typename Record>
std::optional<bool> AreTimed(const std::vector<Record> &records, double duration)
{
	const bool timed = !records.empty() && records.front().time.has_value();
	double last = -1.0;
	for (const Record &record : records)
	{
		if (record.time.has_value() != timed || (!timed && record.easing))
			return std::nullopt;
		if (!timed)
			continue;
		if (!(*record.time >= 0.0) || !(*record.time > last) || !(*record.time <= duration))
			return std::nullopt;
		last = *record.time;
	}
	return timed;
}


// A field as its track: its keys at their times, each eased as given where it says nothing, or one
// value held, or two from the start to the end of the duration. Nothing for any other field, or for a
// value ValueOf gives nothing for.
template <typename Record, typename Convert>
auto ToTrack(const std::vector<Record> &records, double duration, Math::Easing easing, Convert ValueOf)
    -> std::optional<SequenceTrack<typename std::invoke_result_t<Convert, const Record &>::value_type>>
{
	const std::optional<bool> timed = AreTimed(records, duration);
	if (!timed || (!*timed && records.size() > 2))
		return std::nullopt;
	SequenceTrack<typename std::invoke_result_t<Convert, const Record &>::value_type> track;
	for (const Record &record : records)
	{
		const auto value = ValueOf(record);
		if (!value)
			return std::nullopt;
		const double time = *timed ? *record.time : track.empty() ? 0.0 : duration;
		track.push_back({time, *value, record.easing.value_or(easing)});
	}
	return track;
}


// The rail's points and their lengths, a point its keys wait at once, and how far along it the camera
// is as they have it: at even speed from its start to its end, where they have no times.
void LayRail(
    const ShotRecord &record, const std::string &where, std::string_view file, SequenceShot &shot)
{
	const std::optional<bool> timed = AreTimed(record.rail, record.duration);
	if (!timed)
		Refuse(
		    file, where + " has a rail whose keys are neither all points alone nor all at times that "
		                  "rise within it");
	std::vector<std::size_t> places;
	for (std::size_t key = 0; key < record.rail.size(); ++key)
	{
		const glm::dvec3 &point = record.rail[key].at;
		if (!Math::IsFinite(point))
			Refuse(file, where + " has a rail point that is not finite");
		const bool again = !shot.rail.empty() && point == shot.rail.back();
		if (again && !*timed)
			Refuse(file, std::format("{} has rail point {} twice in a row", where, key + 1));
		if (!again)
			shot.rail.push_back(point);
		places.push_back(shot.rail.size() - 1);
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
	if (!*timed)
	{
		shot.travel = {{0.0, 0.0f, record.easing}, {record.duration, 1.0f, record.easing}};
		return;
	}
	for (std::size_t key = 0; key < places.size(); ++key)
	{
		const double length = shot.lengths.back();
		const double share = length > 0.0 ? shot.lengths[places[key] * kRailSamples] / length : 0.0;
		shot.travel.push_back(
		    {*record.rail[key].time, static_cast<float>(share),
		     record.rail[key].easing.value_or(record.easing)});
	}
}


SequenceShot ToShot(
    Sequence &sequence, const ShotRecord &record, std::size_t index, std::string_view file)
{
	const std::string where = std::format("shot {}", index + 1);
	if (!std::isfinite(record.duration) || !(record.duration > 0.0))
		Refuse(file, where + " has no duration: it lasts more than no seconds");
	if (!std::isfinite(record.blend) || record.blend < 0.0 || record.blend > record.duration)
		Refuse(file, where + " blends in for longer than it lasts, or for less than no time");
	const bool turned = !record.pan.empty() || !record.tilt.empty();
	const bool drawn = !record.camera.empty();
	const bool looks = !record.look.empty() || !record.lookAt.empty();
	if (drawn && (turned || looks || !record.rail.empty() || !record.fov.empty() || record.dollyZoom ||
	              record.framing || !record.roll.empty()))
		Refuse(file, where + " has a glTF's camera and a rail, an aim, a zoom or a roll of its own");
	if (turned && (looks || record.dollyZoom || record.framing))
		Refuse(file, where + " is turned by a pan or a tilt and looks at a point too");
	if (record.dollyZoom && !record.fov.empty())
		Refuse(file, where + " has a dolly zoom and a field of view");
	if (record.dollyZoom && (!std::isfinite(*record.dollyZoom) || !(*record.dollyZoom > 0.0f)))
		Refuse(file, where + " has a dolly zoom of other than metres above 0");
	if (record.framing && (glm::any(glm::lessThan(*record.framing, glm::vec2{0.0f})) ||
	                       glm::any(glm::greaterThan(*record.framing, glm::vec2{1.0f})) ||
	                       !Math::IsFinite(*record.framing)))
		Refuse(file, where + " has a framing of other than two shares of the frame from 0 to 1");
	if (!std::isfinite(record.lag) || record.lag < 0.0 || (record.lag > 0.0 && record.follow.empty()))
		Refuse(file, where + " has a lag that is not seconds behind a role it follows");
	if (record.rail.empty() && !drawn)
		Refuse(file, where + " has no rail: a point at least, where the camera is");

	SequenceShot shot;
	shot.duration = record.duration;
	shot.blend = record.blend;
	shot.frame = RoleIndex(sequence, record.frame);
	const std::size_t look = RoleIndex(sequence, record.look);
	shot.around = RoleIndex(sequence, record.around);
	shot.follow = RoleIndex(sequence, record.follow);
	shot.lag = record.lag;
	shot.camera = record.camera;
	if (!drawn)
		LayRail(record, where, file, shot);

	if (!turned && !drawn)
	{
		auto aim = ToTrack(
		    record.lookAt, record.duration, record.easing,
		    [&](const AimKeyRecord &key) -> std::optional<SequencePoint>
		    {
			    if (!Math::IsFinite(key.at))
				    return std::nullopt;
			    return SequencePoint{key.role.empty() ? look : RoleIndex(sequence, key.role), key.at};
		    });
		if (!aim)
			Refuse(
			    file, where + " looks at a point that is not finite, or at other than one or two "
			                  "points or keys of them whose times rise within it");
		shot.aim = std::move(*aim);
		if (shot.aim.empty())
			shot.aim.push_back({0.0, {look, glm::dvec3{0.0}}, record.easing});
	}

	const auto numbers =
	    [&](const std::vector<NumberKeyRecord> &records, std::string_view what, auto taken)
	{
		auto track = ToTrack(
		    records, record.duration, record.easing, [&](const NumberKeyRecord &key)
		    { return taken(key.value) ? std::optional{key.value} : std::nullopt; });
		if (!track)
			Refuse(
			    file,
			    std::format("{} has {}, or keys of them whose times rise within it", where, what));
		return std::move(*track);
	};
	const auto finite = [](float angle) { return std::isfinite(angle); };
	shot.pan = numbers(record.pan, "a pan of other than one or two angles in degrees", finite);
	shot.tilt = numbers(record.tilt, "a tilt of other than one or two angles in degrees", finite);
	shot.fov = numbers(
	    record.fov, "a field of view of other than one or two angles from 0 to 180 degrees",
	    [](float fov) { return fov > 0.0f && fov < kHalfTurnDegrees; });
	shot.roll = numbers(
	    record.roll, "a roll of other than one or two angles from -180 to 180 degrees",
	    [](float roll) { return std::abs(roll) <= kHalfTurnDegrees; });
	shot.dollyZoom = record.dollyZoom.value_or(0.0f);
	shot.framing = record.framing;

	// An aperture of 0 is none.
	if (record.aperture != 0.0f && (std::isnan(record.aperture) || record.aperture < kLeastFNumber ||
	                                record.aperture > kMostFNumber))
		Refuse(
		    file, std::format(
		              "{} has an aperture that is not a real lens's f-number, from f/{} to f/{}", where,
		              kLeastFNumber, kMostFNumber));
	auto focus = ToTrack(
	    record.focus, record.duration, record.easing,
	    [&](const FocusKeyRecord &key) -> std::optional<SequenceFocus>
	    {
		    if (key.role.empty() && !key.at)
			    return key.value >= kNearestFocus && key.value <= kFarthestFocus
			               ? std::optional{SequenceFocus{key.value, {}}}
			               : std::nullopt;
		    const glm::dvec3 at = key.at.value_or(glm::dvec3{0.0});
		    if (key.value != 0.0f || !Math::IsFinite(at))
			    return std::nullopt;
		    return SequenceFocus{0.0f, {RoleIndex(sequence, key.role), at}};
	    });
	if (!focus)
		Refuse(
		    file,
		    std::format(
		        "{} has a focus of other than one or two distances a real lens focuses at, from {} "
		        "to {} metres, or points in place of them, or keys of either whose times rise within "
		        "it",
		        where, kNearestFocus, kFarthestFocus));
	shot.focus = std::move(*focus);
	if (!shot.focus.empty() && record.aperture == 0.0f)
		Refuse(file, where + " has a focus but no aperture: a depth of field is an f-number's");
	if (record.aperture != 0.0f && shot.focus.empty() && shot.aim.empty())
		Refuse(file, where + " has an aperture, no focus, and no point it looks at to be focused on");
	shot.fNumber = record.aperture;

	if (record.handheld)
	{
		const HandheldRecord &hand = *record.handheld;
		if (!(hand.strength >= 0.0f) || !(hand.strength <= kMostHandheld) || !(hand.speed > 0.0f) ||
		    !(hand.speed <= kMostHandheld))
			Refuse(
			    file, std::format(
			              "{} is handheld by a strength other than from 0 to {}, or a speed other than "
			              "above 0 to {}",
			              where, kMostHandheld, kMostHandheld));
		shot.handheld = {hand.strength, hand.speed, hand.seed};
	}
	shot.eyeAdapts = record.exposure == kEyeExposure;
	if (record.exposure && !shot.eyeAdapts)
	{
		shot.exposure = Core::ParseNumber<float>(*record.exposure);
		if (!shot.exposure ||
		    !(*shot.exposure >= kLeastExposureValue && *shot.exposure <= kMostExposureValue))
			Refuse(
			    file, std::format(
			              "{} has an exposure other than a value from {} to {}, or {}", where,
			              kLeastExposureValue, kMostExposureValue, kEyeExposure));
	}
	shot.shutter = record.shutter;
	shot.flares = record.flares;
	shot.cinematicHair = record.cinematicHair;
	return shot;
}

SequenceLight ToLight(Sequence &sequence, const LightTrackRecord &record, std::string_view file)
{
	if (record.roles.empty() || std::ranges::any_of(record.roles, &std::string::empty))
		Refuse(file, "it has a light track on no role");
	SequenceLight light;
	for (const std::string &role : record.roles)
	{
		const std::size_t index = RoleIndex(sequence, role);
		const auto lights = [index](const SequenceLight &track)
		{ return std::ranges::find(track.roles, index) != track.roles.end(); };
		if (lights(light) || std::ranges::any_of(sequence.lights, lights))
			Refuse(file, std::format("its light '{}' is lit twice", role));
		light.roles.push_back(index);
	}
	const std::string where = std::format("its light track on '{}'", record.roles.front());
	if (!Math::FiniteNonNegative(record.delay))
		Refuse(file, where + " has a delay that is not seconds from 0");
	light.delay = record.delay;
	auto brightness = ToTrack(
	    record.brightness, sequence.duration, Math::Easing::Linear, [](const NumberKeyRecord &key)
	    { return Math::FiniteNonNegative(key.value) ? std::optional{key.value} : std::nullopt; });
	if (!brightness)
		Refuse(
		    file, where + " has a brightness of other than one or two shares from 0, or keys of them "
		                  "whose times rise within it");
	light.brightness = std::move(*brightness);
	auto color = ToTrack(
	    record.color, sequence.duration, Math::Easing::Linear,
	    [](const ColorKeyRecord &key)
	    {
		    const bool is = Math::FiniteNonNegative(key.value.r) &&
		                    Math::FiniteNonNegative(key.value.g) &&
		                    Math::FiniteNonNegative(key.value.b);
		    return is ? std::optional{key.value} : std::nullopt;
	    });
	if (!color)
		Refuse(
		    file, where + " has a colour of other than one or two colours, or keys of them whose times "
		                  "rise within it");
	light.color = std::move(*color);
	if (record.flicker && !IsFlicker(*record.flicker))
		Refuse(file, where + " flickers from no time, or strikes other than 0 to 100 times");
	light.flicker = record.flicker;
	light.hold = record.hold;
	return light;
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
	float shutter{0.0f};
	float flares{0.0f};
	bool cinematicHair{false};

	// The exposure value held over the scene's, and how much of it is shown.
	float exposure{0.0f};
	float exposureHeld{0.0f};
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


// Where a time is among a track's keys: the keys either side, one key twice before the first and past
// the last, and the share of the way between them. An easing that goes past its end is held there: past
// it a zoom can reach no angle, and a rail has no more of itself.
struct KeySpan
{
	std::size_t from;
	std::size_t to;
	float share;
};

template <typename Value> KeySpan SpanAt(const SequenceTrack<Value> &track, double time)
{
	const auto next = std::ranges::upper_bound(track, time, {}, &SequenceKey<Value>::time);
	const auto to = static_cast<std::size_t>(next - track.begin());
	if (to == 0 || to == track.size())
	{
		const std::size_t held = to == 0 ? 0 : to - 1;
		return {held, held, 0.0f};
	}
	const double before = track[to - 1].time;
	const auto passed = static_cast<float>((time - before) / (next->time - before));
	return {to - 1, to, std::clamp(Math::Ease(next->easing, passed), 0.0f, 1.0f)};
}


// The track's number at a time, or the one given for a track of none. std::lerp ends on the end's own
// value; from + (to - from) loses a near end after a far one.
float NumberAt(const SequenceTrack<float> &track, double time, float otherwise)
{
	if (track.empty())
		return otherwise;
	const KeySpan span = SpanAt(track, time);
	return std::lerp(track[span.from].value, track[span.to].value, span.share);
}


// A light's flicker of an index in its track, by a seed of its own.
Math::Flicker FlickerOf(const SequenceLight &light, std::size_t index)
{
	Math::Flicker flicker = *light.flicker;
	flicker.seed += index;
	return flicker;
}


glm::dvec3 PlaceOf(
    const SequencePoint &point, const CameraPose &frame, std::span<const glm::dmat4> roles)
{
	const CameraPose of = point.role == kNoRole ? frame : FrameOf(point.role, roles);
	return of.position + of.orientation * point.at;
}


// Where a track of points is at a time: along a spline through all of them where they are then, so it
// passes each as it is, whatever they ride. Taken from the camera, which they are near.
glm::dvec3 AimAt(
    const SequenceTrack<SequencePoint> &track, double time, const CameraPose &frame,
    const glm::dvec3 &camera, std::span<const glm::dmat4> roles)
{
	const KeySpan span = SpanAt(track, time);
	if (span.from == span.to)
		return PlaceOf(track[span.from].value, frame, roles);
	std::vector<glm::dvec3> points;
	points.reserve(track.size());
	for (const SequenceKey<SequencePoint> &key : track)
		points.push_back(PlaceOf(key.value, frame, roles) - camera);
	return camera + Math::CatmullRomSpan(points, span.from, span.share);
}


// One of a hand's motions at a time in its shot, from -1 to 1. It comes of the seed and the time alone,
// so it is the same in every run and at every frame rate; and each wave is whole turns of the shot, so
// a shot played round again goes on from its end with no step.
double SwayAt(const SequenceHandheld &handheld, std::uint64_t channel, double time, double duration)
{
	Math::Random random = Math::Random::FromKeys(handheld.seed, channel);
	double sway = 0.0;
	for (const SwayWave &wave : kSwayWaves)
	{
		const double spread = 1.0 + kSwaySpread * (2.0 * random.NextDouble() - 1.0);
		const double turns = std::max(1.0, std::round(wave.rate * spread * handheld.speed * duration));
		const double phase = random.NextDouble();
		sway += wave.share * std::sin(2.0 * std::numbers::pi * (turns * time / duration + phase));
	}
	return sway * handheld.strength;
}


// A hand's three motions from a channel on.
glm::dvec3 SwaysAt(const SequenceShot &shot, std::uint64_t channel, double time)
{
	return {
	    SwayAt(shot.handheld, channel, time, shot.duration),
	    SwayAt(shot.handheld, channel + 1, time, shot.duration),
	    SwayAt(shot.handheld, channel + 2, time, shot.duration)};
}


// The orientation, level in the axes given, that has the aim along a ray of the camera's: tilted until
// the ray is as steep as the aim, then panned until it is along it.
glm::dquat Framed(const glm::dvec3 &aim, const glm::dquat &axes, const glm::dvec3 &ray)
{
	const double distance = glm::length(aim);
	const glm::dvec3 to =
	    distance > kNoAim ? glm::conjugate(axes) * aim / distance : glm::dvec3{0.0, 0.0, -1.0};
	const glm::dvec3 from = glm::normalize(ray);
	const double steepest = std::hypot(from.y, from.z);
	const double tilt = std::asin(std::clamp(to.y / steepest, -1.0, 1.0)) - std::atan2(from.y, -from.z);
	const glm::dquat tilted = glm::angleAxis(tilt, glm::dvec3{1.0, 0.0, 0.0});
	const glm::dvec3 ahead = tilted * from;
	const double pan = std::atan2(to.x, to.z) - std::atan2(ahead.x, ahead.z);
	return axes * glm::angleAxis(pan, glm::dvec3{0.0, 1.0, 0.0}) * tilted;
}


ShotPose PoseAt(
    const Sequence &sequence, std::size_t index, double time, std::span<const glm::dmat4> roles,
    float gameFov, const SequencePlay &play)
{
	const SequenceShot &shot = sequence.shots[index];
	const bool swayed = shot.handheld.strength > 0.0f;
	CameraPose frame = FrameOf(shot.frame, roles);
	if (shot.follow != kNoRole)
	{
		frame.position = FrameOf(shot.follow, roles).position;
		if (index < play.lags.size())
			frame.position += frame.orientation * play.lags[index].offset;
	}
	const Animation::Rig *const pRig = index < play.cameras.size() ? play.cameras[index] : nullptr;
	Animation::CameraSample drawn;
	if (pRig != nullptr)
		drawn = pRig->SampleCamera(
		    0, pRig->clips.empty() ? nullptr : &pRig->clips.front(), static_cast<float>(time));

	glm::dvec3 position =
	    frame.position + frame.orientation * (shot.rail.empty()
	                                              ? glm::dvec3{drawn.position}
	                                              : RailPoint(shot, NumberAt(shot.travel, time, 0.0f)));
	if (swayed)
		position += frame.orientation * (SwaysAt(shot, 3, time) * kDriftMetres);
	glm::dvec3 up = frame.orientation * glm::dvec3{0.0, 1.0, 0.0};
	float fov = pRig != nullptr ? glm::degrees(drawn.verticalFov) : NumberAt(shot.fov, time, gameFov);
	double roll = glm::radians(static_cast<double>(NumberAt(shot.roll, time, 0.0f)));

	// The orientation before its roll, for a shot that is not only aimed at its point.
	std::optional<glm::dquat> level;
	glm::dvec3 target;
	if (shot.aim.empty())
	{
		level = pRig != nullptr
		            ? frame.orientation * glm::dquat{drawn.orientation}
		            : frame.orientation *
		                  glm::angleAxis(
		                      glm::radians(static_cast<double>(NumberAt(shot.pan, time, 0.0f))),
		                      glm::dvec3{0.0, 1.0, 0.0}) *
		                  glm::angleAxis(
		                      glm::radians(static_cast<double>(NumberAt(shot.tilt, time, 0.0f))),
		                      glm::dvec3{1.0, 0.0, 0.0});
		target = position + *level * glm::dvec3{0.0, 0.0, -kFreeReach};
	}
	else
	{
		target = AimAt(shot.aim, time, frame, position, roles);
		const glm::dvec3 aim = target - position;

		// Where the aim is framed, as the frame's halves from its centre, right and up, the first by
		// the height too.
		const glm::dvec2 framed =
		    shot.framing
		        ? glm::dvec2{(2.0 * shot.framing->x - 1.0) * play.aspect, 1.0 - 2.0 * shot.framing->y}
		        : glm::dvec2{0.0};
		if (shot.dollyZoom > 0.0f)
		{
			// The frame's half height at the aim's depth is half what it holds. The depth is along the
			// view, which a framing off the centre turns from the aim by more the wider the zoom; this
			// is where the two agree.
			const double slope = 0.5 * shot.dollyZoom / std::max(glm::length(aim), kNoAim);
			const double left = 1.0 - slope * slope * glm::dot(framed, framed);
			const double widest = glm::radians(kWidestDollyZoom);
			fov = static_cast<float>(glm::degrees(
			    left > 0.0 ? std::min(2.0 * std::atan(slope / std::sqrt(left)), widest) : widest));
		}
		if (shot.framing)
		{
			const double half = std::tan(0.5 * glm::radians(static_cast<double>(fov)));
			level = Framed(
			    aim, frame.orientation,
			    glm::angleAxis(roll, glm::dvec3{0.0, 0.0, 1.0}) * glm::dvec3{framed * half, -1.0});
		}
		else if (swayed)
			level = Aimed(aim, frame.orientation, up, 0.0);
	}
	const glm::dvec3 subject = target;
	if (swayed)
	{
		const glm::dvec3 sway = glm::radians(SwaysAt(shot, 0, time) * kSwayDegrees);
		*level = *level * glm::angleAxis(sway.x, glm::dvec3{0.0, 1.0, 0.0}) *
		         glm::angleAxis(sway.y, glm::dvec3{1.0, 0.0, 0.0});
		roll += sway.z;
	}
	if (level)
	{
		up = *level * glm::dvec3{0.0, 1.0, 0.0};
		target = position + *level * glm::dvec3{0.0, 0.0, -glm::length(subject - position)};
	}
	ShotPose pose{
	    {position, level ? *level * glm::angleAxis(roll, glm::dvec3{0.0, 0.0, 1.0})
	                     : Aimed(target - position, frame.orientation, up, roll)},
	    target,
	    fov,
	    up,
	    roll};
	pose.shutter = shot.shutter;
	pose.flares = shot.flares;
	pose.cinematicHair = shot.cinematicHair;
	pose.exposure = shot.exposure.value_or(0.0f);
	pose.exposureHeld = shot.exposure ? 1.0f : 0.0f;
	if (shot.fNumber > 0.0f)
	{
		pose.fNumber = shot.fNumber;
		pose.depthOfField = 1.0f;

		// A point off the centre is sharp at its depth along the view, not at its distance.
		const auto depth = [&](const glm::dvec3 &point)
		{
			const double along =
			    glm::dot(point - position, pose.pose.orientation * glm::dvec3{0.0, 0.0, -1.0});
			return static_cast<float>(std::max(along, static_cast<double>(kNearestFocus)));
		};
		const auto distance = [&](const SequenceFocus &focus)
		{ return focus.distance > 0.0f ? focus.distance : depth(PlaceOf(focus.point, frame, roles)); };
		if (shot.focus.empty())
			pose.focus = level ? depth(subject) : static_cast<float>(glm::length(target - position));
		else
		{
			const KeySpan span = SpanAt(shot.focus, time);
			pose.focus = std::lerp(
			    distance(shot.focus[span.from].value), distance(shot.focus[span.to].value), span.share);
		}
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

	blended.shutter = std::lerp(from.shutter, to.shutter, lensShare);
	blended.flares = std::lerp(from.flares, to.flares, lensShare);

	// And an exposure as a lens does.
	blended.exposureHeld = std::lerp(from.exposureHeld, to.exposureHeld, lensShare);
	if (from.exposureHeld > 0.0f && to.exposureHeld > 0.0f)
		blended.exposure = std::lerp(from.exposure, to.exposure, lensShare);
	else
		blended.exposure = to.exposureHeld > 0.0f ? to.exposure : from.exposure;
	return blended;
}


double BlendShare(double elapsed, double length)
{
	return Math::Ease(Math::Easing::InOutCubic, static_cast<float>(elapsed / length));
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
	sequence.blendOutAround = RoleIndex(sequence, record.blendOutAround);
	sequence.loop = record.loop;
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
		sequence.fade.push_back({fade.time, fade.amount, Math::Easing::Linear});
	}
	for (const EventRecord &event : record.events)
	{
		if (event.name.empty())
			Refuse(name, "it has an event of no name");
		if (!std::isfinite(event.time) || event.time < 0.0 || event.time > sequence.duration)
			Refuse(name, std::format("its event '{}' is not within it", event.name));
		sequence.events.push_back({event.time, event.name, RoleIndex(sequence, event.role)});
	}

	// In time order, which playback crosses them in; events at one time keep the file's order.
	std::ranges::stable_sort(sequence.events, {}, &SequenceEvent::time);
	for (const TagRecord &tag : record.tags)
	{
		if (tag.role.empty() || !Cues::IsName(tag.tag))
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
	for (const LightTrackRecord &light : record.lights)
		sequence.lights.push_back(ToLight(sequence, light, name));
	return sequence;
}


SequenceLightLevel LightLevelAt(const SequenceLight &light, std::size_t index, double time)
{
	const double own = time - light.delay * static_cast<double>(index);
	SequenceLightLevel level{NumberAt(light.brightness, own, 1.0f), {}};
	if (light.flicker)
		level.brightness *= Math::EvaluateFlicker(FlickerOf(light, index), own);
	if (!light.color.empty())
	{
		const KeySpan span = SpanAt(light.color, own);
		level.color = glm::mix(light.color[span.from].value, light.color[span.to].value, span.share);
	}
	return level;
}


SequenceLightLevel HeldLevel(const SequenceLight &light)
{
	SequenceLightLevel level;
	if (!light.brightness.empty())
		level.brightness = light.brightness.back().value;
	if (!light.color.empty())
		level.color = light.color.back().value;
	return level;
}


std::vector<Math::FlickerArc> LightArcsBetween(
    const SequenceLight &light, std::size_t index, double after, double until)
{
	if (!light.flicker)
		return {};
	const double delay = light.delay * static_cast<double>(index);
	std::vector<Math::FlickerArc> arcs =
	    Math::ArcsBetween(FlickerOf(light, index), after - delay, until - delay);
	for (Math::FlickerArc &arc : arcs)
		arc.time += delay;
	return arcs;
}


float FadeAt(const Sequence &sequence, double time)
{
	return NumberAt(sequence.fade, time, 0.0f);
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


void AdvanceLags(
    const Sequence &sequence, std::span<const glm::dmat4> roles, double deltaTime,
    std::vector<SequenceLag> &lags)
{
	lags.resize(sequence.shots.size());
	for (std::size_t index = 0; index < lags.size(); ++index)
	{
		const SequenceShot &shot = sequence.shots[index];
		if (!(shot.lag > 0.0))
			continue;
		const CameraPose frame = FrameOf(shot.frame, roles);
		const glm::dvec3 place =
		    glm::conjugate(frame.orientation) * (FrameOf(shot.follow, roles).position - frame.position);
		SequenceLag &lag = lags[index];
		if (lag.started && deltaTime > 0.0)
		{
			// Behind a role at an even speed it settles to the way gone in the lag's own seconds; what
			// it is off that dies away, whatever the frames.
			const glm::dvec3 trail = (place - lag.place) * (shot.lag / deltaTime);
			const double left = 1.0 - SmoothingFactor(1.0 / shot.lag, deltaTime);
			lag.offset = (lag.offset + trail) * left - trail;
		}
		lag.place = place;
		lag.started = true;
	}
}


SequenceView SampleSequence(
    const Sequence &sequence, double time, std::span<const glm::dmat4> roles, const CameraPose &game,
    float gameFovDegrees, const SequencePlay &play)
{
	SequenceView view;
	view.fade = FadeAt(sequence, time);
	if (!(time >= 0.0) || !(play.ends ? time < sequence.duration : time <= sequence.duration))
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
	ShotPose pose = PoseAt(sequence, index, local, roles, gameFovDegrees, play);
	double weight = 1.0;
	if (local < shot.blend && (index > 0 || play.entry != SequenceEntry::None))
	{
		// From the game's camera, or from the shot before, held where it ended.
		const double share = BlendShare(local, shot.blend);
		const bool fromGame = index == 0 && play.entry == SequenceEntry::Game;
		const std::size_t before = (index == 0 ? sequence.shots.size() : index) - 1;
		const ShotPose from = fromGame ? GamePose(game, gameFovDegrees, pose)
		                               : PoseAt(
		                                     sequence, before, sequence.shots[before].duration, roles,
		                                     gameFovDegrees, play);
		const glm::dvec3 around = FrameOf(shot.around, roles).position;
		pose = Blend(from, pose, share, shot.around != kNoRole ? &around : nullptr);
		if (fromGame)
			weight = share;
	}
	if (const double left = sequence.duration - time; play.ends && left < sequence.blendOut)
	{
		const double share = BlendShare(left, sequence.blendOut);
		const glm::dvec3 around = FrameOf(sequence.blendOutAround, roles).position;
		pose = Blend(
		    GamePose(game, gameFovDegrees, pose), pose, share,
		    sequence.blendOutAround != kNoRole ? &around : nullptr);
		weight *= share;
	}
	view.pose = pose.pose;
	view.verticalFovDegrees = pose.fov;
	view.weight = static_cast<float>(weight);
	view.letterbox = sequence.letterbox * view.weight;
	view.focus = pose.focus;
	view.fNumber = pose.fNumber;
	view.depthOfField = pose.depthOfField;
	view.shutter = pose.shutter;
	view.flares = pose.flares;
	view.shot = index;
	view.cinematicHair = pose.cinematicHair;
	view.exposure = pose.exposure;
	view.exposureHeld = pose.exposureHeld;
	view.eyeAdapts = sequence.shots[index].eyeAdapts;
	return view;
}


void RegisterSequenceLoader(Resource::ResourceManager &resources)
{
	// Before any decode on the worker, which reads the reflection tables.
	RegisterTypes();
	resources.RegisterTextLoader<Sequence>(&ReadSequence);
}
} // namespace Jettison::Scene
