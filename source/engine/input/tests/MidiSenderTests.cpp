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
#include <span>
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
	const Clock::time_point end = Clock::now() + duration;
	do
	{
		output.Update(music);
		std::this_thread::sleep_for(8ms);
	} while (Clock::now() < end);
}


// The same port twice, for a sender has each of a name: one says when each message came, and the other
// when the kernel was to send it.
struct Listened
{
	explicit Listened(const std::string &name) : cameTo{name}, dueTo{name, Stamp::Due}
	{
	}


	// Whether so many come, with nothing done by whoever sent them meanwhile.
	bool Hear(std::size_t count)
	{
		return Within(
		    [&]
		    {
			    Append(came, cameTo.Heard());
			    Append(due, dueTo.Heard());
			    return came.size() >= count && due.size() >= count;
		    });
	}

	Instrument cameTo;
	Instrument dueTo;
	std::vector<MidiMessage> came;
	std::vector<MidiMessage> due;
};


// How far two of the kernel's clocks may be from the steady one, by an interrupt that is late: more
// than that is another time. How late the kernel sends is the machine's, and the benchmark's to say.
constexpr double kSameTime = 1.0;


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


// Each against the nearest there is by the music.
Out Against(std::span<const MidiMessage> ticks, const Time::MusicClock &music)
{
	Out out;
	double before = 0.0;
	for (const MidiMessage &tick : ticks)
	{
		const double due = std::round(music.PlaceAt(tick.at).value() * 24.0) / 24.0;
		const double late = Milliseconds(tick.at - music.TimeOf(due).value());
		if (!out.late.empty())
			out.steps.push_back(std::abs(late - before));
		out.late.push_back(late);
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


// A system exclusive message of a size, with every data byte there is.
Bytes Dump(std::size_t size)
{
	Bytes bytes(size);
	for (std::size_t index = 0; index < size; ++index)
		bytes[index] = static_cast<std::uint8_t>((index * 7 + index / 128) & 0x7F);
	bytes.front() = 0xF0;
	bytes.back() = 0xF7;
	return bytes;
}


// The bytes of the pieces that system exclusive messages came in, one after the other.
Bytes Exclusives(const std::vector<MidiMessage> &heard)
{
	Bytes bytes;
	for (const MidiMessage &message : heard)
		if (message.bytes[0] < 0x80 || message.bytes[0] == 0xF0 || message.bytes[0] == 0xF7)
			bytes.insert(bytes.end(), message.bytes.begin(), message.bytes.end());
	return bytes;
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
	Listened synth{name};
	MidiOutput output;
	CHECK(std::ranges::count(output.Ports(), name + " MIDI 1") == 2);
	for (const std::string &port : output.Ports())
		CHECK_FALSE(port.starts_with("Jettison:"));
	const std::uint32_t port = output.Open(name + " MIDI 1");
	CHECK(output.Connected(port));
	const std::vector<Bytes> sent{{0x93, 60, 101}, {0x83, 60, 40}, {0xA3, 60, 9}, {0xB3, 64, 127},
	                              {0xB3, 64, 0},   {0xC3, 5},      {0xD3, 77},    {0xE3, 0, 64},
	                              {0xE3, 1, 0},    {0xF1, 21},     {0xF2, 44, 2}, {0xF3, 7},
	                              {0xF6},          {0xF8},         {0xFA},        {0xFB},
	                              {0xFC},          {0xFE},         {0xFF}};
	const Clock::time_point first = Clock::now() + 500ms;
	for (std::size_t index = 0; index < sent.size(); ++index)
		output.Send({.at = first + index * 10ms, .port = port, .bytes = sent[index]});
	CHECK(synth.Hear(sent.size()));
	REQUIRE(synth.came.size() == sent.size());
	REQUIRE(synth.due.size() == sent.size());
	for (std::size_t index = 0; index < sent.size(); ++index)
	{
		CAPTURE(index);
		CHECK(synth.came[index].bytes == sent[index]);
		CHECK(synth.due[index].bytes == sent[index]);
		CHECK(std::abs(Milliseconds(synth.due[index].at - first - index * 10ms)) < kSameTime);
		CHECK(Milliseconds(synth.came[index].at - synth.due[index].at) > -kSameTime);
	}
}


TEST_CASE(
    "MIDI sent: a clock is on the beat by the kernel, which goes on while the program does nothing")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("drums");
	Listened drums{name};
	MidiOutput output;
	output.SendClock(output.Open(name + " MIDI 1"), true);
	Time::MusicClock music;
	const Clock::time_point start = Clock::now() + 500ms;
	music.Set(start, 0.0, 120.0);
	Frames(output, music, 700ms);

	// It has some two seconds more.
	constexpr std::size_t kTicks = 72;
	CHECK(drums.Hear(1 + kTicks));
	REQUIRE(drums.due.size() > kTicks);
	CHECK(drums.due[0].bytes == Bytes{0xFA});
	CHECK(drums.due[0].at < start);
	for (std::size_t tick = 0; tick < kTicks; ++tick)
	{
		CAPTURE(tick);
		const MidiMessage &due = drums.due[1 + tick];
		CHECK(due.bytes == Bytes{0xF8});
		CHECK(
		    std::abs(Milliseconds(due.at - music.TimeOf(static_cast<double>(tick) / 24.0).value())) <
		    kSameTime);
		CHECK(Milliseconds(drums.came[1 + tick].at - due.at) > -kSameTime);
	}
}


// How late each comes depends on the machine and on what else it does, so that it is no suite's to
// judge. Ten minutes, by hand (docs/ui.md, "MIDI output").
TEST_CASE(
    "MIDI benchmark: how late a clock's ticks come, led by the engine's and by another's that is "
    "followed" *
    doctest::skip())
{
	constexpr std::chrono::seconds kFor{300};
	const std::string name = NameOf("drums");
	Instrument drums{name};
	const auto play = [&](const std::string &what, const Time::MusicClock &real, auto led)
	{
		MidiOutput output;
		output.SendClock(output.Open(name + " MIDI 1"), true);
		static_cast<void>(drums.Heard());
		std::vector<MidiMessage> ticks;
		for (const Clock::time_point end = Clock::now() + kFor; Clock::now() < end;)
		{
			output.Update(led());
			std::this_thread::sleep_for(16ms);
			Append(ticks, OnlyTicks(drums.Heard()));
		}

		// From two crotchets on a follower has the tempo.
		constexpr std::size_t kSettled = 48;
		REQUIRE(ticks.size() > kSettled);
		Against(std::span{ticks}.subspan(kSettled), real).Say(what);
	};
	Time::MusicClock music;
	music.Set(Clock::now() + 1s, 0.0, 120.0);
	play("A clock led by the engine", music, [&]() -> const Time::MusicClock & { return music; });

	// The other's ticks come as a computer sends them, 1 ms out, and are heard a frame late.
	MidiFollower follower{7};
	const Clock::time_point start = Clock::now() + 1s;
	music.Set(start, 0.0, 120.0);
	std::mt19937_64 random{5};
	std::normal_distribution<double> spread{0.0, 0.001};
	follower.Hear({.at = start - 10ms, .port = 7, .bytes = {0xFA}});
	int next = 0;
	const auto due = [&]
	{
		return start + std::chrono::round<Clock::duration>(
		                   std::chrono::duration<double>{next / 48.0 + spread(random)});
	};
	Clock::time_point at = due();
	play(
	    "A clock led by another's, 1 ms out", music,
	    [&]() -> const Time::MusicClock &
	    {
		    for (; at <= Clock::now(); at = due())
		    {
			    follower.Hear({.at = at, .port = 7, .bytes = {0xF8}});
			    ++next;
		    }
		    return follower.Music();
	    });
}


// The same with a dump of 256 KiB at a cable's pace on the port, which takes 84 s, and what that costs
// a frame. By hand as well.
TEST_CASE(
    "MIDI benchmark: a dump at a cable's pace there and back, and the clock that goes through it" *
    doctest::skip())
{
	constexpr std::chrono::microseconds kByte{320};
	const std::string name = NameOf("dump");
	Instrument sampler{name};
	MidiInput input;
	input.Open(name + " MIDI 1");
	MidiOutput output;
	const std::uint32_t port = output.Open(name + " MIDI 1");
	output.SendClock(port, true);
	Time::MusicClock music;
	music.Set(Clock::now() + 1s, 0.0, 120.0);
	const Bytes dump = Dump(std::size_t{256} * 1024);
	for (const bool dumps : {false, true})
	{
		bool gone = false;
		if (dumps)
			output.SendExclusive(port, dump, [&](MidiEnd, Clock::time_point) { gone = true; });

		// The ticks as they leave by a cable that has each byte wait for those before it.
		std::vector<MidiMessage> ticks;
		Clock::time_point free;
		Clock::duration most{0};
		std::vector<double> costs;
		Bytes came;
		std::vector<MidiMessage> back;
		for (const Clock::time_point end = Clock::now() + 84s;
		     dumps ? !gone || back.empty() : Clock::now() < end;)
		{
			const Clock::time_point before = Clock::now();
			output.Update(music);
			costs.push_back(Milliseconds(Clock::now() - before));
			for (MidiMessage &each : sampler.Heard())
			{
				free = std::max(free, each.at);
				most = std::max(most, free - each.at);
				if (each.bytes[0] >= 0xF8)
				{
					each.at = free;
					free += kByte;
					ticks.push_back(std::move(each));
					continue;
				}
				free += kByte * each.bytes.size();
				sampler.Exclusive(each.bytes);
				came.insert(came.end(), each.bytes.begin(), each.bytes.end());
			}
			for (MidiMessage &each : input.Take())
				back.push_back(std::move(each));
			std::this_thread::sleep_for(16ms);
		}
		std::ranges::sort(costs);
		MESSAGE(
		    "an Update takes, in ms: median "
		    << costs[costs.size() / 2] << ", 99 % " << costs[costs.size() * 99 / 100] << ", most "
		    << costs.back() << "; most on the cable at once " << Milliseconds(most) << " ms");
		std::erase_if(ticks, [&](const MidiMessage &tick) { return !music.PlaceAt(tick.at); });
		Against(ticks, music).Say(dumps ? "With a dump" : "The clock alone");
		if (!dumps)
			continue;
		CHECK(came == dump);
		REQUIRE(back.size() == 1);
		CHECK(back[0].bytes == dump);
	}
}


TEST_CASE("MIDI sent: what the kernel has is taken back, and nothing sounds once the output is gone")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("organ");
	Instrument organ{name};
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
		CHECK(Within(
		    [&]
		    {
			    output.Update(music);
			    Append(heard, organ.Heard());
			    return heard.size() > 9 && SoundingAfter(heard).empty() && IsStopped(heard);
		    }));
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
			    return SoundingAfter(heard).contains(100) && SoundingAfter(heard).size() > 3;
		    }));
	}
	CHECK(Within(
	    [&]
	    {
		    Append(heard, organ.Heard());
		    return SoundingAfter(heard).empty() && IsStopped(heard);
	    }));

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
		Instrument right{name};
		const auto play = [&](Instrument &one, std::size_t ticks)
		{
			std::vector<MidiMessage> heard;
			CHECK(Within(
			    [&]
			    {
				    output.Update(music);
				    Append(heard, one.Heard());
				    return OnlyTicks(heard).size() > ticks;
			    }));
			return heard;
		};
		for (Instrument *pOne : std::array<Instrument *, 2>{&*left, &right})
		{
			const std::vector<MidiMessage> heard = play(*pOne, 15);
			CHECK(output.Connected(port));
			CHECK(
			    std::ranges::count_if(
			        heard, [](const MidiMessage &message)
			        { return message.bytes[0] == 0xFA || message.bytes[0] == 0xFB; }) == 1);
		}
		left.reset();
		static_cast<void>(right.Heard());
		static_cast<void>(play(right, 8));
		CHECK(output.Connected(port));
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
		Instrument held{name};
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
		if (signal == SIGKILL)
		{
			Append(heard, held.Heard());

			// What only another process, or the instrument itself, could let go.
			CHECK(SoundingAfter(heard).size() > 5);
			CHECK_FALSE(IsStopped(heard));
			continue;
		}
		CHECK(Within(
		    [&]
		    {
			    Append(heard, held.Heard());
			    return SoundingAfter(heard).empty() && IsStopped(heard);
		    }));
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
	Instrument piano{name};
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
	music.Set(Clock::now() + 200ms, 0.0, 120.0);
	std::vector<MidiMessage> heard;
	for (int key = 60; key < 70; ++key)
	{
		piano.Note(true, key, 90);
		Frames(output, music, 60ms);
		piano.Note(false, key, 64);
		Frames(output, music, 60ms);
		Append(heard, piano.Heard());
	}

	std::vector<MidiMessage> played;
	CHECK(Within(
	    [&]
	    {
		    output.Update(music);
		    Append(heard, piano.Heard());
		    Append(played, input.Take());
		    return heard.size() >= part.size() && played.size() >= 20;
	    }));

	// Each has the other's and not its own.
	CHECK(heard.size() == part.size());
	CHECK(
	    std::ranges::all_of(
	        heard, [](const MidiMessage &message)
	        { return message.bytes[0] == 0xB0 || message.bytes[1] < 40; }));
	CHECK(played.size() == 20);
	CHECK(
	    std::ranges::all_of(
	        played, [&](const MidiMessage &message)
	        { return message.port == from && message.bytes[1] >= 60; }));

	// One that sends back what it is sent is heard as if that were played: there is no telling.
	piano.Note(true, 30, 70);
	std::vector<MidiMessage> back;
	REQUIRE(Within(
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


TEST_CASE("MIDI sent: 256 KiB there and back are the same to the byte, with a clock through them")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("dump");
	Instrument sampler{name};
	MidiInput input;
	input.Open(name + " MIDI 1");
	MidiOutput output;
	const std::uint32_t port = output.Open(name + " MIDI 1");
	output.SetPace(port, {.piece = 512, .every = 1ms});
	output.SendClock(port, true);
	Time::MusicClock music;
	music.Set(Clock::now(), 0.0, 120.0);
	const Bytes dump = Dump(std::size_t{256} * 1024);
	bool gone = false;
	output.SendExclusive(
	    port, dump, [&](MidiEnd how, Clock::time_point) { gone = how == MidiEnd::Gone; });
	std::vector<MidiMessage> heard;
	double slowest = 0.0;
	const bool all = Within(
	    [&]
	    {
		    const Clock::time_point before = Clock::now();
		    output.Update(music);
		    slowest = std::max(slowest, Milliseconds(Clock::now() - before));
		    for (MidiMessage &each : sampler.Heard())
		    {
			    if (each.bytes[0] != 0xF8 && each.bytes[0] < 0xF9)
				    sampler.Exclusive(each.bytes);
			    heard.push_back(std::move(each));
		    }
		    return gone;
	    });
	CHECK(all);
	Append(heard, sampler.Heard());
	CHECK(Exclusives(heard) == dump);
	std::vector<MidiMessage> back;
	CHECK(Within(
	    [&]
	    {
		    Append(back, input.Take());
		    return !back.empty();
	    }));
	REQUIRE(back.size() == 1);
	CHECK(back[0].bytes == dump);
	CHECK(OnlyTicks(heard).size() > 15);
	MESSAGE("the slowest Update, in a debug build, took " << slowest << " ms");
}


TEST_CASE("MIDI sent: a port that goes within a system exclusive message is told its end as it is back")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("pulled");
	std::optional<Instrument> sampler{std::in_place, name};
	MidiOutput output;
	const std::uint32_t port = output.Open(name + " MIDI 1");
	const Time::MusicClock music;
	std::vector<MidiEnd> ended;
	const auto tell = [&](MidiEnd how, Clock::time_point) { ended.push_back(how); };
	output.SendExclusive(port, Dump(50000), tell);
	output.SendExclusive(port, Dump(10), tell);
	Frames(output, music, 100ms);
	CHECK(Exclusives(sampler->Heard()).size() > 100);
	sampler.reset();
	CHECK(Within(
	    [&]
	    {
		    output.Update(music);
		    return !output.Connected(port);
	    }));
	CHECK(ended == std::vector{MidiEnd::Lost, MidiEnd::Lost});
	output.SendExclusive(port, Dump(10), tell);
	output.Update(music);
	CHECK(ended.size() == 3);
	sampler.emplace(name);
	CHECK(Within(
	    [&]
	    {
		    output.Update(music);
		    return output.Connected(port);
	    }));
	output.SendExclusive(port, Dump(10), tell);
	Frames(output, music, 100ms);
	Bytes expected = Dump(10);
	expected.insert(expected.begin(), 0xF7);
	CHECK(Exclusives(sampler->Heard()) == expected);
	CHECK(ended.back() == MidiEnd::Gone);

	// Stopped, the instrument is told too, and what was given ahead is not sent.
	const std::uint64_t dump = output.SendExclusive(port, Dump(50000), tell);
	Frames(output, music, 100ms);
	output.StopExclusive(dump);
	Frames(output, music, 700ms);
	const Bytes cut = Exclusives(sampler->Heard());
	CHECK(cut.size() > 100);
	CHECK(cut.size() < 800);
	CHECK(cut.back() == 0xF7);
	CHECK(ended.back() == MidiEnd::Stopped);
}


