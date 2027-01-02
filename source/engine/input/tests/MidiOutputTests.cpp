#include <jettison/input/MidiOutput.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <jettison/input/MidiFollower.h>
#include <jettison/test/LogCapture.h>
#include <jettison/time/MusicClock.h>

using namespace Jettison;
using namespace Jettison::Input;
using namespace std::chrono_literals;

// What is sent and when, with none of the machine's MIDI and no real time (MidiSenderTests.cpp has the
// kernel's part).
namespace
{
using Clock = MidiOutput::Clock;
using Bytes = std::vector<std::uint8_t>;

constexpr Clock::time_point kStart{1000s};
constexpr Clock::duration kFrame = 16ms;


double Milliseconds(Clock::duration duration)
{
	return std::chrono::duration<double, std::milli>{duration}.count();
}


// An output and all it sent, played a frame at a time.
struct Played
{
	Played()
	{
		output->Open("piano");
	}


	void Until(Clock::time_point end)
	{
		for (; now < end; now += kFrame)
			output->Update(music, now);
	}


	// Those of them that are of a kind, by the high half of the status byte, or for 0xF0 and up all of
	// it.
	std::vector<MidiMessage> Of(int status) const
	{
		std::vector<MidiMessage> of;
		for (const MidiMessage &message : sent)
			if ((status >= 0xF0 ? message.bytes[0] : message.bytes[0] & 0xF0) == status)
				of.push_back(message);
		return of;
	}


	std::set<int> Sounding() const
	{
		std::set<int> keys;
		for (const MidiMessage &message : sent)
			if (const std::optional<MidiNote> note = NoteOf(message))
			{
				const int key = note->channel * 128 + note->key;
				if (note->on)
					keys.insert(key);
				else
					keys.erase(key);
			}
		return keys;
	}

	std::vector<MidiMessage> sent;
	std::optional<MidiOutput> output{
	    std::in_place, [this](const MidiMessage &message) { sent.push_back(message); }};
	Time::MusicClock music;
	Clock::time_point now{kStart};
};


// Gear as simple as can be: it counts ticks from where it is told it is, and says how far out it is at
// each, in ticks.
struct Gear
{
	void Hear(const MidiMessage &message, const Time::MusicClock &music, Clock::duration delay)
	{
		switch (message.bytes[0])
		{
			case 0xFA: next = 0; [[fallthrough]];
			case 0xFB: runs = true; break;
			case 0xFC: runs = false; break;
			case 0xF2: next = (message.bytes[1] | message.bytes[2] << 7) * 6; break;
			case 0xF8:
				if (runs)
					out = *music.PlaceAt(message.at - delay) * 24.0 - next++;
				break;
			default: break;
		}
	}

	bool runs{false};
	int next{0};
	double out{0.0};
};


// A crotchet long each, from a place on, the keys one after another.
std::vector<MidiPartMessage> Notes(int count, double from = 0.0)
{
	std::vector<MidiPartMessage> part;
	for (int note = 0; note < count; ++note)
	{
		const auto key = static_cast<std::uint8_t>(note % 128);
		part.push_back({from + note, {0x92, key, 80}});
		part.push_back({from + note + 0.75, {0x82, key, 64}});
	}
	return part;
}
} // namespace


TEST_CASE("MIDI output: a part goes in the music, each message at its time and by its port's delay")
{
	for (const Clock::duration delay : {0ms, 35ms, -35ms})
	{
		CAPTURE(delay.count());
		Played played;
		std::vector<MidiPartMessage> part = Notes(8);
		part.insert(part.begin() + 3, {0.8, {0xB5, 7, 100}});
		part.push_back({7.8, {0xC5, 12}});
		part.push_back({7.9, {0xE5, 0, 96}});
		std::vector<MidiPartMessage> mixed = part;
		std::ranges::shuffle(mixed, std::mt19937{1});
		played.output->SetPart(0, mixed);
		played.output->SetDelay(0, delay);
		std::ranges::stable_sort(part, {}, &MidiPartMessage::place);
		const Clock::time_point begins = kStart + 100ms;
		played.music.Set(begins, 0.0, 120.0);
		played.Until(kStart + 6s);
		REQUIRE(played.sent.size() == part.size());
		for (std::size_t index = 0; index < part.size(); ++index)
		{
			CAPTURE(index);
			CHECK(played.sent[index].bytes == part[index].bytes);
			CHECK(
			    std::chrono::abs(
			        played.sent[index].at - delay - begins -
			        std::chrono::round<Clock::duration>(part[index].place * 500ms)) <= 1ns);
		}
	}
}


