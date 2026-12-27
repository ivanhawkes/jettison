#include <jettison/math/Flicker.h>

#include <algorithm>
#include <cmath>
#include <optional>

#include <jettison/math/Random.h>

namespace Jettison::Math
{
namespace
{
// A tube, all of it best guesses at what a dying one does on film. The seconds it is dark before it
// strikes again, and those a flash lasts, the later ones the longer.
constexpr float kLeastDark = 0.09f;
constexpr float kMostDark = 0.55f;
constexpr float kLeastFlash = 0.07f;
constexpr float kMostFlash = 0.5f;

// The dimmest a flash is, and how much of it the sputter takes, which is another each step of so many
// a second.
constexpr float kLeastFlashLevel = 0.4f;
constexpr float kSputter = 0.3f;
constexpr double kSputterRate = 45.0;

// A flash this long may crackle, as often as this: it drops to a share of itself for a moment.
constexpr float kCrackleFlash = 0.16f;
constexpr float kCrackleChance = 0.7f;
constexpr float kCrackleLevel = 0.15f;
constexpr double kCrackleSeconds = 0.045;

// A flame: how far it sinks, and the rates of its two motions, a sway and a shiver, a second.
constexpr float kFlameDepth = 0.45f;
constexpr double kFlameSway = 2.3;
constexpr double kFlameShiver = 9.0;
constexpr float kShiverShare = 0.35f;

// A bad contact: each spell's seconds, the latest its drops begin in it, and how many, how long and how
// far apart they are; all of them over before the spell is.
constexpr double kFaultSpell = 6.0;
constexpr float kFaultLatest = 4.0f;
constexpr int kMostDrops = 5;
constexpr float kLeastDrop = 0.04f;
constexpr float kMostDrop = 0.16f;
constexpr float kMostBetween = 0.2f;
constexpr float kMostDropLevel = 0.25f;

struct Flash
{
	double begins{0.0};
	double ends{0.0};
	float level{1.0f};
	std::optional<double> crackle;
};


// Calls with each of a tube's flashes in turn, the last of which does not end.
template <typename Function> void EachFlash(const Flicker &flicker, Function call)
{
	double begins = flicker.start;
	for (int index = 0; index < flicker.strikes; ++index)
	{
		Random random = Random::FromKeys(flicker.seed, static_cast<std::uint64_t>(index));
		const float later = static_cast<float>(index + 1) / static_cast<float>(flicker.strikes);
		const float seconds = kLeastFlash + (kMostFlash - kLeastFlash) * later * random.NextFloat();
		Flash flash{begins, begins + seconds, random.Range(kLeastFlashLevel, kTubeFlash), {}};
		const bool crackles = random.NextFloat() < kCrackleChance;
		const float at = random.Range(0.3f, 0.7f);
		if (seconds > kCrackleFlash && crackles)
			flash.crackle = begins + seconds * at;
		begins = flash.ends + random.Range(kLeastDark, kMostDark);
		call(flash);
	}
	call(Flash{begins, HUGE_VAL, 1.0f, {}});
}


float TubeAt(const Flicker &flicker, double time)
{
	float level = 0.0f;
	EachFlash(
	    flicker,
	    [&](const Flash &flash)
	    {
		    if (time < flash.begins || time >= flash.ends)
			    return;
		    level = flash.level;
		    if (std::isinf(flash.ends))
			    return;
		    const double step = std::floor((time - flash.begins) * kSputterRate);
		    const auto key = static_cast<std::uint64_t>(std::llround(flash.begins * 1000.0 + step));
		    level *= 1.0f - kSputter * Random::FromKeys(~flicker.seed, key).NextFloat();
		    if (flash.crackle && time >= *flash.crackle && time < *flash.crackle + kCrackleSeconds)
			    level *= kCrackleLevel;
	    });
	return level;
}


// A value from 0 to 1 at each whole number, eased between.
float NoiseAt(std::uint64_t seed, double at)
{
	const double whole = std::floor(at);
	const auto valueAt = [&](double index)
	{
		return Random::FromKeys(seed, static_cast<std::uint64_t>(static_cast<std::int64_t>(index)))
		    .NextFloat();
	};
	const float before = valueAt(whole);
	return before +
	       (valueAt(whole + 1.0) - before) * Ease(Easing::InOutQuad, static_cast<float>(at - whole));
}


// Calls with each drop of the spell a time is in: when it begins, when it ends and how bright it is.
template <typename Function> void EachDrop(const Flicker &flicker, double spell, Function call)
{
	Random random =
	    Random::FromKeys(flicker.seed, static_cast<std::uint64_t>(static_cast<std::int64_t>(spell)));
	double begins = flicker.start + spell * kFaultSpell + random.Range(0.0f, kFaultLatest);
	const int drops = random.Range(1, kMostDrops);
	for (int index = 0; index < drops; ++index)
	{
		const double ends = begins + random.Range(kLeastDrop, kMostDrop);
		call(begins, ends, kMostDropLevel * random.NextFloat());
		begins = ends + random.Range(kLeastDrop, kMostBetween);
	}
}


double SpellOf(const Flicker &flicker, double time)
{
	return std::floor((time - flicker.start) / kFaultSpell);
}
} // namespace


float EvaluateFlicker(const Flicker &flicker, double time)
{
	switch (flicker.kind)
	{
		case FlickerKind::Tube: return TubeAt(flicker, time);
		case FlickerKind::Flame:
		{
			const double since = time - flicker.start;
			const float sway = NoiseAt(flicker.seed, since * kFlameSway);
			const float shiver = NoiseAt(~flicker.seed, since * kFlameShiver);
			return 1.0f - kFlameDepth * (sway + (shiver - sway) * kShiverShare);
		}
		case FlickerKind::Fault:
		{
			float level = 1.0f;
			EachDrop(
			    flicker, SpellOf(flicker, time),
			    [&](double begins, double ends, float dropped)
			    {
				    if (time >= begins && time < ends)
					    level = dropped;
			    });
			return level;
		}
	}
	return 1.0f;
}


std::vector<FlickerArc> ArcsBetween(const Flicker &flicker, double after, double until)
{
	std::vector<FlickerArc> arcs;
	const auto add = [&](double time, bool strike)
	{
		if (time > after && time <= until)
			arcs.push_back({time, strike});
	};
	if (flicker.kind == FlickerKind::Tube)
		EachFlash(
		    flicker,
		    [&](const Flash &flash)
		    {
			    add(flash.begins, true);
			    if (flash.crackle)
				    add(*flash.crackle, false);
		    });
	else if (flicker.kind == FlickerKind::Fault)
		for (double spell = SpellOf(flicker, after); spell <= SpellOf(flicker, until); ++spell)
			EachDrop(flicker, spell, [&](double begins, double, float) { add(begins, false); });
	return arcs;
}
} // namespace Jettison::Math
