#include <jettison/audio/SoundRanks.h>

#include <algorithm>
#include <cmath>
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


bool FromZero(float value)
{
	return value >= 0.0f && std::isfinite(value);
}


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
		if (!FromZero(rank.decibels))
			return "has a rank that goes down by what is not a number of decibels from 0";
	}
	if (!FromZero(ranks.keepDecibels))
		return "keeps a place by what is not a number of decibels from 0";
	if (!(ranks.easeSeconds >= kShortestEaseSeconds) || !(ranks.easeSeconds <= kLongestEaseSeconds))
		return std::format(
		    "has an ease that is not from {} to {} seconds", kShortestEaseSeconds, kLongestEaseSeconds);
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
		    .Field<&SoundRank::decibels>("decibels", Attribute::Saved);
		RegisterType<SoundRanks>("Audio.SoundRanks")
		    .Field<&SoundRanks::buses>("buses", Attribute::Saved)
		    .Field<&SoundRanks::ranks>("ranks", Attribute::Saved)
		    .Field<&SoundRanks::keepDecibels>("keepDecibels", Attribute::Saved)
		    .Field<&SoundRanks::easeSeconds>("easeSeconds", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


SoundRanks SoundRanksOf(const Sim::DefinitionRegistry &definitions)
{
	const std::vector<std::string> names = definitions.Names<SoundRanks>();
	if (names.empty())
		return {};
	if (names.size() > 1)
		throw std::runtime_error(
		    std::format(
		        "{}/{}: there are ranks already, {}", kSoundRanksDirectory, names[1], names[0]));
	const SoundRanks &ranks = *definitions.Find<SoundRanks>(names.front());
	if (const std::string problem = ProblemOf(ranks); !problem.empty())
		throw std::runtime_error(
		    std::format("{}/{}: {}", kSoundRanksDirectory, names.front(), problem));
	return ranks;
}
} // namespace Jettison::Audio