TEST_CASE("MIDI output: as the music stands what sounds is let go, and it goes on where it was")
{
	Played played;
	std::vector<MidiPartMessage> part = Notes(16);
	part.push_back({0.1, {0xB2, 64, 127}});
	part.push_back({0.1, {0xB2, 7, 90}});
	part.push_back({0.1, {0xC2, 3}});
	played.output->SetPart(0, part);
	played.music.Set(kStart, 0.0, 120.0);
	played.Until(kStart + 1100ms);
	CHECK(played.Sounding().size() == 1);
	played.music.SetTempo(played.now, 0.0);
	const Clock::time_point stood = played.now;
	played.Until(kStart + 5s);
	CHECK(played.Sounding().empty());
	CHECK(played.Of(0x90).size() == 3);
	CHECK(played.sent.back().at <= stood + 11ms);
	CHECK(played.sent.back().bytes == Bytes{0xB2, 64, 0});

	// What was set before is set again, and no note is struck twice.
	const std::size_t before = played.sent.size();
	played.music.SetTempo(played.now + 50ms, 120.0);
	const Clock::time_point goes = played.now + 50ms;
	played.Until(goes + 5s);
	CHECK(played.sent[before].bytes == Bytes{0xB2, 64, 127});
	CHECK(played.sent[before + 1].bytes == Bytes{0xB2, 7, 90});
	CHECK(played.sent[before + 2].bytes == Bytes{0xC2, 3});
	CHECK(played.sent[before + 2].at == goes - 1ms);
	const std::vector<MidiMessage> struck = played.Of(0x90);
	REQUIRE(struck.size() > 10);
	for (std::size_t note = 0; note < struck.size(); ++note)
		CHECK(struck[note].bytes[1] == note);
	CHECK(Milliseconds(struck[3].at - played.music.TimeOf(3.0).value()) == doctest::Approx(0.0));
}


TEST_CASE("MIDI output: another tempo moves all that is to come, and each still goes once")
{
	Played played;
	played.output->SetPart(0, Notes(60));
	played.output->SendClock(0, true);
	played.music.Set(kStart + 50ms, 0.0, 120.0);
	std::vector<std::pair<Clock::time_point, double>> tempos;
	std::mt19937 random{3};
	while (played.now < kStart + 20s)
	{
		played.Until(played.now + 7 * kFrame);
		played.music.SetTempo(played.now, 60.0 + static_cast<double>(random() % 120));
		tempos.emplace_back(played.now, played.music.TempoAt(played.now));
	}
	played.Until(played.now + 1s);
	const std::vector<MidiMessage> struck = played.Of(0x90);
	REQUIRE(struck.size() > 20);
	for (std::size_t note = 0; note < struck.size(); ++note)
	{
		CHECK(struck[note].bytes[1] == note);

		// What was due sooner than it could be taken back went by the tempo before, up to three times
		// this.
		CHECK(std::abs(Milliseconds(struck[note].at - *played.music.TimeOf(double(note)))) < 30.0);
	}
	const std::vector<MidiMessage> ticks = played.Of(0xF8);
	for (std::size_t tick = 0; tick < ticks.size(); ++tick)
		CHECK(
		    std::abs(Milliseconds(ticks[tick].at - *played.music.TimeOf(double(tick) / 24.0))) < 30.0);
	CHECK(
	    double(ticks.size()) ==
	    doctest::Approx(*played.music.PlaceAt(played.now) * 24.0).epsilon(0.005));
	CHECK(played.Of(0xFA).size() == 1);
	CHECK(played.Of(0xFC).empty());
	CHECK(played.Of(0xFB).empty());
}