TEST_CASE("MIDI sent: a system exclusive message that is half sent ends as the program does")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const Test::Scratch scratch{"midi-sender-tests"};
	for (const int signal : {SIGSEGV, SIGTERM, 0})
	{
		CAPTURE(signal);
		const std::string name = NameOf("halved");
		Instrument sampler{name};
		const pid_t game = fork();
		REQUIRE(game >= 0);
		if (game == 0)
		{
			for (const int number : {SIGTERM, SIGSEGV})
				std::signal(number, SIG_DFL);
			if (!Platform::InstallCrashHandler({scratch.Path("crashes"), "", {}, false}) &&
			    signal == SIGSEGV)
				_exit(0);
			{
				MidiOutput output;
				output.SendExclusive(output.Open(name + " MIDI 1"), Dump(50000));
				Frames(output, {}, signal == 0 ? 200ms : 1min);
			}
			_exit(0);
		}
		std::vector<MidiMessage> heard;
		int status = 0;
		bool over = false;
		CHECK(Within(
		    [&]
		    {
			    Append(heard, sampler.Heard());
			    over = waitpid(game, &status, WNOHANG) == game;
			    return Exclusives(heard).size() > 200 || over;
		    }));
		if (heard.empty())
		{
			MESSAGE("not checked: the sanitiser has the signals");
			continue;
		}
		if (signal != 0)
			kill(game, signal);
		if (!over)
			waitpid(game, &status, 0);
		CHECK(Within(
		    [&]
		    {
			    Append(heard, sampler.Heard());
			    return Exclusives(heard).back() == 0xF7;
		    }));
		const Bytes cut = Exclusives(heard);
		CHECK(cut.size() < 10000);
		CHECK(std::ranges::count(cut, 0xF7) == 1);
	}
}
