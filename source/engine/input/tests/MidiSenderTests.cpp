#include <jettison/input/MidiOutput.h>

#include <doctest/doctest.h>

#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <random>
#include <ranges>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <jettison/input/MidiFollower.h>
#include <jettison/platform/Crash.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/time/MusicClock.h>

#include "Fixture.h"

using namespace Jettison;
using namespace Jettison::Input;
using namespace std::chrono_literals;

// The kernel's part of what is sent, to an instrument of the suite's own and to no other.
namespace
{
using Bytes = std::vector<std::uint8_t>;


double Milliseconds(Clock::duration duration)
{
	return std::chrono::duration<double, std::milli>{duration}.count();
}


void Append(std::vector<MidiMessage> &to, std::vector<MidiMessage> from)
{
	to.insert(to.end(), std::make_move_iterator(from.begin()), std::make_move_iterator(from.end()));
}


// Updates it as a game does, for a while.
void Frames(MidiOutput &output, const Time::MusicClock &music, Clock::duration duration)
{
	for (const Clock::time_point end = Clock::now() + duration; Clock::now() < end;)
	{
		output.Update(music);
		std::this_thread::sleep_for(8ms);
	}
}


std::set<int> SoundingAfter(const std::vector<MidiMessage> &heard)
{
	std::set<int> sounding;
	for (const MidiMessage &message : heard)
	{
		if (const std::optional<MidiNote> note = NoteOf(message))
			note->on ? (void)sounding.insert(note->key) : (void)sounding.erase(note->key);
		if (const std::optional<MidiPedal> pedal = PedalOf(message))
			pedal->down > 0 ? (void)sounding.insert(-1) : (void)sounding.erase(-1);
	}
	return sounding;
}


// By how much each is out, in milliseconds, and how that is spread.
struct Out
{
	void Say(const std::string &what)
	{
		std::ranges::sort(late);
		std::ranges::sort(steps);
		const auto part = [](const std::vector<double> &of, double share)
		{ return of[static_cast<std::size_t>(share * static_cast<double>(of.size() - 1))]; };
		double mean = 0.0;
		double squares = 0.0;
		for (const double one : late)
			mean += one / static_cast<double>(late.size());
		for (const double one : late)
			squares += (one - mean) * (one - mean) / static_cast<double>(late.size());
		MESSAGE(
		    what << ": of " << late.size() << ", ms late: spread by " << std::sqrt(squares) << " about "
		         << mean << ", least " << late.front() << ", median " << part(late, 0.5) << ", 99 % "
		         << part(late, 0.99) << ", most " << late.back()
		         << "; from one to the next out by: median " << part(steps, 0.5) << ", 99 % "
		         << part(steps, 0.99) << ", most " << steps.back());
	}

	std::vector<double> late;
	std::vector<double> steps;
};


Out Against(const std::vector<MidiMessage> &ticks, const Time::MusicClock &music)
{
	Out out;
	double before = 0.0;
	for (std::size_t tick = 0; tick < ticks.size(); ++tick)
	{
		const std::optional<Clock::time_point> due = music.TimeOf(static_cast<double>(tick) / 24.0);
		REQUIRE(due);
		const double late = Milliseconds(ticks[tick].at - *due);
		out.late.push_back(late);
		if (tick > 0)
			out.steps.push_back(std::abs(late - before));
		before = late;
	}
	return out;
}


std::vector<MidiMessage> OnlyTicks(const std::vector<MidiMessage> &heard)
{
	std::vector<MidiMessage> ticks;
	std::ranges::copy_if(
	    heard, std::back_inserter(ticks),
	    [](const MidiMessage &message) { return message.bytes[0] == 0xF8; });
	return ticks;
}


// Whether gear that follows the clock it was sent stands.
bool IsStopped(const std::vector<MidiMessage> &heard)
{
	const auto last = std::ranges::find_if(
	    heard | std::views::reverse, [](const MidiMessage &message)
	    { return message.bytes[0] >= 0xFA && message.bytes[0] <= 0xFC; });
	return last == heard.rend() || last->bytes[0] == 0xFC;
}
} // namespace


