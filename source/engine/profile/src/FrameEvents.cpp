#include <jettison/profile/FrameEvents.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace Jettison::Profile
{
namespace
{
// A line names what is worth looking into: few enough to read at a glance, each a twentieth of the
// frame or more.
constexpr std::size_t kMostNamed = 4;
constexpr double kNamedShare = 0.05;

// A kind that took less than a thousandth of the frame, or than the tenth of a millisecond a time is
// said to, is not worth a place in its line, and is said with the rest as other.
constexpr double kSaidShare = 0.001;
constexpr double kLeastSaidSeconds = 0.0001;

constexpr double kMillisecondsASecond = 1000.0;

// From here a time is said in whole milliseconds, and below it to a tenth.
constexpr double kWholeMilliseconds = 10.0;
constexpr double kTenths = 10.0;

constexpr std::size_t kDigitsAGroup = 3;

constexpr std::string_view kBetween{", "};

struct Kept
{
	std::mutex mutex;

	// Null until the first frame.
	std::thread::id frameThread;
	bool inFrame{false};
	std::chrono::steady_clock::time_point start;

	// The events of the frame under way, the first count of them, and of the one that ended last. The
	// rest are left from frames before, for the room their names have.
	std::vector<FrameEvent> events;
	std::size_t count{0};
	std::vector<FrameEvent> ended;
};


Kept &TheKept()
{
	static Kept kept;
	return kept;
}

thread_local ScopedEvent *t_pInnermost = nullptr;


double Seconds(std::chrono::steady_clock::duration duration)
{
	return std::chrono::duration<double>(duration).count();
}


std::string Milliseconds(double seconds)
{
	const double milliseconds = seconds * kMillisecondsASecond;
	if (milliseconds < kWholeMilliseconds)
		return std::format("{}", std::round(milliseconds * kTenths) / kTenths);
	std::string digits = std::format("{:.0f}", milliseconds);
	for (std::size_t at = digits.size(); at > kDigitsAGroup;)
		digits.insert(at -= kDigitsAGroup, 1, ',');
	return digits;
}


// One name's events, or one kind's.
struct Sum
{
	std::string_view kind;
	std::string_view name;
	double seconds{0.0};
	std::size_t events{0};
};


void Add(std::vector<Sum> &sums, std::string_view kind, std::string_view name, double seconds)
{
	auto found = std::ranges::find_if(
	    sums, [&](const Sum &sum) { return sum.kind == kind && sum.name == name; });
	if (found == sums.end())
		found = sums.insert(sums.end(), {kind, name});
	found->seconds += seconds;
	++found->events;
}


// The kinds of a frame's own events, or of those beside it, as the line has them. Adds what they took
// to said.
std::string DescribeKinds(const Frame &frame, bool beside, double &said)
{
	std::vector<Sum> names;
	std::vector<Sum> kinds;
	for (const FrameEvent &event : frame.events)
		if (event.beside == beside)
		{
			Add(names, event.kind, event.name, event.seconds);
			Add(kinds, event.kind, {}, event.seconds);
		}
	std::ranges::stable_sort(names, std::ranges::greater{}, &Sum::seconds);
	std::ranges::stable_sort(kinds, std::ranges::greater{}, &Sum::seconds);
	std::size_t named = 0;
	while (named < std::min(names.size(), kMostNamed) &&
	       names[named].seconds >= frame.seconds * kNamedShare)
		++named;
	names.resize(named);

	std::string text;
	for (const Sum &kind : kinds)
	{
		if (kind.seconds < std::max(frame.seconds * kSaidShare, kLeastSaidSeconds))
			break;
		said += kind.seconds;
		std::size_t unnamed = kind.events;
		std::string inside;
		for (const Sum &name : names)
			if (name.kind == kind.kind)
			{
				inside += std::format("{} {}{}", name.name, Milliseconds(name.seconds), kBetween);
				unnamed -= name.events;
			}
		if (inside.empty())
			inside = std::format("{}", unnamed);
		else if (unnamed != 0)
			inside += std::format("{} more", unnamed);
		else
			inside.resize(inside.size() - kBetween.size());
		text += std::format("{} {} ms ({}){}", kind.kind, Milliseconds(kind.seconds), inside, kBetween);
	}
	return text;
}
} // namespace


ScopedEvent::ScopedEvent(
    std::string_view kind, std::string_view name, [[maybe_unused]] const std::source_location &where)
    : m_kind{kind}, m_name{name}, m_pOuter{std::exchange(t_pInnermost, this)},
#ifdef TRACY_ENABLE
      m_zone{
          where.line(),
          where.file_name(),
          std::string_view{where.file_name()}.size(),
          where.function_name(),
          std::string_view{where.function_name()}.size(),
          name.data(),
          name.size(),
          0},
#endif
      m_start{Clock::now()}
{
}


ScopedEvent::~ScopedEvent()
{
	const Clock::duration took = Clock::now() - m_start;
	t_pInnermost = m_pOuter;
	if (m_pOuter != nullptr)
		m_pOuter->m_inner += took;

	Kept &kept = TheKept();
	const std::scoped_lock lock{kept.mutex};
	const bool beside = std::this_thread::get_id() != kept.frameThread;
	if (kept.frameThread == std::thread::id{} || (!beside && !kept.inFrame))
		return;
	if (kept.count == kept.events.size())
		kept.events.emplace_back();
	FrameEvent &event = kept.events[kept.count++];
	event.kind = m_kind;
	event.name = m_name;
	event.seconds = Seconds(took - m_inner);
	event.beside = beside;
}


void StartFrame()
{
	Kept &kept = TheKept();
	const std::scoped_lock lock{kept.mutex};
	kept.frameThread = std::this_thread::get_id();
	kept.inFrame = true;
	kept.start = std::chrono::steady_clock::now();
}


Frame EndFrame()
{
	Kept &kept = TheKept();
	const std::scoped_lock lock{kept.mutex};
	kept.inFrame = false;
	kept.events.swap(kept.ended);
	return {
	    Seconds(std::chrono::steady_clock::now() - kept.start),
	    std::span{kept.ended}.first(std::exchange(kept.count, 0))};
}


std::string Describe(const Frame &frame, double at)
{
	double said = 0.0;
	std::string text = std::format("a frame of {} ms at {:.2f} s: ", Milliseconds(frame.seconds), at) +
	                   DescribeKinds(frame, false, said);
	text += std::format("other {} ms", Milliseconds(std::max(frame.seconds - said, 0.0)));
	double besideSaid = 0.0;
	if (std::string beside = DescribeKinds(frame, true, besideSaid); !beside.empty())
	{
		beside.resize(beside.size() - kBetween.size());
		text += "; beside it, on other threads: " + beside;
	}
	return text;
}
} // namespace Jettison::Profile
