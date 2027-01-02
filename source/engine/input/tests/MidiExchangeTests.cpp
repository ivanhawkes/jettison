#include <jettison/input/MidiExchange.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <jettison/input/MidiOutput.h>
#include <jettison/time/MusicClock.h>

#include "Fixture.h"

using namespace Jettison;
using namespace Jettison::Input;
using namespace std::chrono_literals;

namespace
{
using Bytes = std::vector<std::uint8_t>;

constexpr Clock::time_point kStart{1000s};

// What an instrument is asked, and the ends and the parts of its answers.
const Bytes kAsk{0xF0, 0x7D, 0x10, 0x01, 0xF7};
const Bytes kOther{0xF0, 0x7D, 0x10, 0x02, 0xF7};
const Bytes kEnds{0xF0, 0x7D, 0xFF, 0x21, 0xF0, 0x7D, 0xFF, 0x22};
const Bytes kPart{0xF0, 0x7D, 0xFF, 0x20};
const Bytes kDone{0xF0, 0x7D, 0x00, 0x21, 0xF7};
const Bytes kRefused{0xF0, 0x7D, 0x00, 0x22, 0x05, 0xF7};


struct Told
{
	std::string who;
	MidiReply reply{MidiReply::Last};
	std::size_t which{0};
	Bytes bytes;

	bool operator==(const Told &) const = default;
};


// An exchange whose output is recorded, and whose input is fed.
struct Exchanged
{
	Exchanged()
	{
		exchange.Tell([this](const MidiMessage &message)
		              { told.push_back({"rest", MidiReply::Last, 0, message.bytes}); });
	}


	std::uint64_t Ask(const std::string &who, MidiQuestion question)
	{
		return exchange.Ask(
		    std::move(question),
		    [this, who](MidiReply reply, std::size_t which, const MidiMessage &answer)
		    { told.push_back({who, reply, which, answer.bytes}); });
	}


	void Frames(Clock::duration time)
	{
		for (const Clock::time_point end = now + time; now < end; now += 10ms)
		{
			output.Update({}, now);
			exchange.Update(now);
		}
	}


	void Feed(const Bytes &bytes)
	{
		input.Feed({.at = now, .port = 0, .bytes = bytes});
	}

	MidiInput input;
	std::vector<Bytes> sent;
	MidiOutput output{[this](const MidiMessage &message) { sent.push_back(message.bytes); }};
	MidiExchange exchange{input, output};
	std::uint32_t port{exchange.Open("nobody's: none")};
	std::vector<Told> told;
	Clock::time_point now{kStart};
};
} // namespace


TEST_CASE("MIDI asked: one question at a time is out, and its answer is its asker's alone")
{
	Exchanged it;
	it.Ask("one", {.port = it.port, .message = kAsk, .last = kEnds});
	it.Ask("two", {.port = it.port, .message = kOther, .last = kEnds});
	it.Frames(100ms);
	CHECK(it.sent == std::vector<Bytes>{kAsk});

	// What its front panel sends unasked meanwhile is no answer.
	const Bytes button{0xF0, 0x7D, 0x00, 0x14, 0x01, 0xF7};
	it.Feed(button);
	it.Feed(kRefused);
	it.Frames(100ms);
	CHECK(it.sent == std::vector<Bytes>{kAsk, kOther});
	it.Feed(kDone);
	it.Feed(kDone);
	it.Feed({0x90, 60, 64});
	it.Frames(20ms);
	CHECK(
	    it.told == std::vector<Told>{
	                   {"rest", MidiReply::Last, 0, button},
	                   {"one", MidiReply::Last, 1, kRefused},
	                   {"two", MidiReply::Last, 0, kDone},
	                   {"rest", MidiReply::Last, 0, kDone},
	                   {"rest", MidiReply::Last, 0, {0x90, 60, 64}}});
}


TEST_CASE("MIDI asked: a stream of answers goes on while they come, and ends by its own last one")
{
	Exchanged it;
	const MidiQuestion bank{
	    .port = it.port, .message = kAsk, .last = kEnds, .more = kPart, .wait = 200ms, .tries = 3};
	it.Ask("bank", bank);
	it.Frames(50ms);
	for (std::uint8_t part = 0; part < 20; ++part)
	{
		it.Feed({0xF0, 0x7D, 0x00, 0x20, part, 0xF7});
		it.Frames(100ms);
	}
	it.Feed(kDone);
	it.Frames(10ms);
	REQUIRE(it.told.size() == 21);
	CHECK(it.told[19] == Told{"bank", MidiReply::More, 2, {0xF0, 0x7D, 0x00, 0x20, 19, 0xF7}});
	CHECK(it.told[20].reply == MidiReply::Last);
	CHECK(it.sent.size() == 1);

	// One that breaks off is not asked again, for it would begin anew.
	it.told.clear();
	it.Ask("bank", bank);
	it.Frames(50ms);
	it.Feed({0xF0, 0x7D, 0x00, 0x20, 1, 0xF7});
	it.Frames(150ms);
	CHECK(it.told.size() == 1);
	it.Frames(100ms);
	REQUIRE(it.told.size() == 2);
	CHECK(it.told[1].reply == MidiReply::Nothing);
	CHECK(it.sent.size() == 2);
}