TEST_CASE("MIDI sent: each message comes as its bytes, at its time")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("synth");
	const Instrument synth{name};
	MidiOutput output;
	CHECK(std::ranges::count(output.Ports(), name + " MIDI 1") == 1);
	for (const std::string &port : output.Ports())
		CHECK_FALSE(port.starts_with("Jettison:"));
	const std::uint32_t port = output.Open(name + " MIDI 1");
	CHECK(output.Connected(port));
	const std::vector<Bytes> sent{{0x93, 60, 101}, {0x83, 60, 40}, {0xA3, 60, 9}, {0xB3, 64, 127},
	                              {0xB3, 64, 0},   {0xC3, 5},      {0xD3, 77},    {0xE3, 0, 64},
	                              {0xE3, 1, 0},    {0xF1, 21},     {0xF2, 44, 2}, {0xF3, 7},
	                              {0xF6},          {0xF8},         {0xFA},        {0xFB},
	                              {0xFC},          {0xFE},         {0xFF}};
	const Clock::time_point first = Clock::now() + 50ms;
	for (std::size_t index = 0; index < sent.size(); ++index)
		output.Send({.at = first + index * 10ms, .port = port, .bytes = sent[index]});
	std::vector<MidiMessage> heard;
	CHECK(Within(
	    [&]
	    {
		    Append(heard, synth.Heard());
		    return heard.size() >= sent.size();
	    }));
	REQUIRE(heard.size() == sent.size());
	for (std::size_t index = 0; index < sent.size(); ++index)
	{
		CAPTURE(index);
		CHECK(heard[index].bytes == sent[index]);
		CHECK(Milliseconds(heard[index].at - first - index * 10ms) > -0.1);

		// A busy machine may keep an interrupt waiting.
		CHECK(Milliseconds(heard[index].at - first - index * 10ms) < 5.0);
	}
}


TEST_CASE("MIDI sent: how steady a clock is, led by the engine's and by another's that is followed")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("drums");
	const Instrument drums{name};
	{
		MidiOutput output;
		output.SendClock(output.Open(name + " MIDI 1"), true);
		Time::MusicClock music;
		music.Set(Clock::now() + 50ms, 0.0, 120.0);
		Frames(output, music, 5s);
		const std::vector<MidiMessage> ticks = OnlyTicks(drums.Heard());
		CHECK(ticks.size() > 220);
		Out out = Against(ticks, music);
		out.Say("A clock led by the engine");
		CHECK(out.late[out.late.size() / 2] < 1.0);
	}
	static_cast<void>(drums.Heard());

	// The other's ticks come as a computer sends them, 1 ms out, and are heard a frame late.
	MidiOutput output;
	output.SendClock(output.Open(name + " MIDI 1"), true);
	MidiFollower follower{7};
	Time::MusicClock real;
	const Clock::time_point start = Clock::now() + 1100ms;
	real.Set(start, 0.0, 120.0);
	std::mt19937_64 random{5};
	std::normal_distribution<double> spread{0.0, 0.001};
	std::vector<MidiMessage> given;
	for (int tick = -48; tick < 300; ++tick)
	{
		// It ticks before it starts, as most gear does.
		if (tick == 0)
			given.push_back({.at = start - 10ms, .port = 7, .bytes = {0xFA}});
		const Clock::time_point at =
		    start + std::chrono::round<Clock::duration>(
		                std::chrono::duration<double>{tick / 48.0 + spread(random)});
		given.push_back({.at = at, .port = 7, .bytes = {0xF8}});
	}
	std::size_t next = 0;
	for (Clock::time_point now = Clock::now(); now < start + 5s; now = Clock::now())
	{
		for (; next < given.size() && given[next].at <= now; ++next)
			follower.Hear(given[next]);
		output.Update(follower.Music());
		std::this_thread::sleep_for(8ms);
	}
	const std::vector<MidiMessage> heard = drums.Heard();
	const std::vector<MidiMessage> ticks = OnlyTicks(heard);
	CHECK(ticks.size() > 220);
	CHECK(std::ranges::count(heard, Bytes{0xFA}, &MidiMessage::bytes) == 1);
	CHECK(std::ranges::count(heard, Bytes{0xFC}, &MidiMessage::bytes) == 0);
	Out all = Against(ticks, real);

	// From two crotchets on the follower has the tempo.
	Out out;
	constexpr std::size_t kSettled = 48;
	double before = 0.0;
	for (std::size_t tick = kSettled; tick < ticks.size(); ++tick)
	{
		const double late =
		    Milliseconds(ticks[tick].at - *real.TimeOf(static_cast<double>(tick) / 24.0));
		out.late.push_back(late);
		if (tick > kSettled)
			out.steps.push_back(std::abs(late - before));
		before = late;
	}
	out.Say("A clock led by another's, 1 ms out, from two crotchets on");
	CHECK(out.late.back() < 8.0);
	CHECK(all.late.size() == ticks.size());
}


