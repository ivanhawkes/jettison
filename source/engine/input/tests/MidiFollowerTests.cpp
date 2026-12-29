#include <jettison/input/MidiFollower.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include <jettison/input/Midi.h>
#include <jettison/test/LogCapture.h>

using namespace Jettison;
using namespace Jettison::Input;
using namespace std::chrono_literals;

namespace
{
using Clock = std::chrono::steady_clock;

// When a tick comes, in seconds, for when it should.
using Gear = std::function<double(std::mt19937_64 &, double)>;


Clock::time_point At(double seconds)
{
	return Clock::time_point{
	    std::chrono::round<Clock::duration>(std::chrono::duration<double>{seconds})};
}


MidiMessage Message(double seconds, std::vector<std::uint8_t> bytes, std::uint32_t port = 0)
{
	return {.at = At(seconds), .port = port, .bytes = std::move(bytes)};
}


double Uniform(std::mt19937_64 &random)
{
	return static_cast<double>(random() >> 11) * 0x1p-53;
}


// As far out as a good sequencer's worst, 0.302 ms: the Pioneer Toraiz Squid's in Innerclock Systems'
// Litmus tests (innerclocksystems.com/litmus, read 2026-12-30).
double Sequencer(std::mt19937_64 &random, double time)
{
	return time + (2.0 * Uniform(random) - 1.0) * 0.000302;
}


// The same, by an interface that is asked each millisecond, as USB's are.
double SequencerByUsb(std::mt19937_64 &random, double time)
{
	return std::ceil(Sequencer(random, time) * 1000.0) / 1000.0;
}


// A computer's, normally spread. By Sim'n Tonic's tests of 15 programs in 2026 (simntonic.com, "How
// much does U-SYNC 2.0 reduce your DAW's MIDI clock jitter", read 2026-12-30) that is 0.04 to 5 ms, 1
// ms the middle one, and 2.1 Ableton Live's on Windows.
Gear Computer(double spread)
{
	return [spread](std::mt19937_64 &random, double time)
	{
		const double radius = std::sqrt(-2.0 * std::log(1.0 - Uniform(random)));
		return time + spread * radius * std::cos(2.0 * std::numbers::pi * Uniform(random));
	};
}


struct Played
{
	// Crotchets a minute at each tick.
	std::function<double(int)> tempo{[](int) { return 120.0; }};
	Gear gear{Sequencer};
	int ticks{2000};
	std::set<int> lost{};

	// The ticks the errors are of.
	int from{96};
	int to{2000};
};


struct Errors
{
	// Of the place, in milliseconds.
	double worst{0.0};
	double mean{0.0};

	// Of the tempo, in crotchets a minute, and of how fast the music goes, as a part of it.
	double tempo{0.0};
	double speed{0.0};

	// Whether every performance ended at the right tick.
	bool counted{true};
};


// Plays it eight times over, each with other jitter, and holds the music against where the gear's own
// was, between each two ticks.
Errors Play(const Played &played)
{
	Errors errors;
	double squares = 0.0;
	int count = 0;
	for (std::uint64_t seed = 0; seed < 8; ++seed)
	{
		std::mt19937_64 random{seed};
		MidiFollower follower{0};
		follower.Hear(Message(999.9, {0xFA}));
		double time = 1000.0;
		double last = time;
		for (int tick = 0; tick < played.ticks; ++tick)
		{
			const double tempo = played.tempo(tick);
			const double interval = 2.5 / tempo;
			last = std::max(last, played.gear(random, time));
			if (!played.lost.contains(tick))
				follower.Hear(Message(last, {0xF8}));
			if (tick >= played.from && tick < played.to)
				for (const double part : {0.5, 0.99})
				{
					const Clock::time_point at = At(time + part * interval);
					if (at < At(last))
						continue;
					const double out =
					    (follower.Music().PlaceAt(at).value() * 24.0 - tick - part) * interval * 1000.0;
					errors.worst = std::max(errors.worst, std::abs(out));
					errors.speed =
					    std::max(errors.speed, std::abs(follower.Music().TempoAt(at) / tempo - 1.0));
					errors.tempo = std::max(errors.tempo, std::abs(follower.Tempo() - tempo));
					squares += out * out;
					++count;
				}
			time += interval;
		}
		errors.counted = errors.counted &&
		                 std::lround(follower.Music().PlaceAt(At(time)).value() * 24.0) == played.ticks;
	}
	errors.mean = std::sqrt(squares / count);
	return errors;
}


void Say(const std::string &what, const Errors &errors)
{
	MESSAGE(
	    what << ": out by " << errors.mean << " ms, at worst " << errors.worst << "; tempo out by "
	         << errors.tempo << ", speed by " << errors.speed * 100.0 << " %");
}


std::function<double(int)> Changing(double from, double to, int ticks)
{
	return [=](int tick)
	{ return from + (to - from) * std::clamp((tick - 500) / static_cast<double>(ticks), 0.0, 1.0); };
}


// Ticks at a steady tempo from a time on; returns when the next would come.
double Ticks(MidiFollower &follower, double from, int count, double tempo = 120.0)
{
	const double interval = 2.5 / tempo;
	for (int tick = 0; tick < count; ++tick)
		follower.Hear(Message(from + tick * interval, {0xF8}));
	return from + count * interval;
}


double Place(const MidiFollower &follower, double seconds)
{
	return follower.Music().PlaceAt(At(seconds)).value();
}
} // namespace


