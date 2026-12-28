#include <jettison/audio/DuckRules.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>
#include <string>

#include <jettison/audio/EventSounds.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/sim/DefinitionRegistry.h>

namespace Jettison::Audio
{
namespace
{
// The quickest a bus goes down or comes back: quicker is a click.
constexpr float kShortestEaseSeconds = 0.005f;

// The longest a rule takes over anything, far past what is heard as giving way.
constexpr float kLongestSeconds = 60.0f;


bool Within(float value, float least, float most)
{
	return value >= least && value <= most;
}


std::string ProblemOf(const DuckRule &rule)
{
	if (rule.listen == Bus::Master)
		return "listens to master, which every bus is under";
	if (!(rule.ring >= 0.0f) || !std::isfinite(rule.ring))
		return "lowers the rooms' rings by what is not a number of decibels from 0";
	if (rule.lower.empty() && rule.ring == 0.0f)
		return "lowers no bus";
	if (std::ranges::count(rule.lower, Bus::Master) > 0)
		return "lowers master, and what it listens to with it";
	if (std::ranges::count(rule.lower, rule.listen) > 0)
		return "lowers the bus it listens to";
	if (!(rule.decibels > 0.0f) || !std::isfinite(rule.decibels))
		return "lowers by what is not a number of decibels above 0";
	if (!std::isfinite(rule.thresholdDecibels))
		return "has a threshold that is not a number of decibels";
	if (!Within(rule.attackSeconds, kShortestEaseSeconds, kLongestSeconds) ||
	    !Within(rule.releaseSeconds, kShortestEaseSeconds, kLongestSeconds))
		return std::format(
		    "has an attack or a release that is not from {} to {} seconds", kShortestEaseSeconds,
		    kLongestSeconds);
	if (!Within(rule.holdSeconds, 0.0f, kLongestSeconds))
		return std::format("has a hold that is not from 0 to {} seconds", kLongestSeconds);
	return {};
}
} // namespace


void RegisterDuckRules()
{
	// The buses' names.
	RegisterTypes();
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<DuckRule>("Audio.DuckRule")
		    .Field<&DuckRule::listen>("listen", Attribute::Saved)
		    .Field<&DuckRule::lower>("lower", Attribute::Saved)
		    .Field<&DuckRule::decibels>("decibels", Attribute::Saved)
		    .Field<&DuckRule::ring>("ring", Attribute::Saved)
		    .Field<&DuckRule::thresholdDecibels>("thresholdDecibels", Attribute::Saved)
		    .Field<&DuckRule::attackSeconds>("attackSeconds", Attribute::Saved)
		    .Field<&DuckRule::holdSeconds>("holdSeconds", Attribute::Saved)
		    .Field<&DuckRule::releaseSeconds>("releaseSeconds", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


std::vector<DuckRule> DuckRules(const Sim::DefinitionRegistry &definitions)
{
	std::vector<DuckRule> rules;
	for (const std::string &name : definitions.Names<DuckRule>())
	{
		const DuckRule &rule = *definitions.Find<DuckRule>(name);
		if (const std::string problem = ProblemOf(rule); !problem.empty())
			throw std::runtime_error(std::format("{}/{}: {}", kDuckRuleDirectory, name, problem));
		rules.push_back(rule);
	}
	return rules;
}
} // namespace Jettison::Audio