TEST_CASE("MIDI sent: what the kernel has is taken back, and nothing sounds once the output is gone")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("organ");
	const Instrument organ{name};
	std::vector<MidiMessage> heard;
	std::vector<MidiMessage> told;
	{
		MidiOutput output;
		output.Tell([&](const MidiMessage &message) { told.push_back(message); });
		const std::uint32_t port = output.Open(name + " MIDI 1");

		// A chord each quarter of a second, and a pedal, none of them let go.
		std::vector<MidiPartMessage> part{{0.0, {0xB0, 64, 127}}};
		for (std::uint8_t note = 0; note < 60; ++note)
			part.push_back({note / 3 * 0.5, {0x90, static_cast<std::uint8_t>(note + 30), 70}});
		output.SetPart(port, part);
		output.SendClock(port, true);
		Time::MusicClock music;
		music.Set(Clock::now(), 0.0, 120.0);
		Frames(output, music, 600ms);
		music.SetTempo(Clock::now(), 0.0);
		Frames(output, music, 100ms);
		Append(heard, organ.Heard());
		CHECK(heard.size() > 9);
		CHECK(SoundingAfter(heard).empty());
		const std::size_t stood = heard.size();
		Frames(output, music, 500ms);
		Append(heard, organ.Heard());
		CHECK(heard.size() == stood);
		music.SetTempo(Clock::now(), 120.0);
		Frames(output, music, 500ms);
		output.Send({.at = {}, .port = port, .bytes = {0x90, 100, 60}});
		output.Send({.at = Clock::now() + 1s, .port = port, .bytes = {0x90, 101, 60}});
		CHECK(Within(
		    [&]
		    {
			    Append(heard, organ.Heard());
			    return SoundingAfter(heard).contains(100);
		    }));
		CHECK(SoundingAfter(heard).size() > 3);
	}
	Append(heard, organ.Heard());
	CHECK(SoundingAfter(heard).empty());
	CHECK(IsStopped(heard));

	// Whoever asked was told of the same.
	CHECK(SoundingAfter(told).empty());
	CHECK(IsStopped(told));
	const auto struck = [](const std::vector<MidiMessage> &messages)
	{
		return std::ranges::count_if(
		    messages, [](const MidiMessage &message)
		    { return message.bytes[0] == 0x90 && message.bytes[2] != 0; });
	};
	CHECK(struck(told) == struck(heard));
	std::this_thread::sleep_for(1200ms);
	CHECK(organ.Heard().empty());
}


TEST_CASE(
    "MIDI sent: a port is waited for, begun anew each time it is plugged in, and two of a name both "
    "play")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("cable");
	const Test::LogCapture log{"midi"};
	MidiOutput output;
	const std::uint32_t port = output.Open(name + " MIDI 1");
	CHECK_FALSE(output.Connected(port));
	CHECK(log.Contains("No MIDI port '" + name));
	output.SendClock(port, true);
	Time::MusicClock music;
	music.Set(Clock::now(), 0.0, 120.0);
	for (int time = 0; time < 3; ++time)
	{
		CAPTURE(time);
		std::optional<Instrument> left{std::in_place, name};
		const Instrument right{name};
		Frames(output, music, 700ms);
		CHECK(output.Connected(port));
		for (const Instrument *pOne : std::array<const Instrument *, 2>{&*left, &right})
		{
			const std::vector<MidiMessage> heard = pOne->Heard();
			CHECK(OnlyTicks(heard).size() > 15);
			CHECK(
			    std::ranges::count_if(
			        heard, [](const MidiMessage &message)
			        { return message.bytes[0] == 0xFA || message.bytes[0] == 0xFB; }) == 1);
		}
		left.reset();
		Frames(output, music, 300ms);
		CHECK(output.Connected(port));
		CHECK(OnlyTicks(right.Heard()).size() > 8);
	}
	CHECK(Within(
	    [&]
	    {
		    output.Update(music);
		    return !output.Connected(port);
	    }));
}