TEST_CASE("MIDI clock: a tempo out of ticks that jitter as real gear's do")
{
	const Errors even = Play({.gear = [](std::mt19937_64 &, double time) { return time; }, .from = 0});
	Say("Even ticks", even);
	CHECK(even.counted);

	// The first tick has no tempo yet, and the music stands until the second.
	CHECK(even.worst < 21.0);
	const Errors evenOn =
	    Play({.gear = [](std::mt19937_64 &, double time) { return time; }, .from = 1});
	CHECK(evenOn.worst < 0.001);

	const auto check = [](const char *what, const Gear &gear, double worst, double tempo)
	{
		CAPTURE(what);
		const Errors errors = Play({.gear = gear});
		Say(what, errors);
		CHECK(errors.counted);
		CHECK(errors.worst < worst);
		CHECK(errors.tempo < tempo);
	};
	check("A sequencer's", Sequencer, 0.25, 0.1);
	check("A sequencer's by USB", SequencerByUsb, 1.0, 0.2);
	check("A computer's, 1 ms", Computer(0.001), 1.5, 0.5);
	check("A computer's, 2.1 ms", Computer(0.0021), 3.0, 1.0);
	check("A computer's, 5 ms", Computer(0.005), 7.0, 2.0);
}


TEST_CASE("MIDI clock: a true change of tempo is followed, and with no jump")
{
	const auto check = [](const std::string &what, std::function<double(int)> tempo, int ticks,
	                      const Gear &gear, double worst, double worstAfter)
	{
		CAPTURE(what);
		Played played{.tempo = std::move(tempo), .gear = gear, .ticks = 3000, .from = 500};
		played.to = 500 + ticks;
		const Errors during = Play(played);
		Say(what, during);
		played.from = played.to;
		played.to = played.ticks;
		const Errors after = Play(played);
		Say("   and from then on", after);
		CHECK(during.counted);
		CHECK(during.worst < worst);
		CHECK(after.worst < worstAfter);
	};
	for (const bool computer : {false, true})
	{
		const Gear gear = computer ? Computer(0.001) : Gear{SequencerByUsb};
		const std::string by = computer ? ", a computer's" : ", a sequencer's by USB";
		const double after = computer ? 3.0 : 1.5;
		check("At once from 120 to 125" + by, Changing(120.0, 125.0, 1), 48, gear, 7.0, after);
		check("At once from 120 to 140" + by, Changing(120.0, 140.0, 1), 48, gear, 14.0, after);
		check("At once from 140 to 100" + by, Changing(140.0, 100.0, 1), 48, gear, 40.0, after);
		check("At once from 60 to 120" + by, Changing(60.0, 120.0, 1), 48, gear, 40.0, after);
		check("At once from 120 to 60" + by, Changing(120.0, 60.0, 1), 48, gear, 130.0, after);
		check("In 4 crotchets from 100 to 140" + by, Changing(100.0, 140.0, 96), 144, gear, 9.0, after);
		check(
		    "In 16 crotchets from 100 to 140" + by, Changing(100.0, 140.0, 384), 432, gear, 7.0, after);
		check(
		    "In 64 crotchets from 140 to 100" + by, Changing(140.0, 100.0, 1536), 1584, gear, 6.0,
		    after);
	}

	// No jump: from one side of a tick to the other the music is where it was.
	MidiFollower follower{0};
	follower.Hear(Message(999.9, {0xFA}));
	double time = Ticks(follower, 1000.0, 100, 120.0);
	double before = Place(follower, time);
	for (int tick = 0; tick < 100; ++tick)
	{
		follower.Hear(Message(time, {0xF8}));
		REQUIRE(Place(follower, time) == doctest::Approx(before).epsilon(1e-9));
		time += 2.5 / 170.0;
		before = Place(follower, time);
	}
}


