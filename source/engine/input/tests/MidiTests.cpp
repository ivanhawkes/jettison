#include <jettison/input/Midi.h>
#include <jettison/input/MidiFollower.h>

#include <doctest/doctest.h>

#include <sound/asequencer.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <jettison/test/LogCapture.h>

#include "Fixture.h"
#include "MidiSequencer.h"

using namespace Jettison;
using namespace Jettison::Input;
using namespace std::chrono_literals;

namespace
{
std::vector<MidiMessage> TakeAll(MidiInput &midi, std::size_t count)
{
	std::vector<MidiMessage> all;
	static_cast<void>(Within(
	    [&]
	    {
		    for (MidiMessage &message : midi.Take())
			    all.push_back(std::move(message));
		    return all.size() >= count;
	    }));
	return all;
}


std::vector<MidiMessage> HearAll(Instrument &instrument, std::size_t count)
{
	std::vector<MidiMessage> all;
	static_cast<void>(Within(
	    [&]
	    {
		    for (MidiMessage &message : instrument.Heard())
			    all.push_back(std::move(message));
		    return all.size() >= count;
	    }));
	return all;
}
} // namespace


TEST_CASE("MIDI: a message is a note on or off, a pedal, or neither")
{
	const auto of = [](std::vector<std::uint8_t> bytes)
	{ return MidiMessage{.at = {}, .port = 0, .bytes = std::move(bytes)}; };
	CHECK(NoteOf(of({0x93, 60, 101})) == MidiNote{true, 3, 60, 101});
	CHECK(NoteOf(of({0x83, 60, 40})) == MidiNote{false, 3, 60, 40});
	CHECK(NoteOf(of({0x90, 60, 0})) == MidiNote{false, 0, 60, 0});
	CHECK(PedalOf(of({0xB1, 64, 127})) == MidiPedal{MidiPedalKind::Sustain, 1, 127});
	CHECK(PedalOf(of({0xB0, 66, 1})) == MidiPedal{MidiPedalKind::Sostenuto, 0, 1});
	CHECK(PedalOf(of({0xB0, 67, 0})) == MidiPedal{MidiPedalKind::Soft, 0, 0});
	for (const std::vector<std::uint8_t> &other : std::vector<std::vector<std::uint8_t>>{
	         {}, {0xFE}, {0x90, 60}, {0xB0, 7, 100}, {0xE0, 0, 64}, {0xF0, 0x90, 0xF7}})
	{
		CHECK_FALSE(PedalOf(of(other)));
		CHECK_FALSE(NoteOf(of(other)));
	}
}


TEST_CASE("MIDI: what is fed is taken once, whole and in order, and is all there is")
{
	MidiInput midi;
	std::vector<MidiMessage> performance;
	for (std::uint8_t key = 0; key < 100; ++key)
		performance.push_back(
		    {.at = Clock::time_point{key * 10ms}, .port = 7, .bytes = {0x90, key, 64}});
	for (const MidiMessage &message : performance)
		midi.Feed(message);
	CHECK(midi.Take() == performance);
	CHECK(midi.Take().empty());
	CHECK_FALSE(midi.Connected(0));
}


TEST_CASE("MIDI: each message of an instrument comes as its bytes")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("piano");
	const Instrument piano{name};
	MidiInput midi;
	const std::vector<std::string> ports = midi.Ports();
	CHECK(std::ranges::count(ports, name + " MIDI 1") == 1);
	const std::uint32_t port = midi.Open(name + " MIDI 1");
	CHECK(midi.Open(name + " MIDI 1") == port);
	CHECK(midi.Connected(port));

	piano.Note(true, 60, 90);
	piano.Control(SNDRV_SEQ_EVENT_CONTROLLER, 64, 127);
	piano.Control(SNDRV_SEQ_EVENT_PITCHBEND, 0, 0);
	piano.Control(SNDRV_SEQ_EVENT_PITCHBEND, 0, -8192);
	piano.Control(SNDRV_SEQ_EVENT_PGMCHANGE, 0, 5);
	piano.Control(SNDRV_SEQ_EVENT_SONGPOS, 0, 300);
	piano.Control(SNDRV_SEQ_EVENT_SENSING, 0, 0);

	// One in pieces, with another message between, as a clock's may be.
	std::vector<std::uint8_t> first(256, 1);
	first.front() = 0xF0;
	piano.Exclusive(first);
	piano.Control(SNDRV_SEQ_EVENT_CLOCK, 0, 0);
	piano.Exclusive({2, 3, 0xF7});
	piano.Note(false, 60, 30);

	std::vector<std::uint8_t> exclusive = first;
	exclusive.insert(exclusive.end(), {2, 3, 0xF7});
	const std::vector<std::vector<std::uint8_t>> sent{
	    {0x90, 60, 90}, {0xB2, 64, 127}, {0xE2, 0, 64}, {0xE2, 0, 0}, {0xC2, 5},
	    {0xF2, 44, 2},  {0xFE},          {0xF8},        exclusive,    {0x80, 60, 30}};
	const std::vector<MidiMessage> came = TakeAll(midi, sent.size());
	REQUIRE(came.size() == sent.size());
	for (std::size_t index = 0; index < sent.size(); ++index)
	{
		CAPTURE(index);
		CHECK(came[index].bytes == sent[index]);
		CHECK(came[index].port == port);
	}
}


