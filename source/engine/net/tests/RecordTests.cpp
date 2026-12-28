#include <doctest/doctest.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

#include <glm/geometric.hpp>

#include <jettison/core/Bytes.h>
#include <jettison/core/Log.h>
#include <jettison/math/Random.h>
#include <jettison/net/Course.h>
#include <jettison/net/DelayLine.h>
#include <jettison/net/Records.h>
#include <jettison/test/LogCapture.h>

#include "RecordQueue.h"
#include "Wire.h"

using namespace Jettison;
using namespace Jettison::Net;
using namespace std::chrono_literals;

namespace
{
constexpr RecordQueue::Bounds kBounds{50ms, 1200};
constexpr RecordRate kOften{0ms, 100ms, 100.0f};
constexpr RecordRate kSeldom{10s, 15s, 1.0f};
constexpr RecordRate kStill{kWhenChanged, kWhenChanged, 1.0f};


KnownThing Thing(std::uint32_t id, const RecordRate &rate, std::uint32_t revision = 0)
{
	return {static_cast<RecordId>(id), rate, revision};
}


std::vector<std::byte> Blank(std::size_t bytes)
{
	return std::vector<std::byte>(bytes);
}


// What an update told: the ids with bodies, and the ids that left, in the order sent.
struct Told
{
	std::vector<std::uint32_t> sent;
	std::vector<std::uint32_t> left;

	bool operator==(const Told &) const = default;
};


Told Read(const std::optional<std::vector<std::byte>> &update)
{
	Told told;
	if (!update)
		return told;
	const std::optional<Wire::RecordsUpdate> read = Wire::ReadRecords(*update);
	REQUIRE(read);
	for (const Record &record : read->records)
		(record.body ? told.sent : told.left).push_back(static_cast<std::uint32_t>(record.id));
	return told;
}


// A queue asked at times of the test's own, in milliseconds, each record of so many bytes.
struct Asked
{
	std::optional<std::vector<std::byte>> At(std::int64_t milliseconds, std::vector<KnownThing> known)
	{
		std::optional<std::vector<std::byte>> update =
		    queue.Next(0, Time(milliseconds), known, encode, bounds);
		if (answers && update)
			queue.Acknowledge({Wire::ReadRecords(*update)->sequence, ~std::uint64_t{0}});
		return update;
	}


	static RecordQueue::Time Time(std::int64_t milliseconds)
	{
		return RecordQueue::Time{std::chrono::hours{1}} + std::chrono::milliseconds{milliseconds};
	}


	RecordQueue queue{SessionId{1}};
	RecordQueue::Bounds bounds{kBounds};
	RecordQueue::Encode encode{[](RecordId) { return Blank(50); }};

	// Whether its client has every update at once.
	bool answers{false};
};


std::vector<std::byte> Encoded(const Motion &motion)
{
	std::vector<std::byte> body;
	for (const glm::dvec3 &vector : {motion.position, motion.velocity, motion.acceleration})
		for (int axis = 0; axis < 3; ++axis)
			Core::AppendLittleEndian(
			    body, std::bit_cast<std::uint32_t>(static_cast<float>(vector[axis])), 4);
	return body;
}


Motion Decoded(std::span<const std::byte> body)
{
	Motion motion;
	for (glm::dvec3 *pVector : {&motion.position, &motion.velocity, &motion.acceleration})
		for (int axis = 0; axis < 3; ++axis)
		{
			(*pVector)[axis] =
			    std::bit_cast<float>(static_cast<std::uint32_t>(Core::LoadLittleEndian(body, 4)));
			body = body.subspan(4);
		}
	return motion;
}


// A session's queue and its client, a line of the conditions between them each way, in milliseconds.
struct Link
{
	Link(std::int64_t latency, std::int32_t jitter, double loss)
	    : down{Channel::Unreliable, Math::Random{1, 0}, latency, jitter, loss},
	      up{Channel::Unreliable, Math::Random{1, 1}, latency, jitter, loss}
	{
	}


