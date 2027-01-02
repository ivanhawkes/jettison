#include <jettison/sample/Drill.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <numbers>
#include <stdexcept>

#include <jettison/core/Text.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/ui/Published.h>

namespace Jettison::Sample
{
namespace
{
constexpr std::string_view kDriver = "driver";
constexpr std::string_view kWalker = "walker";

constexpr double kFull = 100.0;
constexpr double kHurt = 55.0;
constexpr double kLow = 18.0;
constexpr std::size_t kGroup = 5;
constexpr std::size_t kRaid = 25;

// An ability's wait, in seconds, is the first and a step more for each one after it, and its cost the
// same way.
constexpr double kFirstWait = 4.0;
constexpr double kWaitStep = 1.0;
constexpr double kCostStep = 7.0;

// The one with charges, and the one that is at work while it is fought.
constexpr std::size_t kCharged = 2;
constexpr double kCharges = 3.0;
constexpr std::size_t kWorking = 3;

// While it plays: how long health takes to go and come back, what it shakes by from one frame to the
// next, which takes it to and fro over any mark, and the share of its time that an ability waits.
constexpr double kBout = 12.0;
constexpr double kShake = 1.0;
constexpr double kShakePace = 97.0;
constexpr double kWaiting = 0.7;

constexpr std::array<std::string_view, 10> kStates{"rest",  "hurt", "low",  "ready", "waits",
                                                   "group", "raid", "play", kDriver, kWalker};
constexpr std::array<std::string_view, 12> kAbilities{"Dash", "Grip", "Horn",  "Lamp", "Tow", "Brace",
                                                      "Jack", "Plow", "Flare", "Cool", "Dig", "Lift"};
constexpr std::array<std::string_view, 5> kPeople{"Ash", "Birch", "Cedar", "Elm", "Hazel"};


DrillFighter Fighter(std::string id, std::string name, std::string_view role, double health)
{
	return {
	    .id = std::move(id),
	    .name = std::move(name),
	    .role = std::string{role},
	    .health = {health, 0.0, kFull},
	    .energy = {health, 0.0, kFull},
	    .ailment = {}};
}
} // namespace


void RegisterDrillTypes()
{
	static const bool registered = []
	{
		Ui::RegisterAmountTypes();
		Reflect::RegisterType<DrillAbility>("Ground.DrillAbility")
		    .Field<&DrillAbility::id>("id")
		    .Field<&DrillAbility::name>("name")
		    .Field<&DrillAbility::wait>("wait")
		    .Field<&DrillAbility::cost>("cost")
		    .Field<&DrillAbility::charges>("charges")
		    .Field<&DrillAbility::working>("working");
		Reflect::RegisterType<DrillFighter>("Ground.DrillFighter")
		    .Field<&DrillFighter::id>("id")
		    .Field<&DrillFighter::name>("name")
		    .Field<&DrillFighter::role>("role")
		    .Field<&DrillFighter::health>("health")
		    .Field<&DrillFighter::energy>("energy")
		    .Field<&DrillFighter::ailment>("ailment")
		    .Field<&DrillFighter::away>("away");
		Reflect::RegisterType<DrillLine>("Ground.DrillLine")
		    .Field<&DrillLine::from>("from")
		    .Field<&DrillLine::text>("text");
		Reflect::RegisterType<DrillScore>("Ground.DrillScore")
		    .Field<&DrillScore::id>("id")
		    .Field<&DrillScore::name>("name")
		    .Field<&DrillScore::done>("done");
		return true;
	}();
	(void)registered;
}


Drill::Drill() : m_player{Fighter("player", "You", kDriver, kFull)}
{
	for (const std::string_view name : kAbilities)
	{
		const auto place = static_cast<double>(m_abilities.size());
		m_abilities.push_back(
		    {.id = Core::ToLowerAscii(name),
		     .name = std::string{name},
		     .wait = {},
		     .cost = kCostStep * place});
	}
	m_abilities[kCharged].charges = {kCharges, 0.0, kCharges};
	m_lines = {{"Ash", "The bridge is clear."}, {"Hazel", "On my way."}, {"Elm", "Mind the lake."}};
	for (std::size_t each = 0; each < kPeople.size(); ++each)
		m_scores.push_back(
		    {Core::ToLowerAscii(kPeople[each]),
		     std::string{kPeople[each]},
		     {kFull * static_cast<double>(kPeople.size() - each), 0.0,
		      kFull * static_cast<double>(kPeople.size())}});
}


void Drill::Publish(Ui::Published &values)
{
	m_pPublished = &values;
	values.Bind("fighting", &m_fighting, "Whether there is a fight, in the drill");
	values.Bind("player", &m_player, "The player, in the drill");
	values.Bind(
	    "target", &m_target, "Whom the player has picked out, in the drill: with no name, no one");
	values.Bind(
	    "abilities", &m_abilities,
	    "What the player can do, in the drill: its wait and its cost in energy");
	values.Bind("members", &m_members, "Who is in the player's group, in the drill: none when alone");
	values.Bind("lines", &m_lines, "What was said last, in the drill");
	values.Bind("scores", &m_scores, "Who did how much, the most first, in the drill");
}


std::span<const std::string_view> Drill::States()
{
	return kStates;
}


void Drill::Set(std::string_view state, double now)
{
	if (std::ranges::find(kStates, state) == kStates.end())
		throw std::invalid_argument{
		    "takes one of " + Core::Join(kStates, ", ", [](std::string_view each) { return each; })};
	if (state == kDriver || state == kWalker)
	{
		m_player.role = state;
		Tell();
		return;
	}
	m_plays = state == "play";
	m_fighting = state != "rest";
	m_target = m_fighting ? Fighter("target", "Boulder", kWalker, kHurt) : DrillFighter{};
	if (state == "raid" || state == "group")
		Gather(state == "raid" ? kRaid : kGroup);
	if (state == "rest" || state == "hurt" || state == "low")
	{
		m_player.health.now = state == "rest" ? kFull : state == "hurt" ? kHurt : kLow;
		m_player.energy.now = m_player.health.now;
		m_members.clear();
	}
	for (std::size_t each = 0; each < m_abilities.size(); ++each)
	{
		DrillAbility &ability = m_abilities[each];
		const double length = kFirstWait + kWaitStep * static_cast<double>(each);
		ability.wait = state == "waits" ? Ui::Wait{now, now + length} : Ui::Wait{};
		ability.working = m_fighting && each == kWorking;
		ability.charges.now = ability.charges.most - (state == "waits" ? 1.0 : 0.0);
	}
	Tell();
}


void Drill::Update(double now)
{
	if (!m_plays)
		return;
	const double turn = 2.0 * std::numbers::pi * now / kBout;
	const double shake = std::remainder(now * kShakePace, 1.0) * 2.0 * kShake;
	const auto swing = [&](double ahead)
	{ return std::clamp(kFull * (1.0 + std::cos(turn + ahead)) / 2.0 + shake, 0.0, kFull); };
	m_player.health.now = swing(0.0);
	m_player.energy.now = swing(1.0);
	m_target.health.now = swing(2.0);
	m_target.energy.now = swing(3.0);
	for (std::size_t each = 0; each < m_abilities.size(); ++each)
	{
		DrillAbility &ability = m_abilities[each];
		const double length = kFirstWait + kWaitStep * static_cast<double>(each);
		const double began = std::floor(now / length) * length;
		ability.wait = {began, began + kWaiting * length};
		ability.charges.now =
		    now < ability.wait.ends ? ability.charges.most - 1.0 : ability.charges.most;
	}
	Tell();
}


// Every look a member has to have is among the first five.
void Drill::Gather(std::size_t members)
{
	m_members.clear();
	for (std::size_t each = 0; each < members; ++each)
	{
		const std::size_t look = each % kPeople.size();
		const std::size_t round = each / kPeople.size();
		DrillFighter member = Fighter(
		    std::format("member_{}", each),
		    std::string{kPeople[look]} + (round > 0 ? std::format(" {}", round + 1) : std::string{}),
		    look < 2 ? kDriver : kWalker,
		    kFull * (1.0 - static_cast<double>(look) / static_cast<double>(kPeople.size())));
		member.ailment = look == 2 ? "Chilled" : "";
		member.away = look == 3;
		m_members.push_back(std::move(member));
	}
}


void Drill::Tell() const
{
	if (m_pPublished == nullptr)
		return;
	for (const char *name : {"fighting", "player", "target", "abilities"})
		m_pPublished->Changed(name);
	if (!m_plays)
		m_pPublished->Changed("members");
}
} // namespace Jettison::Sample