TEST_CASE("MIDI sent: no note is left by a program that a signal ends, but for SIGKILL")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const Test::Scratch scratch{"midi-sender-tests"};
	for (const int signal : {SIGSEGV, SIGABRT, SIGINT, SIGTERM, SIGHUP, SIGKILL})
	{
		CAPTURE(signal);
		const std::string name = NameOf("held");
		const Instrument held{name};
		const pid_t game = fork();
		REQUIRE(game >= 0);
		if (game == 0)
		{
			for (const int number : {SIGINT, SIGTERM, SIGHUP, SIGABRT, SIGSEGV})
				std::signal(number, SIG_DFL);
			if (!Platform::InstallCrashHandler({scratch.Path("crashes"), "", {}, false}) &&
			    (signal == SIGSEGV || signal == SIGABRT))
				_exit(0);
			MidiOutput output;
			std::vector<MidiPartMessage> part{{0.0, {0xB0, 64, 127}}};
			for (std::uint8_t note = 0; note < 100; ++note)
				part.push_back({note * 0.1, {0x90, note, 70}});
			const std::uint32_t port = output.Open(name + " MIDI 1");
			output.SetPart(port, part);
			output.SendClock(port, true);
			Time::MusicClock music;
			music.Set(Clock::now(), 0.0, 120.0);
			for (;;)
				Frames(output, music, 1s);
		}
		std::vector<MidiMessage> heard;
		int status = 0;
		CHECK(Within(
		    [&]
		    {
			    Append(heard, held.Heard());
			    return SoundingAfter(heard).size() > 5 || waitpid(game, &status, WNOHANG) == game;
		    }));
		if (WIFEXITED(status) && SoundingAfter(heard).empty())
		{
			MESSAGE("not checked: the sanitiser has the signals");
			continue;
		}
		const Clock::time_point killed = Clock::now();
		kill(game, signal);
		waitpid(game, &status, 0);
		CHECK(WIFSIGNALED(status));
		CHECK(WTERMSIG(status) == signal);
		Append(heard, held.Heard());
		if (signal == SIGKILL)
		{
			// What only another process, or the instrument itself, could let go.
			CHECK(SoundingAfter(heard).size() > 5);
			CHECK_FALSE(IsStopped(heard));
			continue;
		}
		CHECK(SoundingAfter(heard).empty());
		CHECK(IsStopped(heard));
		MESSAGE(
		    "signal " << signal << ": all let go " << Milliseconds(heard.back().at - killed)
		              << " ms after it");
	}
}


TEST_CASE("MIDI sent: a piano is heard and played to at once by its one port")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("both");
	const Instrument piano{name};
	MidiInput input;
	const std::uint32_t from = input.Open(name + " MIDI 1");
	MidiOutput output;
	const std::uint32_t to = output.Open(name + " MIDI 1");
	std::vector<MidiPartMessage> part;
	for (std::uint8_t note = 0; note < 8; ++note)
	{
		part.push_back({note * 0.25, {0x90, static_cast<std::uint8_t>(note + 30), 70}});
		part.push_back({note * 0.25 + 0.2, {0x80, static_cast<std::uint8_t>(note + 30), 64}});
	}
	part.push_back({0.1, {0xB0, 64, 127}});
	part.push_back({1.9, {0xB0, 64, 0}});
	output.SetPart(to, part);
	Time::MusicClock music;
	music.Set(Clock::now(), 0.0, 120.0);
	std::vector<MidiMessage> heard;
	for (int key = 60; key < 70; ++key)
	{
		piano.Note(true, key, 90);
		Frames(output, music, 60ms);
		piano.Note(false, key, 64);
		Frames(output, music, 60ms);
		Append(heard, piano.Heard());
	}

	// Each has the other's and not its own.
	CHECK(heard.size() == part.size());
	CHECK(
	    std::ranges::all_of(
	        heard, [](const MidiMessage &message)
	        { return message.bytes[0] == 0xB0 || message.bytes[1] < 40; }));
	const std::vector<MidiMessage> played = input.Take();
	CHECK(played.size() == 20);
	CHECK(
	    std::ranges::all_of(
	        played, [&](const MidiMessage &message)
	        { return message.port == from && message.bytes[1] >= 60; }));

	// One that sends back what it is sent is heard as if that were played: there is no telling.
	piano.Note(true, 30, 70);
	std::vector<MidiMessage> back;
	CHECK(Within(
	    [&]
	    {
		    Append(back, input.Take());
		    return !back.empty();
	    }));
	CHECK(back.front().bytes == heard.front().bytes);
}


TEST_CASE("MIDI sent: there is one output at a time for the machine's ports")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	std::optional<MidiOutput> one{std::in_place};
	static_cast<void>(one->Ports());
	MidiOutput other;
	CHECK_THROWS_AS(other.Ports(), std::logic_error);
	one.reset();
	CHECK_NOTHROW(other.Ports());
}