TEST_CASE("MIDI output: a clock says start, stop, its place and continue, as MIDI has them")
{
	Played played;
	played.output->SendClock(0, true);
	played.music.Set(kStart + 100ms, 0.0, 120.0);
	played.Until(kStart + 1100ms);
	REQUIRE(played.sent.size() > 24);
	CHECK(played.sent[0].bytes == Bytes{0xFA});
	CHECK(played.sent[0].at == kStart + 99ms);
	CHECK(played.sent[1].bytes == Bytes{0xF8});
	CHECK(played.sent[1].at == kStart + 100ms);
	CHECK(played.sent[25].at == kStart + 600ms);

	// It stands within its third crotchet, and goes on from there: from the next semiquaver.
	played.music.Set(played.now, 2.2, 0.0);
	played.Until(kStart + 2s);
	CHECK(played.sent.back().bytes == Bytes{0xFC});
	std::size_t before = played.sent.size();
	const Clock::time_point goes = played.now + 20ms;
	played.music.SetTempo(goes, 120.0);
	played.Until(kStart + 3s);
	CHECK(played.sent[before].bytes == Bytes{0xF2, 9, 0});
	const std::vector<MidiMessage> continues = played.Of(0xFB);
	REQUIRE(continues.size() == 1);
	CHECK(Milliseconds(*played.music.TimeOf(2.25) - continues[0].at) == doctest::Approx(1.0));

	// A jump: stopped, told where, and continued; and to its beginning, started.
	before = played.sent.size();
	played.music.Set(played.now + 10ms, 40.0, 120.0);
	played.Until(kStart + 4s);
	Bytes said;
	for (std::size_t index = before; index < played.sent.size(); ++index)
		if (played.sent[index].bytes[0] != 0xF8)
			said.insert(said.end(), played.sent[index].bytes.begin(), played.sent[index].bytes.end());
	CHECK(said == Bytes{0xFC, 0xF2, 32, 1, 0xFB});
	played.music.Set(played.now + 10ms, 0.0, 120.0);
	played.Until(kStart + 5s);
	CHECK(played.Of(0xFA).size() == 2);
	CHECK(played.Of(0xFC).size() == 3);

	// Turned off it is stopped, and nothing more comes.
	played.output->SendClock(0, false);
	played.Until(kStart + 6s);
	CHECK(played.sent.back().bytes == Bytes{0xFC});
}


TEST_CASE("MIDI output: a loop said ahead is played round, with nothing lost at its seam")
{
	Played played;
	played.output->SetPart(0, Notes(4));
	played.output->SendClock(0, true);
	played.music.Set(kStart + 20ms, 0.0, 120.0);
	for (int round = 1; round <= 5; ++round)
		played.music.Set(kStart + 20ms + round * 2s, 0.0, 120.0);
	played.Until(kStart + 12001ms);
	const std::vector<MidiMessage> struck = played.Of(0x90);
	REQUIRE(struck.size() == 24);
	for (std::size_t note = 0; note < struck.size(); ++note)
	{
		CHECK(struck[note].bytes[1] == note % 4);
		CHECK(struck[note].at == kStart + 20ms + note * 500ms);
	}
	CHECK(played.Of(0xF8).size() == 24 * 24);
	CHECK(played.Of(0xFA).size() == 6);
}