TEST_CASE("MIDI clock: ticks that are lost are counted, and nothing is heard of it")
{
	for (const auto &[what, gear, worst] :
	     {std::tuple{"A sequencer's by USB, ticks lost", Gear{SequencerByUsb}, 1.0},
	      std::tuple{"A computer's, 1 ms, ticks lost", Computer(0.001), 1.5},
	      std::tuple{"A computer's, 2.1 ms, ticks lost", Computer(0.0021), 3.0}})
	{
		CAPTURE(what);
		const Errors errors =
		    Play({.gear = gear, .lost = {300, 500, 501, 800, 1200, 1201, 1202, 1203, 1204, 1205}});
		Say(what, errors);
		CHECK(errors.counted);
		CHECK(errors.worst < worst);
	}

	// A computer that stood still for 80 ms, and then sent all it owed at once.
	const auto stalled = [](std::mt19937_64 &, double time)
	{ return time > 1010.0 && time < 1010.08 ? 1010.08 : time; };
	const Errors errors = Play({.gear = stalled, .from = 700});
	CHECK(errors.counted);
	CHECK(errors.worst < 0.1);
}


TEST_CASE("MIDI clock: start, stop, continue and a place in the song")
{
	// Whether the gear ticks as it stands or not, it goes on where it stopped.
	for (const bool ticks : {true, false})
	{
		CAPTURE(ticks);
		MidiFollower follower{0};
		double time = ticks ? Ticks(follower, 1000.0, 48) : 1001.0;
		CHECK_FALSE(follower.Music().PlaceAt(At(time)));
		CHECK(follower.Locked() == ticks);
		CHECK(follower.Tempo() == doctest::Approx(ticks ? 120.0 : 0.0));
		follower.Hear(Message(time - 0.001, {0xFA}));
		CHECK(follower.Runs());
		time = Ticks(follower, time, 25);
		CHECK(Place(follower, time) == doctest::Approx(25.0 / 24.0));
		CHECK(follower.Music().TimeOf(4.0).value() - At(time) < 1480ms);

		// Between two ticks: the next is the first of what is still to come.
		follower.Hear(Message(time - 0.01, {0xFC}));
		CHECK_FALSE(follower.Runs());
		CHECK(Place(follower, time + 60.0) == doctest::Approx(25.0 / 24.0));
		if (ticks)
			time = Ticks(follower, time, 100);
		else
			time += 3.0071;
		follower.Hear(Message(time - 0.001, {0xFB}));
		CHECK(Place(follower, time - 0.0005) == doctest::Approx(25.0 / 24.0));
		time = Ticks(follower, time, 48);
		CHECK(Place(follower, time) == doctest::Approx(73.0 / 24.0));

		// The 20th semiquaver, as it stands and as it runs.
		follower.Hear(Message(time, {0xFC}));
		follower.Hear(Message(time, {0xF2, 20, 0}));
		CHECK(Place(follower, time) == doctest::Approx(5.0));
		follower.Hear(Message(time, {0xFB}));
		time = Ticks(follower, time + 0.002, 24);

		// Two milliseconds late is as jitter may be, and a trace of it is left in what follows.
		CHECK(Place(follower, time) == doctest::Approx(6.0).epsilon(0.001));
		follower.Hear(Message(time - 0.001, {0xF2, 0, 1}));
		time = Ticks(follower, time, 24);
		CHECK(Place(follower, time) == doctest::Approx(33.0).epsilon(0.001));

		// Started again while it runs, in time with itself or not.
		follower.Hear(Message(time - 0.001, {0xFA}));
		time = Ticks(follower, time, 24);
		CHECK(Place(follower, time) == doctest::Approx(1.0).epsilon(0.001));
		follower.Hear(Message(time - 0.001, {0xFA}));
		time = Ticks(follower, time + 0.0083, 24);
		CHECK(Place(follower, time) == doctest::Approx(1.0).epsilon(0.001));
		CHECK(follower.Tempo() == doctest::Approx(120.0).epsilon(0.001));
	}
}


