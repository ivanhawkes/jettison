#include <jettison/time/MusicClock.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <ranges>
#include <stdexcept>

namespace Jettison::Time
{
namespace
{
constexpr double kSecondsPerMinute = 60.0;
} // namespace


void MusicClock::Set(Clock::time_point from, double place, double tempo)
{
	if (!std::isfinite(place) || !std::isfinite(tempo) || tempo < 0.0)
		throw std::invalid_argument{"Time: music goes from a place at a tempo of 0 or more"};
	while (!m_changes.empty() && m_changes.back().from >= from)
		m_changes.pop_back();
	m_changes.push_back({from, place, tempo});
	if (m_changes.size() > kKept)
		m_changes.pop_front();
}


void MusicClock::SetTempo(Clock::time_point from, double tempo)
{
	const std::optional<double> place = PlaceAt(from);
	if (!place)
		throw std::logic_error{"Time: the music has not begun, so it has no tempo to change"};
	Set(from, *place, tempo);
}


std::optional<double> MusicClock::PlaceAt(Clock::time_point time) const
{
	const Change *pChange = At(time);
	return pChange != nullptr ? std::optional{pChange->PlaceAt(time)} : std::nullopt;
}


double MusicClock::TempoAt(Clock::time_point time) const
{
	const Change *pChange = At(time);
	return pChange != nullptr ? pChange->tempo : 0.0;
}


std::optional<MusicClock::Clock::time_point> MusicClock::TimeOf(double place) const
{
	std::optional<Clock::time_point> until;
	for (const Change &change : m_changes | std::views::reverse)
	{
		if (place == change.place)
			return change.from;
		if (place > change.place && change.tempo > 0.0)
		{
			const std::chrono::duration<double> after{
			    (place - change.place) / change.tempo * kSecondsPerMinute};
			const Clock::time_point time = change.from + std::chrono::round<Clock::duration>(after);

			// By the places, since a time worked out for one that ends just there may be rounded past
			// it.
			if (!until || place < change.PlaceAt(*until))
				return until ? std::min(time, *until) : time;
		}
		until = change.from;
	}
	return std::nullopt;
}


std::optional<MusicClock::Clock::time_point> MusicClock::ChangeAfter(Clock::time_point time) const
{
	const auto after = std::ranges::upper_bound(m_changes, time, {}, &Change::from);
	return after != m_changes.end() ? std::optional{after->from} : std::nullopt;
}


double MusicClock::Change::PlaceAt(Clock::time_point time) const
{
	return place + std::chrono::duration<double>{time - from}.count() * tempo / kSecondsPerMinute;
}


const MusicClock::Change *MusicClock::At(Clock::time_point time) const
{
	const auto after = std::ranges::upper_bound(m_changes, time, {}, &Change::from);
	return after != m_changes.begin() ? &*std::prev(after) : nullptr;
}
} // namespace Jettison::Time