TEST_CASE(
    "MIDI output: music that has just begun is played from its beginning, and later from where it is")
{
	Played played;
	played.output->SetPart(0, Notes(8));
	played.output->SendClock(0, true);

	// Set by a frame for the moment it runs in, and seen by the output a little after.
	played.music.Set(played.now - 10ms, 0.0, 120.0);
	played.Until(kStart + 700ms);
	REQUIRE(played.sent.size() > 2);
	CHECK(played.Of(0xFA).size() == 1);
	CHECK(played.Of(0x90).at(0).at <= kStart + 10ms);
	CHECK(played.Of(0x90).size() == 2);
	CHECK(played.Of(0xF8).size() == 34);

	// A port that is opened as it plays.
	played.output->Open("drums");
	played.output->SendClock(1, true);
	const std::size_t before = played.sent.size();
	played.Until(kStart + 1500ms);
	Bytes said;
	for (std::size_t index = before; index < played.sent.size(); ++index)
		if (played.sent[index].port == 1 && played.sent[index].bytes[0] != 0xF8)
			said.insert(said.end(), played.sent[index].bytes.begin(), played.sent[index].bytes.end());
	CHECK(said == Bytes{0xF2, 6, 0, 0xFB});
}


TEST_CASE("MIDI output: a frame longer than what is given ahead leaves the gear where the music is")
{
	// Another tempo as it comes back is no reason to make up for what was missed.
	for (const double tempo : {120.0, 121.0})
	{
		CAPTURE(tempo);
		Played played;
		played.output->SetPart(0, Notes(40));
		played.output->SendClock(0, true);
		played.music.Set(kStart + 20ms, 0.0, 120.0);
		played.Until(kStart + 1s);
		played.now += 7s;
		played.music.SetTempo(played.now, tempo);
		const std::size_t before = played.Of(0xF8).size();
		played.Until(played.now + 100ms);

		// Those given before it, two seconds' at 48 a second, and those of the tenth since.
		CHECK(played.Of(0xF8).size() - before < 105);
		CHECK(played.Sounding().size() < 2);
		played.Until(played.now + 1900ms);
		for (const MidiMessage &note : played.Of(0x90))
			CHECK(std::abs(Milliseconds(note.at - *played.music.TimeOf(note.bytes[1]))) < 11.0);
		CHECK(played.Of(0xFC).size() == 1);
		CHECK(played.Of(0xFB).size() == 1);
		MidiFollower follower{0};
		for (const MidiMessage &message : played.sent)
			follower.Hear(message);
		CHECK(
		    *follower.Music().PlaceAt(played.now) ==
		    doctest::Approx(*played.music.PlaceAt(played.now)).epsilon(0.001));
	}
}


TEST_CASE("MIDI output: work that is slow is not done over for ever, and what was given goes on")
{
	// Each time it is asked, the clock has gone on by so much, and then by so many times that.
	Clock::time_point now{kStart};
	Clock::duration slow{0};
	int slower = 1;
	int asked = 0;
	std::vector<MidiMessage> sent;
	MidiOutput output{
	    [&](const MidiMessage &message) { sent.push_back(message); },
	    [&]
	    {
		    constexpr int kForEver = 1000;
		    if (++asked > kForEver)
			    throw std::runtime_error{"the update does not end"};
		    now += slow;
		    slow *= slower;
		    return now;
	    }};
	output.Open("piano");
	output.SetPart(0, Notes(40));
	Time::MusicClock music;
	music.Set(kStart, 0.0, 120.0);
	const auto until = [&](Clock::duration end)
	{
		for (; now < kStart + end; now += kFrame)
			output.Update(music, now);
	};
	until(1s);

	// Longer than what it leaves itself at first, which it then leaves more.
	slow = 6ms;
	music.SetTempo(now, 125.0);
	asked = 0;
	output.Update(music, now);
	CHECK(asked < 10);
	slow = 0ms;
	until(3s);

	// More each time than it left: given up for that frame, said once, and done in the next.
	const Test::LogCapture log{"midi", Core::Severity::Warning};
	slow = 6ms;
	slower = 2;
	music.SetTempo(now, 130.0);
	asked = 0;
	output.Update(music, now);
	CHECK(asked < 10);
	slow = 0ms;
	until(8s);
	CHECK(log.Messages().size() == 1);

	int key = 0;
	for (const MidiMessage &message : sent)
		if ((message.bytes[0] & 0xF0) == 0x90)
		{
			CAPTURE(key);
			CHECK(message.bytes[1] == key++);
			CHECK(std::abs(Milliseconds(message.at - *music.TimeOf(message.bytes[1]))) < 30.0);
		}
	CHECK(key > 14);
}


