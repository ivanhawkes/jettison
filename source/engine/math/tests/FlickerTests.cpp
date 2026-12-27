#include <jettison/math/Flicker.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace Jettison::Math;

namespace
{
constexpr double kFrame = 1.0 / 240.0;

// The light's turns from brightening to darkening and back, by more than a tenth of it, as WCAG
// counts them: the times of each.
std::vector<double> TurnsOf(const std::vector<float> &levels)
{
	constexpr float kSeen = 0.1f;
	std::vector<double> turns;
	float extreme = levels.front();
	int way = 0;
	for (std::size_t index = 0; index < levels.size(); ++index)
	{
		const float change = levels[index] - extreme;
		if (way == 0 ? std::abs(change) >= kSeen : change * static_cast<float>(way) <= -kSeen)
		{
			way = change > 0.0f ? 1 : -1;
			extreme = levels[index];
			turns.push_back(static_cast<double>(index) * kFrame);
		}
		else if (change * static_cast<float>(way) > 0.0f)
			extreme = levels[index];
	}
	return turns;
}


int MostInASecond(const std::vector<double> &turns)
{
	int most = 0;
	for (auto first = turns.begin(); first != turns.end(); ++first)
		most = std::max(most, static_cast<int>(std::ranges::upper_bound(turns, *first + 1.0) - first));
	return most;
}
} // namespace


TEST_CASE("Flicker: a tube is dark, strikes as often as it is told and holds")
{
	for (std::uint64_t seed = 0; seed < 20; ++seed)
	{
		CAPTURE(seed);
		const Flicker tube{FlickerKind::Tube, seed, 2.0, 5};
		CHECK(EvaluateFlicker(tube, 1.999) == 0.0f);
		const std::vector<FlickerArc> arcs = ArcsBetween(tube, 0.0, 60.0);
		REQUIRE(std::ranges::count(arcs, true, &FlickerArc::strike) == 6);
		CHECK(arcs.front().time == 2.0);
		CHECK(arcs.back().strike);
		for (const FlickerArc &arc : arcs)
		{
			// A strike is out of the dark into light at its very moment; a crackle is a drop.
			const float before = EvaluateFlicker(tube, arc.time - 1.0e-6);
			const float at = EvaluateFlicker(tube, arc.time);
			if (arc.strike)
			{
				CHECK(before == 0.0f);
				CHECK(at >= 0.25f);
			}
			else
				CHECK(at < before * 0.3f);
			CHECK((at == 1.0f) == (arc.time == arcs.back().time));
			CHECK((at <= kTubeFlash || at == 1.0f));
		}
		CHECK(EvaluateFlicker(tube, arcs.back().time + 1000.0) == 1.0f);
	}
	CHECK(EvaluateFlicker({FlickerKind::Tube, 1, 0.0, 0}, 0.0) == 1.0f);
}


TEST_CASE("Flicker: a flame is never out nor still, and a bad contact is good for most of its time")
{
	const Flicker flame{FlickerKind::Flame, 3};
	const Flicker fault{FlickerKind::Fault, 3};
	float least = 1.0f;
	float most = 0.0f;
	int good = 0;
	int out = 0;
	int count = 0;
	float last = EvaluateFlicker(flame, 0.0);
	for (double time = 0.0; time < 120.0; time += kFrame, ++count)
	{
		const float at = EvaluateFlicker(flame, time);
		least = std::min(least, at);
		most = std::max(most, at);
		CHECK(std::abs(at - last) < 0.05f);
		last = at;
		good += EvaluateFlicker(fault, time) == 1.0f ? 1 : 0;
		out += EvaluateFlicker(fault, time) <= 0.25f ? 1 : 0;
	}
	CHECK(least > 0.5f);
	CHECK(most - least > 0.25f);
	CHECK(good + out == count);
	CHECK(good > count * 9 / 10);
	CHECK(out > 0);
	CHECK(ArcsBetween(flame, 0.0, 120.0).empty());
}


TEST_CASE("Flicker: its arcs are each found once however the time is cut")
{
	for (const Flicker &flicker :
	     {Flicker{FlickerKind::Tube, 9, 1.0, 12}, Flicker{FlickerKind::Fault, 9, 0.0, 0}})
	{
		const std::vector<FlickerArc> whole = ArcsBetween(flicker, 0.0, 30.0);
		REQUIRE(whole.size() > 4);
		std::vector<FlickerArc> cut;
		for (int frame = 0; frame < 30 * 60; ++frame)
			std::ranges::copy(
			    ArcsBetween(flicker, frame / 60.0, (frame + 1) / 60.0), std::back_inserter(cut));
		REQUIRE(cut.size() == whole.size());
		for (std::size_t index = 0; index < cut.size(); ++index)
			CHECK(cut[index].time == whole[index].time);
	}
}


TEST_CASE("Flicker: calmed, nothing flashes more than three times a second, alone or together")
{
	const Flicker tube{FlickerKind::Tube, 4, 0.5, 20};
	const Flicker fault{FlickerKind::Fault, 5};
	std::vector<float> bare;
	std::vector<float> calm;
	std::vector<float> together;
	for (double time = 0.0; time < 20.0; time += kFrame)
	{
		const auto strobe = [](double at) { return std::fmod(at, 0.1) < 0.05 ? 1.0f : 0.0f; };
		const float eased = Calmed(time, [&](double at) { return EvaluateFlicker(tube, at); });
		bare.push_back(EvaluateFlicker(tube, time));
		calm.push_back(eased);
		together.push_back(
		    eased + Calmed(time, [&](double at) { return EvaluateFlicker(fault, at); }) +
		    Calmed(time, strobe));
	}

	// Two turns are a flash.
	CHECK(MostInASecond(TurnsOf(bare)) > 6);
	CHECK(MostInASecond(TurnsOf(calm)) <= 6);
	CHECK(MostInASecond(TurnsOf(together)) <= 6);
	CHECK(calm.back() == 1.0f);
}