	// An update every kBounds.interval, and what has arrived by now each way; the records that came, by
	// update.
	std::vector<Wire::RecordsUpdate> Tick(
	    std::int64_t now, const std::function<std::vector<KnownThing>()> &known,
	    const RecordQueue::Encode &encode)
	{
		const RecordQueue::Time time = Asked::Time(now);
		if (now % kBounds.interval.count() == 0)
		{
			std::vector<KnownThing> things = known();
			std::optional<std::vector<std::byte>> update =
			    queue.Next(static_cast<std::uint64_t>(now), time, things, encode, kBounds);
			if (update)
			{
				longest = std::max(longest, Wire::kKindBytes + update->size());
				down.Send(now, std::move(*update));
			}
		}
		for (const Wire::Receipt &arrived : up.Receive(now))
			queue.Acknowledge(arrived);
		std::vector<Wire::RecordsUpdate> updates;
		for (const std::vector<std::byte> &body : down.Receive(now))
		{
			updates.push_back(*Wire::ReadRecords(body));
			receipt.Take(updates.back().sequence);
			up.Send(now, receipt);
		}
		return updates;
	}


	RecordQueue queue{SessionId{1}};
	Wire::Receipt receipt;
	DelayLine<std::vector<std::byte>> down;
	DelayLine<Wire::Receipt> up;
	std::size_t longest{0};
};
} // namespace


TEST_CASE("a receipt tells which of the updates before the newest have come")
{
	Wire::Receipt receipt;
	for (const Wire::SnapshotSequence sequence : {1u, 2u, 4u, 66u})
		receipt.Take(sequence);
	CHECK(receipt.Has(66));
	CHECK(receipt.Has(4));
	CHECK_FALSE(receipt.Has(3));
	CHECK(receipt.Has(2));

	// Past the bits it has.
	CHECK_FALSE(receipt.Has(1));
	receipt.Take(130);
	CHECK(receipt.Has(66));
	CHECK_FALSE(receipt.Has(67));
	receipt.Take(300);
	CHECK(receipt.before == 0);

	std::vector<std::byte> body = Wire::ReceiptBody({7, 5});
	const std::optional<Wire::Receipt> read = Wire::ReadReceipt(body);
	REQUIRE(read);
	CHECK(read->newest == 7);
	CHECK(read->before == 5);
	body.push_back({});
	CHECK_FALSE(Wire::ReadReceipt(body));
	body.resize(body.size() - 2);
	CHECK_FALSE(Wire::ReadReceipt(body));
}


TEST_CASE("an update of records reads back as written, and one cut short is refused")
{
	std::vector<std::byte> update = Wire::SnapshotBody(9, 3, {});
	const std::size_t header = update.size();
	const std::vector<std::byte> body = Blank(4);
	CHECK(Wire::AppendRecord(update, RecordId{5}, body, 100));
	CHECK(Wire::AppendRecord(update, RecordId{6}, std::nullopt, 100));
	CHECK(Wire::AppendRecord(update, RecordId{7}, std::vector<std::byte>{}, 100));
	const std::size_t whole = update.size();
	CHECK_FALSE(Wire::AppendRecord(update, RecordId{8}, Blank(80), 100));
	CHECK(update.size() == whole);

	const std::optional<Wire::RecordsUpdate> read = Wire::ReadRecords(update);
	REQUIRE(read);
	CHECK(read->step == 9);
	CHECK(read->sequence == 3);
	REQUIRE(read->records.size() == 3);
	CHECK(read->records[0].id == RecordId{5});
	CHECK(read->records[0].body == body);
	CHECK_FALSE(read->records[1].body);
	CHECK(read->records[2].body == std::vector<std::byte>{});

	// Cut anywhere but between two records.
	const std::set<std::size_t> ends{header, header + 10, header + 16, whole};
	for (std::size_t bytes = 0; bytes <= whole; ++bytes)
		CHECK(Wire::ReadRecords(std::span{update}.first(bytes)).has_value() == ends.contains(bytes));
}


TEST_CASE("the late go first, then what has waited longest for its rate and weight, then the lower id")
{
	Asked asked;
	asked.bounds.budget = 14 + 3 * 56;
	const std::vector<KnownThing> known{
	    Thing(4, kSeldom), Thing(3, kSeldom), Thing(2, kSeldom), Thing(1, {1s, 2s, 1.0f}),
	    Thing(9, {1s, 2s, 5.0f})};

	// All new and so all late: the heaviest, then by id, three an update.
	CHECK(Read(asked.At(0, known)).sent == std::vector<std::uint32_t>{9, 1, 2});
	CHECK(Read(asked.At(50, known)).sent == std::vector<std::uint32_t>{3, 4});

	// Nothing due, but an update unanswered: one of no records asks for the receipt, and none once it
	// is answered.
	CHECK(asked.At(100, known).has_value());
	asked.queue.Acknowledge({3, 3});
	CHECK_FALSE(asked.At(150, known).has_value());

	// Due a moment after an update, it goes with it rather than an update late.
	CHECK(Read(asked.At(974, known)).sent.empty());
	CHECK(Read(asked.At(976, known)).sent == std::vector<std::uint32_t>{9, 1});

	// A changed one goes there and then, before the heavier that are only due.
	std::vector<KnownThing> turned = known;
	turned[0].revision = 1;
	CHECK(Read(asked.At(1976, turned)).sent == std::vector<std::uint32_t>{4, 9, 1});
	CHECK(Read(asked.At(2026, turned)).sent.empty());
}