// Whatever the music does, whoever counts the ticks is where it is, and no note is left sounding.
TEST_CASE("MIDI output: gear is with the music through stops, jumps, tempos and delays")
{
	for (unsigned seed = 0; seed < 30; ++seed)
	{
		CAPTURE(seed);
		std::mt19937 random{seed};
		std::vector<MidiMessage> all;
		{
			Played played;
			played.output->SetPart(0, Notes(300));
			played.output->SendClock(0, true);
			played.music.Set(kStart + 30ms, 0.0, 110.0);
			Gear gear;
			std::size_t heard = 0;
			Clock::duration delay{0};
			for (int turn = 0; turn < 40; ++turn)
			{
				CAPTURE(turn);
				const auto at = played.now + std::chrono::milliseconds{random() % 300} - 100ms;
				const double place = static_cast<double>(random() % 20000) / 100.0;
				const double tempo = 60.0 + static_cast<double>(random() % 140);
				const int what = static_cast<int>(random() % 6);
				CAPTURE(what);
				if (what == 0)
					played.music.Set(at, place, tempo);
				else if (what == 1)
					played.music.Set(at, 0.0, tempo);
				else if (what == 2 && played.music.PlaceAt(at))
					played.music.SetTempo(at, 0.0);
				else if (what == 3)
					played.output->SetDelay(
					    0, delay = std::chrono::milliseconds{static_cast<int>(random() % 80) - 40});
				else if (what == 4)
					played.output->SetPart(0, Notes(300, static_cast<double>(random() % 4) / 8.0));
				else if (played.music.PlaceAt(at))
					played.music.SetTempo(at, tempo);

				// Sometimes no more than a frame or two before the next.
				played.Until(played.now + (random() % 3 == 0 ? 20ms : 2500ms));
				if (turn % 5 != 4)
					continue;
				played.Until(played.now + 2500ms);
				for (; heard < played.sent.size(); ++heard)
					gear.Hear(played.sent[heard], played.music, delay);
				const bool goes = played.music.TempoAt(played.now) > 0.0;
				CHECK(gear.runs == goes);
				if (goes)
					CHECK(std::abs(gear.out) < 0.001);
				else
					CHECK(played.Sounding().empty());
			}
			CHECK(std::ranges::is_sorted(played.sent, {}, &MidiMessage::at));
			all = played.sent;
			played.sent.clear();
			played.output.reset();
			all.insert(all.end(), played.sent.begin(), played.sent.end());
		}
		Played end;
		end.sent = std::move(all);
		CHECK(end.Of(0x90).size() > 50);
		CHECK(end.Sounding().empty());
	}
}


TEST_CASE("MIDI output: gear is in time with another's clock that is followed, though that jitters")
{
	Played played;
	played.output->SendClock(0, true);
	MidiFollower follower{7};
	const Clock::time_point start = kStart + 1s;
	Time::MusicClock real;
	real.Set(start, 0.0, 120.0);

	// Its ticks as a computer sends them, 1 ms out, before it starts too, as most gear has it. They are
	// heard a frame late.
	std::mt19937_64 random{5};
	std::normal_distribution<double> spread{0.0, 0.001};
	std::vector<MidiMessage> given;
	for (int tick = -48; tick < 960; ++tick)
	{
		if (tick == 0)
			given.push_back({.at = start - 10ms, .port = 7, .bytes = {0xFA}});
		given.push_back(
		    {.at = start + std::chrono::round<Clock::duration>(
		                       std::chrono::duration<double>{tick / 48.0 + spread(random)}),
		     .port = 7,
		     .bytes = {0xF8}});
	}
	std::size_t next = 0;
	for (; next < given.size(); played.now += kFrame)
	{
		for (; next < given.size() && given[next].at <= played.now; ++next)
			follower.Hear(given[next]);
		played.output->Update(follower.Music(), played.now);
	}
	CHECK(played.Of(0xFA).size() == 1);
	CHECK(played.Of(0xFC).empty());
	const std::vector<MidiMessage> ticks = played.Of(0xF8);
	REQUIRE(ticks.size() > 900);

	// From two crotchets on the follower has the tempo.
	double worst = 0.0;
	for (std::size_t tick = 48; tick < ticks.size(); ++tick)
		worst = std::max(
		    worst, std::abs(Milliseconds(
		               ticks[tick].at - real.TimeOf(static_cast<double>(tick) / 24.0).value())));
	MESSAGE("at worst " << worst << " ms out");
	CHECK(worst < 1.5);
}