TEST_CASE("MIDI: a message's time is the kernel's as it came, however late it is read")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("late");
	Instrument drums{name};
	drums.HearItself();
	std::atomic<bool> held{true};
	std::atomic<std::size_t> count{0};
	std::vector<MidiMessage> came;

	// Whoever reads them is held up at the first until all of them have come.
	MidiSequencer sequencer{[&](MidiMessage message)
	                        {
		                        static_cast<void>(Within([&] { return !held; }));
		                        came.push_back(std::move(message));
		                        ++count;
	                        }};
	sequencer.Listen(name + " MIDI 1", 0);
	constexpr std::size_t kTicks = 30;
	constexpr Clock::duration kApart = 10ms;
	const Clock::time_point start = Clock::now() + 100ms;
	for (std::size_t tick = 0; tick < kTicks; ++tick)
		drums.Later(SNDRV_SEQ_EVENT_CLOCK, start + tick * kApart);
	const std::vector<MidiMessage> stamped = HearAll(drums, kTicks);
	held = false;
	REQUIRE(stamped.size() == kTicks);
	REQUIRE(Within([&] { return count == kTicks; }));

	// Nearer to its own time than to the next one's.
	for (std::size_t tick = 0; tick < kTicks; ++tick)
	{
		CAPTURE(tick);
		CHECK(std::chrono::abs(came[tick].at - stamped[tick].at) < kApart / 2);
	}
}


TEST_CASE("MIDI: none is lost while nobody takes them, and their times never go back")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("rush");
	const Instrument piano{name};
	MidiInput midi;
	midi.Open(name + " MIDI 1");
	constexpr int kCount = 5000;
	std::vector<Clock::time_point> sent;
	for (int index = 0; index < kCount; ++index)
	{
		// Far faster than a cable's 1000 a second, a burst at a time, and more in all than the kernel
		// holds for a thread that is kept waiting.
		constexpr int kBurst = 100;
		if (index % kBurst == 0)
			REQUIRE(Within([&] { return piano.Room() > kBurst; }));
		sent.push_back(Clock::now());
		piano.Note(index % 2 == 0, index % 128, index / 128 % 127 + 1);
	}
	const std::vector<MidiMessage> came = TakeAll(midi, kCount);
	REQUIRE(came.size() == kCount);
	std::vector<double> late;
	for (std::size_t index = 0; index < came.size(); ++index)
	{
		REQUIRE(came[index].bytes[1] == index % 128);
		REQUIRE(came[index].bytes[2] == index / 128 % 127 + 1);
		if (index > 0)
			REQUIRE(came[index].at >= came[index - 1].at);
		late.push_back(std::chrono::duration<double, std::micro>{came[index].at - sent[index]}.count());
	}
	std::ranges::sort(late);
	MESSAGE(
	    "stamped after it was sent, us: least " << late.front() << ", median " << late[kCount / 2]
	                                            << ", 99 % " << late[kCount * 99 / 100] << ", most "
	                                            << late.back());
}


TEST_CASE("MIDI: a port is waited for, and heard again each time it is plugged back in")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("cable");
	const Test::LogCapture log{"midi"};
	MidiInput midi;
	const std::uint32_t port = midi.Open(name + " MIDI 1");
	CHECK_FALSE(midi.Connected(port));
	CHECK(log.Contains("No MIDI port '" + name));
	for (int time = 0; time < 3; ++time)
	{
		CAPTURE(time);
		std::optional<Instrument> piano{std::in_place, name};
		REQUIRE(Within([&] { return midi.Connected(port); }));
		piano->Note(true, 60 + time, 64);
		const std::vector<MidiMessage> came = TakeAll(midi, 1);
		REQUIRE(came.size() == 1);
		CHECK(NoteOf(came.front()) == MidiNote{true, 0, static_cast<std::uint8_t>(60 + time), 64});
		CHECK(came.front().port == port);
		piano.reset();
		CHECK(Within([&] { return !midi.Connected(port); }));
	}
}


TEST_CASE("MIDI: two instruments of one name are both heard, and the one that is left is heard still")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("pair");
	std::optional<Instrument> left{std::in_place, name};
	const Instrument right{name};
	MidiInput midi;
	const std::uint32_t port = midi.Open(name + " MIDI 1");
	left->Note(true, 40, 64);
	right.Note(true, 80, 64);
	CHECK(TakeAll(midi, 2).size() == 2);
	left.reset();
	CHECK(midi.Connected(port));
	right.Note(false, 80, 64);
	CHECK(TakeAll(midi, 1).size() == 1);
}


TEST_CASE("MIDI: a clock that comes by a port is followed")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("drums");
	Instrument drums{name};
	drums.HearItself();
	MidiInput midi;
	MidiFollower follower{midi, name + " MIDI 1"};
	constexpr int kTicks = 48;
	const Clock::time_point start = Clock::now() + 100ms;
	drums.Later(SNDRV_SEQ_EVENT_START, start - 1ms);
	for (int tick = 0; tick < kTicks; ++tick)
		drums.Later(SNDRV_SEQ_EVENT_CLOCK, start + tick * 10ms);

	// As one follows it that is told of each by the kernel's own times.
	MidiFollower told{0};
	for (const MidiMessage &message : HearAll(drums, kTicks + 1))
		told.Hear(message);
	const std::vector<MidiMessage> came = TakeAll(midi, kTicks + 1);
	REQUIRE(came.size() == kTicks + 1);
	for (const MidiMessage &message : came)
		follower.Hear(message);
	CHECK(follower.Runs());
	REQUIRE(told.Tempo() > 0.0);
	CHECK(follower.Tempo() == doctest::Approx(told.Tempo()).epsilon(0.01));
	const Clock::time_point last = came.back().at;
	CHECK(std::abs(follower.Music().PlaceAt(last).value() - told.Music().PlaceAt(last).value()) < 0.02);
}