TEST_CASE("a budget too small for everything goes by weight, and starves nothing")
{
	Asked asked;
	asked.bounds.budget = 14 + 2 * 56;
	std::vector<KnownThing> known;
	for (std::uint32_t id = 1; id <= 8; ++id)
		known.push_back(Thing(id, {0ms, 100ms, id == 1 ? 1.0f : 10.0f}));
	std::map<std::uint32_t, int> times;
	for (std::int64_t now = 0; now < 60'000; now += 50)
		for (const std::uint32_t id : Read(asked.At(now, known)).sent)
			++times[id];
	CHECK(times[2] > 5 * times[1]);
	CHECK(times[1] >= 5);
}


TEST_CASE(
    "a thing that leaves is told to have left until the client has heard, and one never sent is not")
{
	Asked asked;
	asked.bounds.budget = 14 + 56;
	CHECK(Read(asked.At(0, {Thing(1, kOften), Thing(2, kSeldom)})) == Told{{1}, {}});

	// 2 was never sent, so nothing is said of it.
	CHECK(Read(asked.At(50, {})) == Told{{}, {1}});

	// Not said again while it may yet arrive, then again once it is known lost.
	CHECK(Read(asked.At(100, {})) == Told{});
	asked.queue.Acknowledge({3, 0b10});
	CHECK(Read(asked.At(150, {})) == Told{{}, {1}});
	asked.queue.Acknowledge({4, 0b101});
	CHECK_FALSE(asked.At(200, {}).has_value());

	// One back before the client has heard it left goes again.
	CHECK(Read(asked.At(250, {Thing(3, kStill)})) == Told{{3}, {}});
	CHECK(Read(asked.At(300, {})) == Told{{}, {3}});
	CHECK(Read(asked.At(350, {Thing(3, kStill)})) == Told{{3}, {}});
	asked.queue.Acknowledge({7, 0b11});
	CHECK_FALSE(asked.At(400, {Thing(3, kStill)}).has_value());
}


TEST_CASE("the last update before a quiet is found lost, and its record sent again as it is by then")
{
	Asked asked;
	std::uint8_t state = 1;
	asked.encode = [&](RecordId) { return std::vector<std::byte>{std::byte{state}}; };
	CHECK(Read(asked.At(0, {Thing(1, kStill)})).sent.size() == 1);
	state = 2;
	CHECK(Read(asked.At(50, {Thing(1, kStill)})).sent.empty());

	// The client had the second update and not the first.
	asked.queue.Acknowledge({2, 0});
	const std::optional<std::vector<std::byte>> again = asked.At(100, {Thing(1, kStill)});
	REQUIRE(again);
	CHECK(Wire::ReadRecords(*again)->records.at(0).body == std::vector<std::byte>{std::byte{2}});

	// A receipt for what was never sent settles nothing.
	asked.queue.Acknowledge({1'000, ~std::uint64_t{0}});
	CHECK(asked.At(150, {Thing(1, kStill)}).has_value());
}


TEST_CASE(
    "a client that answers nothing is sent a thing again only as its updates pass out of a receipt")
{
	Asked asked;
	int sent = 0;
	for (std::int64_t update = 0; update < 200; ++update)
		sent += static_cast<int>(Read(asked.At(update * 50, {Thing(1, kStill)})).sent.size());
	CHECK(sent == 4);
}


TEST_CASE("an id listed twice is one thing, at the better of its rates")
{
	Asked asked{.answers = true};
	const std::vector<KnownThing> twice{Thing(1, kSeldom, 1), Thing(1, {100ms, 200ms, 5.0f}, 3)};
	CHECK(Read(asked.At(0, twice)).sent == std::vector<std::uint32_t>{1});
	CHECK(Read(asked.At(50, twice)).sent.empty());
	CHECK(Read(asked.At(100, twice)).sent == std::vector<std::uint32_t>{1});

	// Known one way alone, it goes at that way's rate, its revision's change sending it once.
	CHECK(Read(asked.At(200, {Thing(1, kSeldom, 1)})).sent == std::vector<std::uint32_t>{1});
	for (std::int64_t now = 250; now < 10'000; now += 50)
		CHECK(Read(asked.At(now, {Thing(1, kSeldom, 1)})).sent.empty());
}


TEST_CASE("an id given at once to another thing is the same thing to the client, sent when it changes")
{
	Asked asked;
	CHECK(Read(asked.At(0, {Thing(1, kSeldom, 1)})) == Told{{1}, {}});
	CHECK(Read(asked.At(50, {Thing(1, kSeldom, 2)})) == Told{{1}, {}});
}


TEST_CASE("a server held for ten minutes goes on as if it had not been, with nothing late for it")
{
	Asked asked{.answers = true};
	std::vector<KnownThing> known{Thing(500, kOften), Thing(501, kStill)};
	for (std::uint32_t id = 1; id <= 100; ++id)
		known.push_back(Thing(id, kSeldom));
	std::int64_t now = 0;
	for (; now < 1'000; now += 50)
		asked.At(now, known);
	now += 600'000;

	// The seldom come round when they would have, about 9 s on, and hold back nothing.
	std::set<std::uint32_t> sent;
	std::int64_t heard = now;
	for (const std::int64_t resumed = now; now < resumed + 12'000; now += 50)
	{
		const Told told = Read(asked.At(now, known));
		if (now < resumed + 7'000)
			CHECK(told.sent == std::vector<std::uint32_t>{500});
		if (std::ranges::find(told.sent, 500u) != told.sent.end())
			heard = now;
		CHECK(now - heard <= 100);
		sent.insert(told.sent.begin(), told.sent.end());
	}
	CHECK(sent.size() == 101);
	CHECK_FALSE(sent.contains(501));
}


TEST_CASE("a record longer than an update is logged once and holds nothing back")
{
	const Test::LogCapture log{"net"};
	Asked asked{.answers = true};
	std::size_t bytes = 1181;
	int encoded = 0;
	asked.encode = [&](RecordId id)
	{
		encoded += id == RecordId{1} ? 1 : 0;
		return Blank(id == RecordId{1} ? bytes : 50);
	};
	const std::vector<KnownThing> known{
	    Thing(1, {1s, 1s, 1'000.0f}), Thing(2, kOften), Thing(3, kSeldom)};
	CHECK(Read(asked.At(0, known)).sent == std::vector<std::uint32_t>{2, 3});
	for (std::int64_t now = 50; now < 5'000; now += 50)
		CHECK(Read(asked.At(now, known)).sent == std::vector<std::uint32_t>{2});
	CHECK(encoded == 5);
	CHECK(log.Records().size() == 1);
	CHECK(log.Contains("1181 bytes"));

	// Once it fits, to the byte, it goes.
	bytes = 1180;
	const std::optional<std::vector<std::byte>> update = asked.At(5'000, known);
	CHECK(Read(update).sent == std::vector<std::uint32_t>{1});
	CHECK(Wire::kKindBytes + update->size() == kBounds.budget);
}


TEST_CASE("a revision changed at every move is told of once, and a turn now and then is not")
{
	Core::SetLogLevel("net", Core::Severity::Debug);
	const Test::LogCapture log{"net"};
	Asked turning;
	Asked abused;
	std::vector<KnownThing> known;
	for (std::uint32_t id = 1; id <= 5; ++id)
		known.push_back(Thing(id, kSeldom));
	for (std::uint32_t update = 0; update < 400; ++update)
	{
		known[update % 5].revision += update % 20 == 0 ? 1 : 0;
		turning.At(update * 50, known);
	}
	CHECK(log.Records().empty());

	// More than fit, so that most wait for a later update than the one that found them changed.
	for (std::uint32_t id = 6; id <= 100; ++id)
		known.push_back(Thing(id, kSeldom));
	for (std::uint32_t update = 0; update < 400; ++update)
	{
		for (KnownThing &thing : known)
			++thing.revision;
		abused.At(update * 50, known);
	}
	REQUIRE(log.Records().size() == 1);
	CHECK(log.Records().front().severity == Core::Severity::Debug);
	Core::ResetLogLevel("net");
}


TEST_CASE("a thing's time out of place grows with its distance and shrinks with what it can do")
{
	// A pixel at 1440p over 60 degrees.
	constexpr double kPixel = 0.0007;
	CHECK(UnseenFor(100.0, 20.0, kPixel) == 83ms);
	CHECK(UnseenFor(1'000.0, 20.0, kPixel) == 264ms);
	CHECK(UnseenFor(50'000.0, 20.0, kPixel) == 1'870ms);
	CHECK(UnseenFor(0.0, 20.0, kPixel) == 0ms);
	CHECK(UnseenFor(50'000.0, 0.0, kPixel) == kWhenChanged);
	CHECK(UnseenFor(0.0, 0.0, kPixel) == kWhenChanged);
	CHECK(UnseenFor(1e300, 1e-300, 1.0) == kWhenChanged);
}


TEST_CASE("a course is carried on by its motion, and word of an error neither moves nor jerks it")
{
	const Motion first{
	    .position = {100.0, 0.0, 0.0},
	    .velocity = {10.0, 0.0, 0.0},
	    .acceleration = {0.0, 2.0, 0.0},
	    .spin = {0.0, 0.0, 0.1}};
	Course course{first, 5.0};
	const Motion carried = course.At(8.0);
	CHECK(glm::distance(carried.position, glm::dvec3{130.0, 9.0, 0.0}) < 1e-9);
	CHECK(glm::distance(carried.velocity, glm::dvec3{10.0, 6.0, 0.0}) < 1e-9);
	CHECK(glm::angle(carried.orientation) == doctest::Approx(0.3));

	// Ten seconds on, it is 500 m from there, going and facing another way.
	const Motion second{
	    .position = {200.0, 600.0, 0.0},
	    .velocity = {0.0, -30.0, 0.0},
	    .orientation = glm::angleAxis(2.0, glm::dvec3{0.0, 1.0, 0.0})};
	const Motion before = course.At(15.2);
	course.Take(second, 15.0, 15.2);
	const Motion after = course.At(15.2);
	CHECK(glm::distance(before.position, after.position) < 1e-9);
	CHECK(glm::distance(before.velocity, after.velocity) < 1e-9);
	CHECK(std::abs(glm::dot(before.orientation, after.orientation)) == doctest::Approx(1.0));

	// The speed told is the speed shown, all the way in.
	for (double now = 15.2; now < 20.0; now += 0.01)
	{
		const glm::dvec3 moved =
		    (course.At(now + 1e-5).position - course.At(now - 1e-5).position) / 2e-5;
		if (now > 15.21)
			CHECK(glm::distance(moved, course.At(now).velocity) < 0.01);
	}

	// Three seconds, the most an ease takes, leave a twentieth of the error, and twice that none.
	const auto off = [&](double now)
	{ return glm::distance(course.At(now).position, Course{second, 15.0}.At(now).position); };
	CHECK(off(18.2) < 0.06 * off(15.2));
	CHECK(off(21.2) < 0.5);
	CHECK(std::abs(glm::dot(course.At(25.0).orientation, second.orientation)) == doctest::Approx(1.0));
}


// The card's exit criterion (J176) with things of no game's, on a line that delays and loses the same
// every run.
TEST_CASE(
    "among a thousand things on a line with loss, each is as fresh as its class, within the budget")
{
	constexpr std::int64_t kLatency = 40;
	constexpr std::int32_t kJitter = 10;
	constexpr std::int64_t kTick = 10;
	constexpr std::uint32_t kNear = 10;
	constexpr std::uint32_t kDart = 1'001;
	constexpr std::uint32_t kMarked = 1'002;
	constexpr RecordRate kNearby{100ms, 200ms, 5.0f};
	constexpr RecordRate kTracked{50ms, 200ms, 20.0f};

	// 1 to 10 are near, to 1,000 far; 5 is lost sight of from 15 s to 20 s, and 2,000 never seen.
	std::int64_t now = 0;
	const auto known = [&]
	{
		std::vector<KnownThing> things{Thing(kDart, kOften), Thing(kMarked, kTracked)};
		for (std::uint32_t id = 1; id <= 1'000; ++id)
			if (id != 5 || now < 15'000 || now >= 20'000)
				things.push_back(Thing(id, id <= kNear ? kNearby : kSeldom));
		return things;
	};
	std::map<std::uint32_t, std::size_t> bytes;
	const auto encode = [&](RecordId id)
	{
		const auto number = static_cast<std::uint32_t>(id);
		CHECK(number != 2'000);
		CHECK((number != 5 || now < 15'000 || now >= 20'000));
		std::vector<std::byte> body = Encoded({});
		bytes[number] += body.size();
		return body;
	};

	Link link{kLatency, kJitter, 0.05};
	std::map<std::uint32_t, std::int64_t> heard;
	std::map<std::uint32_t, int> stale;
	int ticks = 0;
	for (; now < 60'000; now += kTick)
	{
		for (const Wire::RecordsUpdate &update : link.Tick(now, known, encode))
			for (const Record &record : update.records)
				if (record.body)
					heard[static_cast<std::uint32_t>(record.id)] =
					    static_cast<std::int64_t>(update.step);
				else
					heard.erase(static_cast<std::uint32_t>(record.id));
		if (now < 5'000)
			continue;
		++ticks;
		CHECK(heard.size() == (now >= 16'000 && now < 20'000 ? 1'001 : heard.size()));
		for (const auto &[id, longest] : {std::pair{kDart, 100}, {kMarked, 200}, {1u, 200}})
			stale[id] += now - heard.at(id) > longest + kLatency + kJitter + kTick ? 1 : 0;
	}
	CHECK(link.longest <= kBounds.budget);
	CHECK(heard.size() == 1'002);
	for (const auto &[id, late] : stale)
	{
		CAPTURE(id);
		CHECK(late < ticks / 100);
	}
	CHECK(bytes.at(900) * 10 < bytes.at(1));
}


TEST_CASE("a thing coming in from afar through every rate is never seen to jump")
{
	constexpr std::int64_t kTick = 10;
	constexpr double kSeconds = 1e-3;

	// What an eye makes out in a frame at 60 Hz: a pixel at 1440p over 60 degrees, a tick's share of
	// it.
	constexpr double kPixel = 0.0007;
	constexpr double kSeen = kPixel * 60.0 * kTick * kSeconds;
	constexpr double kAgility = 20.0;

	// From 50 km at 2 km/s, passing the eye at 300 m, pushed to and fro across its way every 2.5 s and
	// its game telling nobody, so its rate alone holds what is shown to what is true.
	Motion truth{.position = {50'000.0, 300.0, 0.0}, .velocity = {-2'000.0, 0.0, 0.0}};
	const auto interval = [&]
	{ return std::clamp(UnseenFor(glm::length(truth.position), kAgility, kPixel), 50ms, 10'000ms); };
	std::set<std::chrono::milliseconds> rates;
	const auto known = [&]
	{
		rates.insert(interval());
		return std::vector{Thing(1, {interval(), 2 * interval(), 1.0f})};
	};

	Link link{40, 10, 0.05};
	std::optional<Course> course;
	glm::dvec3 shownBefore{0.0};
	double worstJump = 0.0;
	double worstRaw = 0.0;
	std::optional<Course> raw;
	for (std::int64_t now = 0; now < 50'000; now += kTick)
	{
		const double seconds = static_cast<double>(now) * kSeconds;
		if (now % 2'500 == 0)
			truth.acceleration.y = (now / 2'500 + 1) % 4 < 2 ? kAgility : -kAgility;
		const glm::dvec3 carried = course ? course->At(seconds).position : glm::dvec3{0.0};
		const glm::dvec3 rawCarried = raw ? raw->At(seconds).position : glm::dvec3{0.0};
		const bool had = course.has_value();
		for (const Wire::RecordsUpdate &update :
		     link.Tick(now, known, [&](RecordId) { return Encoded(truth); }))
			for (const Record &record : update.records)
			{
				const Motion motion = Decoded(*record.body);
				const double at = static_cast<double>(update.step) * kSeconds;
				if (course)
					course->Take(motion, at, seconds);
				else
					course.emplace(motion, at);
				raw.emplace(motion, at);
			}
		const double distance = glm::length(truth.position);
		if (had)
		{
			// No jump as word comes, and between frames no more than its own motion and what no eye
			// sees.
			CHECK(glm::distance(carried, course->At(seconds).position) < 1e-6);
			worstRaw =
			    std::max(worstRaw, glm::distance(rawCarried, raw->At(seconds).position) / distance);
			const glm::dvec3 shown = course->At(seconds).position;
			const glm::dvec3 own = truth.velocity * (kTick * kSeconds);
			if (shownBefore != glm::dvec3{0.0})
				worstJump = std::max(worstJump, glm::distance(shown - shownBefore, own) / distance);
			shownBefore = shown;
		}
		truth.position +=
		    (truth.velocity + 0.5 * kTick * kSeconds * truth.acceleration) * (kTick * kSeconds);
		truth.velocity += truth.acceleration * (kTick * kSeconds);
	}
	CAPTURE(worstJump);
	CAPTURE(worstRaw);
	CHECK(worstJump < kSeen);

	// Without the easing it would be seen.
	CHECK(worstRaw > kSeen);
	CHECK(rates.size() > 20);
}


// Run from a Release tree with
//
//   build/clang-release/source/engine/net/jettison_net_tests --no-skip -tc='Records benchmark*'
//
// A server's turn: 64 sessions, each knowing 1,000 things of the classes above, listed, chosen,
// encoded, packed and sealed, less the socket.
TEST_CASE("Records benchmark: a turn for 64 sessions of 1,000 things" * doctest::skip())
{
	constexpr int kSessions = 64;
	constexpr int kTurns = 400;
	const Seal::KeyPair client;
	const Seal::KeyPair server;
	const Seal::KeyPair ephemeral;
	std::optional<Seal::Keys> keys = Seal::Keys::ForServer(server, ephemeral, client.publicKey);
	REQUIRE(keys);
	Wire::Packer packer;
	std::vector<RecordQueue> queues(kSessions, RecordQueue{SessionId{1}});
	Math::Random random{1, 0};
	std::vector<KnownThing> known;
	std::vector<double> turns;
	std::vector<double> choosing;
	std::size_t bytes = 0;
	std::size_t records = 0;
	for (int turn = 0; turn < kTurns; ++turn)
	{
		const RecordQueue::Time now = Asked::Time(turn * kBounds.interval.count());
		const auto began = std::chrono::steady_clock::now();
		std::chrono::duration<double, std::milli> chosen{};
		for (RecordQueue &queue : queues)
		{
			known.clear();
			for (std::uint32_t id = 0; id < 1'000; ++id)
			{
				const double distance = 100.0 + 100.0 * id;
				known.push_back(
				    {static_cast<RecordId>(id),
				     {std::clamp(UnseenFor(distance, 20.0, 0.005), 100ms, 10'000ms), 15s, 1.0f},
				     0});
			}
			const auto choose = std::chrono::steady_clock::now();
			const std::optional<std::vector<std::byte>> update = queue.Next(
			    static_cast<std::uint64_t>(turn), now, known,
			    [&](RecordId)
			    {
				    ++records;
				    Motion motion;
				    motion.position = {random.NextDouble(), random.NextDouble(), random.NextDouble()};
				    motion.velocity = motion.position;
				    return Encoded(motion);
			    },
			    kBounds);
			chosen += std::chrono::steady_clock::now() - choose;
			if (!update)
				continue;
			const Wire::Received packed = *packer.Pack(
			    static_cast<MessageKind>(Wire::EngineKind::Records), *update, Limits{}.maxMessageBytes);
			ENetPacket *pPacket = Wire::MakePacket(
			    *keys, Channel::Unreliable, packed.kind, packed.body, Limits{}.maxMessageBytes);
			REQUIRE(pPacket != nullptr);
			bytes += pPacket->dataLength;
			enet_packet_destroy(pPacket);
			queue.Acknowledge({static_cast<Wire::SnapshotSequence>(turn), ~std::uint64_t{0}});
		}
		turns.push_back(
		    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began)
		        .count());
		choosing.push_back(chosen.count());
	}
	const auto worst = std::ranges::max_element(turns) - turns.begin();
	const double first = turns.front();
	std::ranges::sort(turns);
	std::ranges::sort(choosing);
	std::printf(
	    "a turn of %d sessions: median %.2f ms, 99%% %.2f ms, worst %.2f ms, turn %td; the first, all "
	    "joining, %.2f ms; choosing and encoding %.2f ms; %.0f bytes and %.1f records an update\n",
	    kSessions, turns[kTurns / 2], turns[kTurns * 99 / 100], turns.back(), worst, first,
	    choosing[kTurns / 2], static_cast<double>(bytes) / (kTurns * kSessions),
	    static_cast<double>(records) / (kTurns * kSessions));
}