TEST_CASE("MIDI output: a message of its own time goes then, whatever the music does, and is let go of")
{
	Played played;
	played.output->SetDelay(0, 10ms);
	played.output->Send({.at = kStart + 3s, .port = 0, .bytes = {0x90, 60, 100}});
	played.output->Send({.at = kStart + 40ms, .port = 0, .bytes = {0xB0, 64, 127}});
	played.output->Send({.at = {}, .port = 0, .bytes = {0x91, 61, 100}});
	played.music.Set(kStart, 0.0, 120.0);
	played.Until(kStart + 1s);
	played.music.SetTempo(played.now, 0.0);
	played.Until(kStart + 4s);
	REQUIRE(played.sent.size() == 3);
	CHECK(played.sent[0].bytes == Bytes{0x91, 61, 100});
	CHECK(played.sent[1].at == kStart + 50ms);
	CHECK(played.sent[2].at == kStart + 3010ms);
	CHECK(played.Sounding().size() == 2);
}


TEST_CASE("MIDI output: a port whose clock is followed is not led, nor one that is led followed")
{
	const std::string name = "a port that is not there";
	Played played;
	MidiInput input;
	const std::uint32_t port = played.output->Open(name);
	{
		const MidiFollower follower{input, name};
		const MidiFollower second = follower;
		CHECK_THROWS_WITH_AS(
		    played.output->SendClock(port, true),
		    "MIDI port 'a port that is not there' is sent no clock, since its own is followed: gear "
		    "may "
		    "send back the clock it is sent, and the music would follow itself",
		    std::invalid_argument);

		// All else goes both ways, and the clock of any other port.
		played.output->SetPart(port, {{0.0, {0x90, 60, 90}}});
		played.output->SendClock(0, true);
	}
	played.output->SendClock(port, true);
	played.output->SendClock(port, true);
	CHECK_THROWS_WITH_AS(
	    (MidiFollower{input, name}),
	    "MIDI port 'a port that is not there' has no clock to follow, since it is sent ours: gear may "
	    "send back the clock it is sent, and the music would follow itself",
	    std::invalid_argument);
	CHECK(input.Open(name) == 0);
	played.output->SendClock(port, false);
	const MidiFollower follower{input, name};
}


TEST_CASE("MIDI output: what is not one whole message is refused")
{
	Played played;
	for (const Bytes &bytes : std::vector<Bytes>{
	         {},
	         {60, 90},
	         {0x90, 60},
	         {0x90, 60, 90, 1},
	         {0xC0, 5, 5},
	         {0x90, 200, 1},
	         {0xF0, 1, 0xF7},
	         {0xF4}})
	{
		CHECK_THROWS_AS(played.output->SetPart(0, {{0.0, bytes}}), std::invalid_argument);
		CHECK_THROWS_AS(
		    played.output->Send({.at = {}, .port = 0, .bytes = bytes}), std::invalid_argument);
	}
	CHECK_THROWS_AS(played.output->SetPart(0, {{std::nan(""), {0xF8}}}), std::invalid_argument);
	CHECK_THROWS_AS(played.output->SetDelay(1, 1ms), std::invalid_argument);
}