TEST_CASE("MIDI asked: what is not answered is asked again, given up, and the next has its turn")
{
	Exchanged it;
	it.Ask("none", {.port = it.port, .message = kAsk, .last = kEnds, .wait = 100ms, .tries = 3});
	const std::uint64_t stopped = it.Ask("stopped", {.port = it.port, .message = kAsk, .last = kEnds});
	it.Ask("channel", {.port = it.port, .message = {0xC0, 5}, .last = kEnds, .wait = 100ms});
	it.Frames(250ms);
	CHECK(it.sent == std::vector<Bytes>{kAsk, kAsk});
	CHECK(it.told.empty());
	it.exchange.Stop(stopped);
	it.Frames(180ms);
	CHECK(it.sent == std::vector<Bytes>{kAsk, kAsk, kAsk, {0xC0, 5}});
	REQUIRE(it.told.size() == 2);
	CHECK(it.told[0] == Told{"stopped", MidiReply::Stopped, 0, {}});
	CHECK(it.told[1] == Told{"none", MidiReply::Nothing, 0, {}});
	it.exchange.Stop(stopped);
	it.Frames(300ms);
	CHECK(it.told.size() == 3);
}


TEST_CASE("MIDI asked: what is sent has its turn among the questions, and can be stopped")
{
	Exchanged it;
	it.Ask("one", {.port = it.port, .message = kAsk, .last = kEnds});
	std::vector<MidiEnd> ended;
	const auto tell = [&](MidiEnd how, MidiOutput::Clock::time_point) { ended.push_back(how); };
	it.exchange.Send(it.port, kOther, tell);
	it.exchange.Send(it.port, {0xC0, 5}, tell);
	Bytes dump(3000, 1);
	dump.front() = 0xF0;
	dump.back() = 0xF7;
	const std::uint64_t dumped = it.exchange.Send(it.port, dump, tell);
	const std::uint64_t last = it.exchange.Send(it.port, kOther, tell);
	it.Frames(200ms);
	CHECK(it.sent == std::vector<Bytes>{{0xC0, 5}, kAsk});
	CHECK(ended == std::vector{MidiEnd::Gone});
	it.Feed(kDone);
	it.Frames(300ms);
	CHECK(it.sent == std::vector<Bytes>{{0xC0, 5}, kAsk, kOther});
	CHECK(ended == std::vector{MidiEnd::Gone, MidiEnd::Gone});
	const std::size_t gone = it.exchange.Progress(dumped)->gone;
	CHECK(gone > 300);
	CHECK(gone < 900);
	it.exchange.Stop(last);
	it.exchange.Stop(dumped);
	it.Frames(100ms);
	CHECK(ended == std::vector{MidiEnd::Gone, MidiEnd::Gone, MidiEnd::Stopped, MidiEnd::Stopped});
	CHECK_FALSE(it.exchange.Progress(dumped));
	REQUIRE(it.sent.size() == 4);
	CHECK(it.sent[3].size() < 1000);
	CHECK(it.sent[3].back() == 0xF7);
}


TEST_CASE(
    "MIDI asked: an answer as long as a bank, with a clock through it, outlasts the wait and is not "
    "silence")
{
	if (!HasSequencer())
		return;
	Instrument synth{NameOf("bank")};
	const std::string name = NameOf("bank") + " MIDI 1";
	MidiInput input;
	MidiOutput output;
	MidiExchange exchange{input, output};
	const std::uint32_t port = exchange.Open(name);
	std::size_t ticks = 0;
	exchange.Tell([&](const MidiMessage &message) { ticks += message.bytes == Bytes{0xF8} ? 1U : 0U; });
	std::vector<std::pair<MidiReply, std::size_t>> replies;
	const auto frame = [&]
	{
		output.Update({});
		exchange.Update();
	};
	REQUIRE(Within(
	    [&]
	    {
		    frame();
		    return exchange.Sends(port) && exchange.Listens(port);
	    }));

	// The bank, and then the word that there is no more.
	exchange.Ask(
	    {.port = port, .message = kAsk, .last = kEnds, .more = {0xF0, 0x7D, 0x00, 0x51}, .wait = 400ms},
	    [&](MidiReply reply, std::size_t, const MidiMessage &answer)
	    { replies.emplace_back(reply, answer.bytes.size()); });
	REQUIRE(Within(
	    [&]
	    {
		    frame();
		    return !synth.Heard().empty();
	    }));
	constexpr std::size_t kBank = 79'004;
	constexpr int kPieces = 100;
	Bytes bank(kBank, 5);
	const Bytes head{0xF0, 0x7D, 0x00, 0x51};
	std::ranges::copy(head, bank.begin());
	bank.back() = 0xF7;
	std::size_t most = 0;
	for (int piece = 0; piece < kPieces; ++piece)
	{
		const Clock::time_point next = Clock::now() + 8ms;
		const auto at = [&](int of)
		{ return bank.begin() + static_cast<std::ptrdiff_t>(kBank) * of / kPieces; };
		synth.Exclusive(Bytes(at(piece), at(piece + 1)));
		synth.Control(SNDRV_SEQ_EVENT_CLOCK, 0, 0);
		while (Clock::now() < next)
			frame();
		most = std::max(most, exchange.Coming(port));
	}
	CHECK(most > kBank / 2);
	CHECK(Within(
	    [&]
	    {
		    frame();
		    return !replies.empty();
	    }));

	// Some frames more, in which it is not taken to have been silent since the bank began.
	for (int again = 0; again < 20; ++again)
		frame();
	synth.Exclusive(kDone);
	CHECK(Within(
	    [&]
	    {
		    frame();
		    return replies.size() == 2;
	    }));
	CHECK(
	    replies == std::vector<std::pair<MidiReply, std::size_t>>{
	                   {MidiReply::More, kBank}, {MidiReply::Last, kDone.size()}});
	CHECK(ticks == kPieces);
}


