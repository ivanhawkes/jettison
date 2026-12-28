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
	std::string machine;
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

struct WayRecord
{
	std::string to;
	std::vector<std::string> all;
	std::vector<std::string> any;
	std::vector<std::string> none;
	std::map<std::string, float> above;
	std::map<std::string, float> below;
	std::string at;
	float after{0.0f};
	float fade{kDefaultFadeTime};
	bool whole{false};
};

struct StateRecord
{
	std::string name;
	std::string clip;
	std::string blend;
	std::string machine;
	float speed{1.0f};
	bool loop{true};
	std::vector<WayRecord> ways;
};

struct MachineRecord
{
	std::string name;
	std::vector<StateRecord> states;
};

struct ControlFileRecord
{
	std::vector<LayerRecord> layers;
	std::vector<RuleRecord> rules;
	std::vector<MachineRecord> machines;
	std::vector<LimbRecord> limbs;
	std::optional<LookRecord> look;
};
} // namespace


void RegisterControlFileTypes()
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
		    .Field<&RuleRecord::machine>("machine", Attribute::Saved)
		    .Field<&RuleRecord::fade>("fade", Attribute::Saved)
		    .Field<&RuleRecord::weight>("weight", Attribute::Saved)
		    .Field<&RuleRecord::speed>("speed", Attribute::Saved)
		    .Field<&RuleRecord::loop>("loop", Attribute::Saved)
		    .Field<&RuleRecord::voice>("voice", Attribute::Saved)
		    .Field<&RuleRecord::shapes>("shapes", Attribute::Saved);
		RegisterType<WayRecord>("Animation.ControlWay")
		    .Field<&WayRecord::to>("to", Attribute::Saved)
		    .Field<&WayRecord::all>("all", Attribute::Saved)
		    .Field<&WayRecord::any>("any", Attribute::Saved)
		    .Field<&WayRecord::none>("none", Attribute::Saved)
		    .Field<&WayRecord::above>("above", Attribute::Saved)
		    .Field<&WayRecord::below>("below", Attribute::Saved)
		    .Field<&WayRecord::at>("at", Attribute::Saved)
		    .Field<&WayRecord::after>("after", Attribute::Saved)
		    .Field<&WayRecord::fade>("fade", Attribute::Saved)
		    .Field<&WayRecord::whole>("whole", Attribute::Saved);
		RegisterType<StateRecord>("Animation.ControlState")
		    .Field<&StateRecord::name>("name", Attribute::Saved)
		    .Field<&StateRecord::clip>("clip", Attribute::Saved)
		    .Field<&StateRecord::blend>("blend", Attribute::Saved)
		    .Field<&StateRecord::machine>("machine", Attribute::Saved)
		    .Field<&StateRecord::speed>("speed", Attribute::Saved)
		    .Field<&StateRecord::loop>("loop", Attribute::Saved)
		    .Field<&StateRecord::ways>("ways", Attribute::Saved);
		RegisterType<MachineRecord>("Animation.ControlMachine")
		    .Field<&MachineRecord::name>("name", Attribute::Saved)
		    .Field<&MachineRecord::states>("states", Attribute::Saved);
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
		    .Field<&ControlFileRecord::machines>("machines", Attribute::Saved)
		    .Field<&ControlFileRecord::limbs>("limbs", Attribute::Saved)
		    .Field<&ControlFileRecord::look>("look", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


namespace
{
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
		if (!Cues::IsName(tag))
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


// Whether a length, a time or a speed is one: finite, and not negative.
bool IsLength(float metres)
{
	return std::isfinite(metres) && metres >= 0.0f;
}


std::string MachineCalled(std::string_view name)
{
	return std::format("machine '{}'", name);
}


// Between a state's name and those of the machine it plays: ground/walk.
constexpr char kInState = '/';


// The way out of a state, all but the state it leads to, and the values it asks of the game added to
// the file's.
ControlWay ReadWay(
    const WayRecord &record, const StateRecord &state, std::string_view file, const std::string &where,
    std::vector<std::string> &values)
{
	ControlWay way;
	way.when = {
	    Tags(record.all, file, where), Tags(record.any, file, where), Tags(record.none, file, where)};
	std::vector<std::string> asks;
	const auto joined = [](std::span<const std::string> names, std::string_view between)
	{
		std::string text;
		for (const std::string &name : names)
			text.append(text.empty() ? "" : between).append(name);
		return text;
	};
	if (!record.all.empty())
		asks.push_back(joined(record.all, " and "));
	if (!record.any.empty())
		asks.push_back(joined(record.any, " or "));
	if (!record.none.empty())
		asks.push_back("not " + joined(record.none, " nor "));
	for (const bool above : {true, false})
		for (const auto &[value, limit] : above ? record.above : record.below)
		{
			if (!Cues::IsName(value) || !std::isfinite(limit))
				Refuse(
				    file, std::format(
				              "{} asks '{}' to be {} a number that is not finite, or names no value",
				              where, value, above ? "above" : "below"));
			way.limits.push_back({value, FindBlendAxis(value), limit, above});
			if (!way.limits.back().axis && std::ranges::find(values, value) == values.end())
				values.push_back(value);
			asks.push_back(std::format("{} {} {}", value, above ? "above" : "below", limit));
		}
	if (record.at == kClipEnd)
	{
		if (state.clip.empty() || state.loop)
			Refuse(
			    file, where + " waits for the end of what has none: only a clip with loop: false ends");
		asks.push_back(state.clip + " ended");
	}
	else if (!record.at.empty())
	{
		if (state.clip.empty() && state.blend.empty() && state.machine.empty())
			Refuse(file, where + " waits for an event of a state that plays nothing");
		if (record.after > 0.0f)
			Refuse(file, where + " asks an event, which is a moment, to last");
		asks.push_back("event " + record.at);
	}
	if (!IsLength(record.after))
		Refuse(file, where + " waits for a time that is negative or not finite");
	if (record.after > 0.0f)
		asks.push_back(std::format("for {} s", record.after));
	if (!IsLength(record.fade))
		Refuse(file, where + " fades for a time that is negative or not finite");
	if (asks.empty())
		Refuse(file, where + " asks nothing, so its state would never be seen");
	way.at = record.at;
	way.after = record.after;
	way.fade = record.fade;
	way.whole = record.whole;
	way.why = joined(asks, ", ");
	return way;
}


// Refuses a machine whose states could not all be played as they are written.
void CheckMachine(
    const MachineRecord &machine, std::span<const MachineRecord> machines, std::string_view file)
{
	const std::string where = MachineCalled(machine.name);
	const std::vector<StateRecord> &states = machine.states;
	if (states.empty())
		Refuse(file, where + " has no state");
	for (const StateRecord &state : states)
	{
		const std::string called = std::format("{}, state '{}'", where, state.name);
		if (state.name.empty() || state.name.find(kInState) != std::string::npos ||
		    std::ranges::count(states, state.name, &StateRecord::name) > 1)
			Refuse(file, called + ": state names must be non-empty, unique and without a '/'");
		if (int{!state.clip.empty()} + int{!state.blend.empty()} + int{!state.machine.empty()} > 1)
			Refuse(file, called + " plays more than one of a clip, a blend space and a machine");
		if (!state.blend.empty() && !Vfs::FileSystem::IsValidPath(state.blend))
			Refuse(
			    file,
			    std::format(
			        "{} plays blend space '{}', which is not a virtual path", called, state.blend));
		if (!state.machine.empty() &&
		    std::ranges::find(machines, state.machine, &MachineRecord::name) == machines.end())
			Refuse(
			    file,
			    std::format(
			        "{} plays machine '{}', which the file does not have", called, state.machine));
		if (!IsLength(state.speed))
			Refuse(file, called + " plays at a speed that is negative or not finite");
		for (const WayRecord &way : state.ways)
			if (std::ranges::find(states, way.to, &StateRecord::name) == states.end())
				Refuse(
				    file,
				    std::format(
				        "{} has a way to '{}', which is no state of its machine", called, way.to));
	}

	std::vector<std::string_view> reached{states.front().name};
	for (std::size_t next = 0; next < reached.size(); ++next)
		for (const WayRecord &way : std::ranges::find(states, reached[next], &StateRecord::name)->ways)
			if (std::ranges::find(reached, way.to) == reached.end())
				reached.push_back(way.to);
	for (const StateRecord &state : states)
		if (std::ranges::find(reached, state.name) == reached.end())
			Refuse(
			    file, std::format(
			              "{}, state '{}' is led to by no way from '{}', where it starts", where,
			              state.name, states.front().name));
}


// A machine's states laid out with those of the machines its states play in their place
// (ControlMachine).
class MachineLayout
{
  public:
	MachineLayout(
	    std::span<const MachineRecord> machines, std::string_view file,
	    std::vector<std::string> &values)
	    : m_machines{machines}, m_file{file}, m_values{values}
	{
	}


	ControlMachine Lay(const MachineRecord &machine)
	{
		m_states.clear();
		m_targets.clear();
		m_entries.clear();
		m_within.clear();
		LayStates(machine, {}, {});
		for (std::size_t state = 0; state < m_states.size(); ++state)
			for (std::size_t way = 0; way < m_states[state].ways.size(); ++way)
				m_states[state].ways[way].to = m_entries.at(m_targets[state][way]);
		return {machine.name, std::move(m_states)};
	}

  private:
	// Ways out, and the name each leads to as it is laid out.
	struct Ways
	{
		std::vector<ControlWay> ways;
		std::vector<std::string> targets;
	};


	void LayStates(const MachineRecord &machine, const std::string &prefix, const Ways &outer)
	{
		if (std::ranges::find(m_within, &machine) != m_within.end())
			Refuse(
			    m_file,
			    MachineCalled(machine.name) + " plays itself, by a state of its own or of another");
		m_within.push_back(&machine);
		for (const StateRecord &state : machine.states)
		{
			const std::string name = prefix + state.name;
			Ways out = outer;
			for (std::size_t index = 0; index < state.ways.size(); ++index)
			{
				const std::string where = std::format(
				    "{}, state '{}', way {}", MachineCalled(machine.name), state.name, index + 1);
				out.ways.push_back(ReadWay(state.ways[index], state, m_file, where, m_values));
				out.targets.push_back(prefix + state.ways[index].to);
			}

			// A state that plays a machine is entered where that machine starts.
			m_entries.emplace(name, m_states.size());
			if (!state.machine.empty())
			{
				for (ControlWay &way : out.ways)
					way.outer = true;
				LayStates(
				    *std::ranges::find(m_machines, state.machine, &MachineRecord::name),
				    name + kInState, out);
				continue;
			}
			if (m_states.size() == kMostControlStates)
				Refuse(
				    m_file, std::format(
				                "{} comes to more than {} states with the machines its states play",
				                MachineCalled(m_within.front()->name), kMostControlStates));
			m_states.push_back(
			    {name, state.clip, state.blend, state.speed, state.loop, std::move(out.ways)});
			m_targets.push_back(std::move(out.targets));
		}
		m_within.pop_back();
	}


	std::span<const MachineRecord> m_machines;
	std::string_view m_file;
	std::vector<std::string> &m_values;

	std::vector<ControlState> m_states;
	std::vector<std::vector<std::string>> m_targets;
	std::map<std::string, std::size_t> m_entries;
	std::vector<const MachineRecord *> m_within;
};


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


ControlFile ReadControlFile(std::string_view text, std::string_view name)
{
	RegisterControlFileTypes();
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
	for (const MachineRecord &machine : record.machines)
	{
		if (machine.name.empty() ||
		    std::ranges::count(record.machines, machine.name, &MachineRecord::name) > 1)
			Refuse(name, "machine names must be non-empty and unique: '" + machine.name + "'");
		CheckMachine(machine, record.machines, name);
	}
	MachineLayout layout{record.machines, name, file.values};
	for (const MachineRecord &machine : record.machines)
		file.machines.push_back(layout.Lay(machine));
	for (std::size_t index = 0; index < record.rules.size(); ++index)
	{
		const RuleRecord &ruleRecord = record.rules[index];
		const std::string where = std::format("rule {}", index + 1);
		ControlRule rule;
		rule.when.all = Tags(ruleRecord.all, name, where);
		rule.when.any = Tags(ruleRecord.any, name, where);
		rule.when.none = Tags(ruleRecord.none, name, where);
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
		else if (!ruleRecord.machine.empty())
			Refuse(name, std::format("{} plays machine '{}' on no layer", where, ruleRecord.machine));
		else if (ruleRecord.voice)
			Refuse(name, where + " plays the voice's clip on no layer");
		else if (ruleRecord.shapes.empty())
			Refuse(name, where + " plays on no layer and sets no shape: it does nothing");
		if (!ruleRecord.clip.empty() && !ruleRecord.blend.empty())
			Refuse(name, where + " plays both a clip and a blend space");
		if (ruleRecord.voice && !(ruleRecord.clip.empty() && ruleRecord.blend.empty()))
			Refuse(name, where + " plays both the voice's clip and one of its own");
		if (!ruleRecord.machine.empty())
		{
			if (ruleRecord.voice || !ruleRecord.clip.empty() || !ruleRecord.blend.empty())
				Refuse(name, where + " plays both a machine and something else");
			const auto machine =
			    std::ranges::find(file.machines, ruleRecord.machine, &ControlMachine::name);
			if (machine == file.machines.end())
				Refuse(
				    name, std::format(
				              "{} plays machine '{}', which the file does not have", where,
				              ruleRecord.machine));
			rule.machine = static_cast<std::size_t>(machine - file.machines.begin());
		}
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
	RegisterControlFileTypes();
	resources.RegisterTextLoader<ControlFile>(&ReadControlFile);
}
} // namespace Jettison::Animation