TEST_CASE("MIDI output: a system exclusive message goes whole and in its turn, and says how far it is")
{
	Played played;
	Bytes dump(8000, 0x11);
	dump.front() = 0xF0;
	dump.back() = 0xF7;
	const Bytes small{0xF0, 1, 2, 0xF7};
	std::vector<std::pair<MidiEnd, Clock::time_point>> ended;
	const auto tell = [&](MidiEnd how, Clock::time_point at) { ended.emplace_back(how, at); };
	played.output->SetPace(0, {.between = 50ms});
	const std::uint64_t first = played.output->SendExclusive(0, dump, tell);
	const std::uint64_t second = played.output->SendExclusive(0, small, tell);
	CHECK(played.output->Progress(first) == MidiProgress{0, 8000});
	played.Until(kStart + 1s);

	// 3125 bytes a second.
	const std::size_t gone = played.output->Progress(first)->gone;
	CHECK(gone > 2950);
	CHECK(gone < 3125);
	CHECK(played.output->Progress(second) == MidiProgress{0, 4});
	CHECK(played.sent.empty());
	played.Until(kStart + 3s);
	REQUIRE(played.sent.size() == 2);
	CHECK(played.sent[0].bytes == dump);
	CHECK(played.sent[1].bytes == small);
	REQUIRE(ended.size() == 2);
	CHECK(ended[0].first == MidiEnd::Gone);
	CHECK(Milliseconds(ended[0].second - played.sent[0].at) == doctest::Approx(2561.0));
	CHECK(played.sent[1].at - ended[0].second >= 50ms);
	CHECK(played.sent[1].at - ended[0].second < 80ms);
	CHECK_FALSE(played.output->Progress(first));
	played.output->StopExclusive(first);
	CHECK(played.sent.size() == 2);
}


TEST_CASE("MIDI output: the clock goes through a system exclusive message, and notes wait for its end")
{
	// A question that a note may wait for, and a dump that the part stands for.
	for (const std::size_t size : {std::size_t{40}, std::size_t{4000}})
	{
		CAPTURE(size);
		Played played;
		played.output->SetPart(0, Notes(40));
		played.output->SendClock(0, true);
		played.music.Set(kStart + 20ms, 0.0, 120.0);
		std::mt19937 random{11};
		std::vector<std::pair<Clock::time_point, Clock::time_point>> windows;
		Bytes bytes(size, 1);
		bytes.front() = 0xF0;
		bytes.back() = 0xF7;
		for (int frame = 0; frame < 1000; ++frame)
		{
			if (frame % 100 == 0)
				played.output->SendExclusive(
				    0, bytes, [&](MidiEnd, Clock::time_point at) { windows.emplace_back(at, at); });
			if (frame % 7 == 0)
				played.output->Send(
				    {.at = played.now + std::chrono::milliseconds{random() % 3000},
				     .port = 0,
				     .bytes = {0xB3, 7, 5}});
			if (frame == 500)
				played.music.SetTempo(played.now, 97.0);
			played.Until(played.now + kFrame);
		}
		played.music.Set(played.now, 0.0, 0.0);
		played.Until(played.now + 4s);

		const std::vector<MidiMessage> exclusives = played.Of(0xF0);
		REQUIRE(exclusives.size() == 10);
		REQUIRE(windows.size() == 10);
		for (std::size_t index = 0; index < windows.size(); ++index)
			windows[index].first = exclusives[index].at;
		for (const MidiMessage &message : played.sent)
			if (message.bytes[0] < 0xF8 && message.bytes[0] != 0xF0)
				for (const auto &[begins, ends] : windows)
					CHECK_FALSE((message.at > begins && message.at < ends));
		CHECK(played.Of(0xB0).size() == 143);
		CHECK(played.Sounding().empty());

		// Not a tick is lost, nor the gear stopped till the end.
		const std::vector<MidiMessage> ticks = played.Of(0xF8);
		for (std::size_t tick = 1; tick < ticks.size(); ++tick)
			CHECK(Milliseconds(ticks[tick].at - ticks[tick - 1].at) < 27.0);
		CHECK(played.Of(0xFC).size() == 1);
		CHECK(played.Of(0xFB).empty());
		const std::vector<MidiMessage> struck = played.Of(0x90);
		if (size == 40)
		{
			for (std::size_t note = 0; note < struck.size(); ++note)
				CHECK(struck[note].bytes[1] == note);
			CHECK(struck.size() > 25);
		}
		else
			CHECK(struck.size() < 20);
	}
}


