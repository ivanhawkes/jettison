#include <jettison/audio/DuckRules.h>

#include <algorithm>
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


std::string ProblemOf(const DuckRule &rule)
{
	if (rule.listen == Bus::Master)
		return "listens to master, which every bus is under";
	if (rule.lower.empty() && rule.ring == 0.0f)
		return "lowers no bus";
	if (std::ranges::count(rule.lower, Bus::Master) > 0)
		return "lowers master, and what it listens to with it";
	if (std::ranges::count(rule.lower, rule.listen) > 0)
		return "lowers the bus it listens to";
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
		constexpr Limits kEase{.least = kShortestEaseSeconds, .most = kLongestSeconds};
		RegisterType<DuckRule>("Audio.DuckRule")
		    .Field<&DuckRule::listen>("listen", Attribute::Saved)
		    .Field<&DuckRule::lower>("lower", Attribute::Saved)
		    .Field<&DuckRule::decibels>("decibels", Attribute::Saved, kPositive)
		    .Field<&DuckRule::ring>("ring", Attribute::Saved, kNotNegative)
		    .Field<&DuckRule::thresholdDecibels>("thresholdDecibels", Attribute::Saved, kFinite)
		    .Field<&DuckRule::attackSeconds>("attackSeconds", Attribute::Saved, kEase)
		    .Field<&DuckRule::holdSeconds>(
		        "holdSeconds", Attribute::Saved, Limits{.least = 0.0, .most = kLongestSeconds})
		    .Field<&DuckRule::releaseSeconds>("releaseSeconds", Attribute::Saved, kEase);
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