TEST_CASE("MIDI clock: one that goes silent leaves the music going or stops it, and warns once")
{
	for (const WhenLost whenLost : {WhenLost::GoOn, WhenLost::Stop})
	{
		const bool goesOn = whenLost == WhenLost::GoOn;
		CAPTURE(goesOn);
		const Test::LogCapture log{"midi"};
		MidiFollower follower{0, whenLost};
		follower.Update(At(999.0));
		follower.Hear(Message(999.9, {0xFA}));
		double time = Ticks(follower, 1000.0, 240);
		follower.Update(At(time));
		CHECK(follower.Locked());
		CHECK(log.Messages().empty());
		for (int frame = 0; frame < 100; ++frame)
			follower.Update(At(time + 0.45 + frame * 0.016));
		CHECK(log.Messages().size() == 1);
		CHECK_FALSE(follower.Locked());
		CHECK(follower.Runs() == goesOn);
		CHECK(Place(follower, time + 2.0) == doctest::Approx(goesOn ? 14.0 : 10.0));

		// The cable is put back, 100 ticks on: going on, it is in time with the gear again.
		time = Ticks(follower, time + 100 * 2.5 / 120.0 + 0.004, 48);
		follower.Update(At(time));
		CHECK(follower.Locked());
		CHECK(log.Messages().size() == 1);
		CHECK(Place(follower, time) == doctest::Approx(goesOn ? 388.0 / 24.0 : 10.0).epsilon(0.0005));
		follower.Hear(Message(time - 0.001, {0xFB}));
		time = Ticks(follower, time, 24);
		CHECK(Place(follower, time) == doctest::Approx(goesOn ? 412.0 / 24.0 : 11.0).epsilon(0.0005));
	}

	// Gear that ticks only as it plays, stopped: nothing is wrong.
	const Test::LogCapture log{"midi"};
	MidiFollower follower{0};
	follower.Hear(Message(999.9, {0xFA}));
	const double time = Ticks(follower, 1000.0, 48);
	follower.Hear(Message(time, {0xFC}));
	follower.Update(At(time + 10.0));
	CHECK_FALSE(follower.Locked());
	CHECK(log.Messages().empty());
}


TEST_CASE("MIDI clock: one port is followed, and what makes no sense does no harm")
{
	MidiFollower follower{3};
	follower.Hear(Message(1000.0, {0xFA}, 2));
	follower.Hear(Message(1000.0, {0xF8}, 2));
	follower.Hear(Message(1000.0, {0x90, 60, 64}, 3));
	follower.Hear(Message(1000.0, {}, 3));
	follower.Hear(Message(1000.0, {0xF2, 1}, 3));
	CHECK_FALSE(follower.Runs());
	CHECK(follower.Tempo() == 0.0);

	// Two clocks on one port, ticks at one time, gaps, and orders in any order.
	std::mt19937_64 random{1};
	double time = 1000.0;
	for (int message = 0; message < 200000; ++message)
	{
		const double what = Uniform(random);
		const std::uint8_t status = what < 0.97    ? 0xF8
		                            : what < 0.98  ? 0xFA
		                            : what < 0.985 ? 0xFB
		                            : what < 0.99  ? 0xFC
		                                           : 0xF2;
		if (status == 0xF2)
			follower.Hear(Message(time, {status, static_cast<std::uint8_t>(random() % 128), 3}, 3));
		else
			follower.Hear(Message(time, {status}, 3));
		const double gap = Uniform(random);
		time += gap < 0.3 ? 0.0 : gap < 0.99 ? gap * 0.05 : gap * 2.0;
		REQUIRE(follower.Tempo() <= 2500.1);
		if (const std::optional<double> place = follower.Music().PlaceAt(At(time)))
			REQUIRE(std::isfinite(*place));
	}
}