TEST_CASE("MIDI output: a jump within a system exclusive message is told the gear at its end")
{
	Played played;
	played.output->SendClock(0, true);
	played.music.Set(kStart + 20ms, 0.0, 120.0);
	played.Until(kStart + 1s);
	Bytes bytes(3125, 1);
	bytes.front() = 0xF0;
	bytes.back() = 0xF7;
	Clock::time_point ends;
	played.output->SendExclusive(0, bytes, [&](MidiEnd, Clock::time_point at) { ends = at; });
	played.Until(kStart + 1200ms);
	played.music.Set(played.now, 40.0, 120.0);
	played.Until(kStart + 4s);
	REQUIRE(played.Of(0xF2).size() == 1);
	REQUIRE(played.Of(0xFB).size() == 1);
	const MidiMessage place = played.Of(0xF2)[0];
	CHECK(place.at >= ends);
	CHECK(played.Of(0xFB)[0].at >= place.at);
	const double said = (place.bytes[1] | place.bytes[2] << 7) / 4.0;
	CHECK(Milliseconds(*played.music.TimeOf(said) - played.Of(0xFB)[0].at) == doctest::Approx(1.0));
}


TEST_CASE("MIDI output: a system exclusive message is stopped with its end, or before it begins")
{
	Played played;
	Bytes dump(20000, 0x22);
	dump.front() = 0xF0;
	dump.back() = 0xF7;
	std::vector<MidiEnd> ended;
	const auto tell = [&](MidiEnd how, Clock::time_point) { ended.push_back(how); };
	const std::uint64_t first = played.output->SendExclusive(0, dump, tell);
	const std::uint64_t second = played.output->SendExclusive(0, dump, tell);
	played.Until(kStart + 1s);
	played.output->StopExclusive(second);
	played.output->StopExclusive(first);
	played.output->Send({.at = played.now, .port = 0, .bytes = {0x90, 60, 64}});
	played.Until(kStart + 1100ms);
	REQUIRE(ended.size() == 2);
	CHECK(ended == std::vector{MidiEnd::Stopped, MidiEnd::Stopped});
	REQUIRE(played.sent.size() == 2);
	const Bytes &cut = played.sent[0].bytes;
	CHECK(cut.size() > 2900);
	CHECK(cut.size() < 3300);
	CHECK(cut[cut.size() - 2] == 0x22);
	CHECK(cut.back() == 0xF7);
	CHECK(played.sent[1].bytes == Bytes{0x90, 60, 64});

	// What an output leaves as it goes is ended too.
	played.output->SendExclusive(0, dump);
	played.Until(kStart + 2s);
	played.output.reset();
	CHECK(played.sent[2].bytes.size() > 2000);
	CHECK(played.sent[2].bytes.back() == 0xF7);
}


TEST_CASE("MIDI output: what is no system exclusive message is refused, and a pace that is none")
{
	Played played;
	for (const Bytes &bytes :
	     std::vector<Bytes>{{}, {0xF0}, {0xF0, 1}, {1, 0xF7}, {0xF0, 0x80, 0xF7}, {0x90, 60, 64}})
		CHECK_THROWS_AS(played.output->SendExclusive(0, bytes), std::invalid_argument);
	CHECK_THROWS_AS(played.output->SendExclusive(1, {0xF0, 0xF7}), std::invalid_argument);
	for (const MidiPace &pace :
	     {MidiPace{.piece = 0}, MidiPace{.piece = kMostMidiPiece + 1}, MidiPace{.every = 0ns},
	      MidiPace{.between = -1ns}})
		CHECK_THROWS_AS(played.output->SetPace(0, pace), std::invalid_argument);
}
