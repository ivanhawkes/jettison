#include <jettison/audio/SoundRanks.h>

#include <algorithm>
#include <format>
#include <stdexcept>
#include <string>
#include <vector>

#include <jettison/audio/EventSounds.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/sim/DefinitionRegistry.h>

namespace Jettison::Audio
{
namespace
{
// The quickest a sound left out is gone: what the mixer's own ease and the buffer it is at take of it
// leaves little less. And the longest, past which a sound is hardly left out at all.
constexpr float kShortestEaseSeconds = 0.15f;
constexpr float kLongestEaseSeconds = 10.0f;


std::string ProblemOf(const SoundRanks &ranks)
{
	if (ranks.buses.empty())
		return "ranks the sounds of no bus";
	if (std::ranges::count(ranks.buses, Bus::Master) > 0)
		return "ranks master, which every bus is under";
	if (ranks.ranks.empty())
		return "has no ranks";
	for (const SoundRank &rank : ranks.ranks)
	{
		if (rank.places == 0)
			return "has a rank of no places";
	}
	return {};
}
} // namespace


void RegisterSoundRanks()
{
	// The buses' names.
	RegisterTypes();
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<SoundRank>("Audio.SoundRank")
		    .Field<&SoundRank::places>("places", Attribute::Saved)
		    .Field<&SoundRank::decibels>("decibels", Attribute::Saved, kNotNegative);
		RegisterType<SoundRanks>("Audio.SoundRanks")
		    .Field<&SoundRanks::buses>("buses", Attribute::Saved)
		    .Field<&SoundRanks::ranks>("ranks", Attribute::Saved)
		    .Field<&SoundRanks::keepDecibels>("keepDecibels", Attribute::Saved, kNotNegative)
		    .Field<&SoundRanks::easeSeconds>(
		        "easeSeconds", Attribute::Saved,
		        Limits{.least = kShortestEaseSeconds, .most = kLongestEaseSeconds});
		return true;
	}();
	(void)registered;
}


SoundRankSets SoundRankSetsOf(const Sim::DefinitionRegistry &definitions)
{
	SoundRankSets sets;
	for (const std::string &name : definitions.Names<SoundRanks>())
	{
		const SoundRanks &ranks = *definitions.Find<SoundRanks>(name);
		const std::string problem =
		    name == kNoRanks ? "has the name that asks for no ranks" : ProblemOf(ranks);
		if (!problem.empty())
			throw std::runtime_error(std::format("{}/{}: {}", kSoundRanksDirectory, name, problem));
		sets.emplace(name, ranks);
	}
	return sets;
}
} // namespace Jettison::Audio
