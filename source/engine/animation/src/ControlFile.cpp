#include <jettison/animation/ControlFile.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <span>

#include <jettison/reflect/Reflect.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/serialise/Archive.h>
#include <jettison/vfs/FileSystem.h>

namespace Jettison::Animation
{
namespace
{

struct LayerRecord
{
	std::string name;
	std::vector<std::string> joints;
	std::vector<std::string> shapes;
};

struct RuleRecord
{
	std::vector<std::string> all;
	std::vector<std::string> any;
	std::vector<std::string> none;
	std::string layer;
	std::string clip;
	std::string blend;
	float fade{kDefaultFadeTime};
	float weight{1.0f};
	float speed{1.0f};
	bool loop{true};
	bool voice{false};
	std::map<std::string, float> shapes;
};

// A person's: a knee's or an elbow's bend, an ankle's tilt, a neck's and an eye's turns, in degrees,
// and how fast a head turns to what it is drawn to, in degrees a second.
constexpr glm::vec2 kDefaultFlex{0.0f, 150.0f};
constexpr float kAnySwing = 180.0f;
constexpr float kDefaultTilt = 30.0f;
constexpr glm::vec2 kDefaultTurn{70.0f, 40.0f};
constexpr glm::vec2 kDefaultEyeTurn{35.0f, 25.0f};
constexpr float kDefaultTurnSpeed = 240.0f;

struct SoleRecord
{
	float width{0.0f};
	float heel{0.0f};
	float toe{0.0f};
	float tilt{kDefaultTilt};
};

struct LimbRecord
{
	std::string name;
	std::vector<std::string> joints;
	glm::vec3 bend{0.0f, 0.0f, 1.0f};
	glm::vec2 flex{kDefaultFlex};
	float swing{kAnySwing};
	float fade{kDefaultFadeTime};
	std::optional<SoleRecord> sole;
};

struct LookRecord
{
	std::vector<std::string> joints;
	std::vector<std::string> eyes;
	glm::vec2 turn{kDefaultTurn};
	glm::vec2 eyeTurn{kDefaultEyeTurn};
	float speed{kDefaultTurnSpeed};
	float fade{kDefaultFadeTime};
};

struct ControlFileRecord
{
	std::vector<LayerRecord> layers;
	std::vector<RuleRecord> rules;
	std::vector<LimbRecord> limbs;
	std::optional<LookRecord> look;
};


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<LayerRecord>("Animation.ControlLayer")
		    .Field<&LayerRecord::name>("name", Attribute::Saved)
		    .Field<&LayerRecord::joints>("joints", Attribute::Saved)
		    .Field<&LayerRecord::shapes>("shapes", Attribute::Saved);
		RegisterType<RuleRecord>("Animation.ControlRule")
		    .Field<&RuleRecord::all>("all", Attribute::Saved)
		    .Field<&RuleRecord::any>("any", Attribute::Saved)
		    .Field<&RuleRecord::none>("none", Attribute::Saved)
		    .Field<&RuleRecord::layer>("layer", Attribute::Saved)
		    .Field<&RuleRecord::clip>("clip", Attribute::Saved)
		    .Field<&RuleRecord::blend>("blend", Attribute::Saved)
		    .Field<&RuleRecord::fade>("fade", Attribute::Saved)
		    .Field<&RuleRecord::weight>("weight", Attribute::Saved)
		    .Field<&RuleRecord::speed>("speed", Attribute::Saved)
		    .Field<&RuleRecord::loop>("loop", Attribute::Saved)
		    .Field<&RuleRecord::voice>("voice", Attribute::Saved)
		    .Field<&RuleRecord::shapes>("shapes", Attribute::Saved);
		RegisterType<SoleRecord>("Animation.ControlSole")
		    .Field<&SoleRecord::width>("width", Attribute::Saved)
		    .Field<&SoleRecord::heel>("heel", Attribute::Saved)
		    .Field<&SoleRecord::toe>("toe", Attribute::Saved)
		    .Field<&SoleRecord::tilt>("tilt", Attribute::Saved);
		RegisterType<LimbRecord>("Animation.ControlLimb")
		    .Field<&LimbRecord::name>("name", Attribute::Saved)
		    .Field<&LimbRecord::joints>("joints", Attribute::Saved)
		    .Field<&LimbRecord::bend>("bend", Attribute::Saved)
		    .Field<&LimbRecord::flex>("flex", Attribute::Saved)
		    .Field<&LimbRecord::swing>("swing", Attribute::Saved)
		    .Field<&LimbRecord::fade>("fade", Attribute::Saved)
		    .Field<&LimbRecord::sole>("sole", Attribute::Saved);
		RegisterType<LookRecord>("Animation.ControlLook")
		    .Field<&LookRecord::joints>("joints", Attribute::Saved)
		    .Field<&LookRecord::eyes>("eyes", Attribute::Saved)
		    .Field<&LookRecord::turn>("turn", Attribute::Saved)
		    .Field<&LookRecord::eyeTurn>("eyeTurn", Attribute::Saved)
		    .Field<&LookRecord::speed>("speed", Attribute::Saved)
		    .Field<&LookRecord::fade>("fade", Attribute::Saved);
		RegisterType<ControlFileRecord>("Animation.ControlFile")
		    .Field<&ControlFileRecord::layers>("layers", Attribute::Saved)
		    .Field<&ControlFileRecord::rules>("rules", Attribute::Saved)
		    .Field<&ControlFileRecord::limbs>("limbs", Attribute::Saved)
		    .Field<&ControlFileRecord::look>("look", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


[[noreturn]] void Refuse(std::string_view file, const std::string &what)
{
	throw Serialise::FormatError(std::format("Control file '{}': {}", file, what));
}


std::vector<Core::StringId> Tags(
    std::span<const std::string> tags, std::string_view file, const std::string &where)
{
	std::vector<Core::StringId> ids;
	ids.reserve(tags.size());
	for (const std::string &tag : tags)
	{
		if (!IsTag(tag))
			Refuse(
			    file,
			    std::format("{} names '{}', which is not a tag (dotted names: face.mood)", where, tag));
		ids.emplace_back(tag);
	}
	return ids;
}


// Whether an angle in degrees is from least to most; not for one that is not a number.
bool Within(float degrees, float least, float most)
{
	return degrees >= least && degrees <= most;
}


bool IsLength(float metres)
{
	return std::isfinite(metres) && metres >= 0.0f;
}


constexpr float kHalfTurn = 180.0f;
constexpr float kRightAngle = 90.0f;


ControlLimb ReadLimb(const LimbRecord &record, std::string_view file)
{
	const std::string where = std::format("limb '{}'", record.name);
	ControlLimb limb;
	if (record.joints.size() != limb.joints.size() ||
	    std::ranges::any_of(record.joints, &std::string::empty))
		Refuse(
		    file, where + " is not of three named joints: the one it turns about, the one it bends at "
		                  "and its end");
	std::ranges::copy(record.joints, limb.joints.begin());
	const float bend = glm::length(record.bend);
	if (!std::isfinite(bend) || !(bend > 0.0f))
		Refuse(file, where + " bends no way: its bend is not a direction");
	if (!Within(record.flex.x, 0.0f, kHalfTurn) || !Within(record.flex.y, record.flex.x, kHalfTurn))
		Refuse(file, where + "'s flex does not rise within 0 to 180 degrees");
	if (!Within(record.swing, 0.0f, kHalfTurn))
		Refuse(file, where + "'s swing is not within 0 to 180 degrees");
	if (!IsLength(record.fade))
		Refuse(file, where + " fades for a time that is negative or not finite");
	limb.name = record.name;
	limb.bend = record.bend / bend;
	limb.flex = glm::radians(record.flex);
	limb.swing = glm::radians(record.swing);
	limb.fade = record.fade;
	if (const std::optional<SoleRecord> &sole = record.sole)
	{
		if (!IsLength(sole->width) || !IsLength(sole->heel) || !IsLength(sole->toe))
			Refuse(file, where + "'s sole has a size that is negative or not finite");
		if (!Within(sole->tilt, 0.0f, kRightAngle) || sole->tilt == kRightAngle)
			Refuse(file, where + "'s sole tilts by other than 0 to under 90 degrees");
		limb.sole = {sole->width, sole->heel, sole->toe, glm::radians(sole->tilt)};
	}
	return limb;
}


ControlLook ReadLook(LookRecord &&record, std::string_view file)
{
	if (record.joints.empty() && record.eyes.empty())
		Refuse(file, "the look turns no joint and no eye");
	for (const glm::vec2 &turn : {record.turn, record.eyeTurn})
		if (!Within(turn.x, 0.0f, kHalfTurn) || !Within(turn.y, 0.0f, kRightAngle))
			Refuse(file, "the look turns other than within 180 degrees to a side and 90 up or down");
	if (!std::isfinite(record.speed) || !(record.speed > 0.0f))
		Refuse(file, "the look turns at a speed that is not over 0, or not finite");
	if (!IsLength(record.fade))
		Refuse(file, "the look fades for a time that is negative or not finite");
	return {std::move(record.joints),     std::move(record.eyes),     glm::radians(record.turn),
	        glm::radians(record.eyeTurn), glm::radians(record.speed), record.fade};
}
} // namespace


bool IsTag(std::string_view text)
{
	return !text.empty() && !text.starts_with('.') && !text.ends_with('.') &&
	       text.find("..") == std::string_view::npos;
}


ControlFile ReadControlFile(std::string_view text, std::string_view name)
{
	RegisterTypes();
	auto record = Serialise::YamlArchive::ReadNamed<ControlFileRecord>(
	    text, Serialise::FormatVersion{kControlFileVersion}, std::format("Control file '{}'", name));
	ControlFile file;
	for (LayerRecord &layer : record.layers)
	{
		if (layer.name.empty() ||
		    std::ranges::find(file.layers, layer.name, &ControlFileLayer::name) != file.layers.end())
			Refuse(name, "layer names must be non-empty and unique: '" + layer.name + "'");
		file.layers.push_back(
		    {std::move(layer.name), std::move(layer.joints), std::move(layer.shapes)});
	}
	for (std::size_t index = 0; index < record.rules.size(); ++index)
	{
		const RuleRecord &ruleRecord = record.rules[index];
		const std::string where = std::format("rule {}", index + 1);
		ControlRule rule;
		rule.all = Tags(ruleRecord.all, name, where);
		rule.any = Tags(ruleRecord.any, name, where);
		rule.none = Tags(ruleRecord.none, name, where);
		if (!ruleRecord.layer.empty())
		{
			const auto layer =
			    std::ranges::find(file.layers, ruleRecord.layer, &ControlFileLayer::name);
			if (layer == file.layers.end())
				Refuse(
				    name, std::format(
				              "{} plays on layer '{}', which the file does not name", where,
				              ruleRecord.layer));
			rule.layer = static_cast<std::size_t>(layer - file.layers.begin());
		}
		else if (!ruleRecord.clip.empty() || !ruleRecord.blend.empty())
			Refuse(
			    name, std::format(
			              "{} plays {} '{}' on no layer", where,
			              ruleRecord.clip.empty() ? "blend space" : "clip",
			              ruleRecord.clip.empty() ? ruleRecord.blend : ruleRecord.clip));
		else if (ruleRecord.voice)
			Refuse(name, where + " plays the voice's clip on no layer");
		else if (ruleRecord.shapes.empty())
			Refuse(name, where + " plays on no layer and sets no shape: it does nothing");
		if (!ruleRecord.clip.empty() && !ruleRecord.blend.empty())
			Refuse(name, where + " plays both a clip and a blend space");
		if (ruleRecord.voice && !(ruleRecord.clip.empty() && ruleRecord.blend.empty()))
			Refuse(name, where + " plays both the voice's clip and one of its own");
		if (!ruleRecord.blend.empty() && !Vfs::FileSystem::IsValidPath(ruleRecord.blend))
			Refuse(
			    name,
			    std::format(
			        "{} plays blend space '{}', which is not a virtual path", where, ruleRecord.blend));
		if (!std::isfinite(ruleRecord.fade) || ruleRecord.fade < 0.0f)
			Refuse(name, where + " fades for a time that is negative or not finite");
		if (!std::isfinite(ruleRecord.speed) || ruleRecord.speed < 0.0f)
			Refuse(name, where + " plays at a speed that is negative or not finite");
		if (!std::isfinite(ruleRecord.weight) || ruleRecord.weight < 0.0f || ruleRecord.weight > 1.0f)
			Refuse(name, where + " weighs its layer other than from 0 to 1");
		rule.clip = ruleRecord.clip;
		rule.blend = ruleRecord.blend;
		rule.fade = ruleRecord.fade;
		rule.weight = ruleRecord.weight;
		rule.speed = ruleRecord.speed;
		rule.loop = ruleRecord.loop;
		rule.voice = ruleRecord.voice;
		for (const auto &[shape, weight] : ruleRecord.shapes)
		{
			if (shape.empty() || !std::isfinite(weight))
				Refuse(
				    name, std::format(
				              "{} sets shape '{}' to a weight that is not finite, or names none", where,
				              shape));
			auto found = std::ranges::find(file.shapes, shape);
			if (found == file.shapes.end())
				found = file.shapes.insert(found, shape);
			rule.shapes.emplace_back(static_cast<std::size_t>(found - file.shapes.begin()), weight);
		}
		std::ranges::sort(rule.shapes);
		file.rules.push_back(std::move(rule));
	}
	for (const LimbRecord &limb : record.limbs)
	{
		if (limb.name.empty() ||
		    std::ranges::find(file.limbs, limb.name, &ControlLimb::name) != file.limbs.end())
			Refuse(name, "limb names must be non-empty and unique: '" + limb.name + "'");
		file.limbs.push_back(ReadLimb(limb, name));
	}
	if (record.look)
		file.look = ReadLook(std::move(*record.look), name);
	return file;
}


void RegisterControlFileLoader(Resource::ResourceManager &resources)
{
	// Before any decode on the worker, which reads the reflection tables.
	RegisterTypes();
	resources.RegisterTextLoader<ControlFile>(&ReadControlFile);
}
} // namespace Jettison::Animation