TEST_CASE("MIDI asked: what is no question is refused, and a port that is left out")
{
	Exchanged it;
	const auto refused = [&](MidiQuestion question)
	{ CHECK_THROWS_AS(it.Ask("", std::move(question)), std::invalid_argument); };
	refused({.port = 7, .message = kAsk, .last = kEnds});
	refused({.port = it.port, .message = kAsk});
	refused({.port = it.port, .message = {0xF0, 1}, .last = kEnds});
	refused({.port = it.port, .message = kAsk, .last = {0x7D}});
	refused({.port = it.port, .message = kAsk, .last = {0xF0, 0x90}});
	refused({.port = it.port, .message = kAsk, .last = {0xF0, 0xF7, 1}});
	refused({.port = it.port, .message = kAsk, .last = kEnds, .wait = 0ns});
	refused({.port = it.port, .message = kAsk, .last = kEnds, .tries = 0});
	it.exchange.LeaveOut([](std::string_view name) { return name.starts_with("the game's"); });
	CHECK_THROWS_AS(it.exchange.Open("the game's: piano"), std::invalid_argument);
}


TEST_CASE("MIDI asked: an instrument at a port of the kernel's, a long answer, and a cable pulled")
{
	if (!HasSequencer())
	{
		MESSAGE("not checked: the machine has no MIDI sequencer");
		return;
	}
	const std::string name = NameOf("asked");
	std::optional<Instrument> sampler{std::in_place, name};
	MidiInput input;
	MidiOutput output;
	MidiExchange exchange{input, output};
	const std::string portName = name + " MIDI 1";
	const auto offered = exchange.Ports();
	CHECK(std::ranges::count(offered, portName) == 1);
	exchange.LeaveOut([&](std::string_view each) { return each == portName; });
	CHECK(std::ranges::count(exchange.Ports(), portName) == 0);
	exchange.LeaveOut({});
	const std::uint32_t port = exchange.Open(portName);
	CHECK(exchange.Listens(port));
	CHECK(exchange.Sends(port));
	const auto frame = [&]
	{
		output.Update({});
		exchange.Update();
	};
	std::vector<std::pair<MidiReply, std::size_t>> replies;
	const auto ask = [&]
	{
		exchange.Ask(
		    {.port = port, .message = kAsk, .last = kEnds, .wait = 100ms},
		    [&](MidiReply reply, std::size_t, const MidiMessage &answer)
		    { replies.emplace_back(reply, answer.bytes.size()); });
	};
	ask();
	CHECK(Within(
	    [&]
	    {
		    frame();
		    return !sampler->Heard().empty();
	    }));

	// Longer on its way than it may be silent for, and how much has come is known.
	sampler->Exclusive({0xF0, 0x7D, 0x00, 0x21});
	for (int piece = 0; piece < 20; ++piece)
	{
		const Clock::time_point next = Clock::now() + 10ms;
		sampler->Exclusive(Bytes(100, 5));
		while (Clock::now() < next)
			frame();
	}
	CHECK(exchange.Coming(port) > 1000);
	CHECK(replies.empty());
	sampler->Exclusive({0xF7});
	CHECK(Within(
	    [&]
	    {
		    frame();
		    return !replies.empty();
	    }));
	CHECK(replies.back() == std::pair{MidiReply::Last, std::size_t{2005}});
	CHECK(exchange.Coming(port) == 0);

	// Pulled half way through an answer.
	ask();
	CHECK(Within(
	    [&]
	    {
		    frame();
		    return !sampler->Heard().empty();
	    }));
	sampler->Exclusive({0xF0, 0x7D, 0x00, 0x21});
	sampler.reset();
	CHECK(Within(
	    [&]
	    {
		    frame();
		    return replies.size() == 2;
	    }));
	CHECK(replies.back().first == MidiReply::Lost);
	CHECK_FALSE(exchange.Sends(port));
	ask();
	frame();
	CHECK(replies.size() == 3);
	CHECK(replies.back().first == MidiReply::Lost);
}
