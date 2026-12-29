#include <jettison/input/MidiFollower.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>

#include <jettison/core/Log.h>
#include <jettison/input/Midi.h>

#include "MidiClaim.h"

namespace Jettison::Input
{
namespace
{
constexpr Core::Category kMidi{"midi"};

constexpr std::uint8_t kSongPosition = 0xF2;
constexpr std::uint8_t kTick = 0xF8;
constexpr std::uint8_t kStart = 0xFA;
constexpr std::uint8_t kContinue = 0xFB;
constexpr std::uint8_t kStop = 0xFC;
constexpr std::size_t kSongPositionBytes = 3;
constexpr int kDataBits = 7;

constexpr double kTicksPerCrotchet = 24.0;
constexpr int kTicksPerSongPosition = 6;
constexpr double kSecondsPerMinute = 60.0;

// With no tick for so many seconds the clock is gone: a tempo below 5 a minute is none.
constexpr double kSilence = 0.5;

// Shorter than this between two ticks, in seconds, is no tempo: 2500 a minute.
constexpr double kShortest = 0.001;

// How many ticks the line is of at the most, two crotchets: more is steadier, and later to follow a
// tempo that is drawn out.
constexpr int kMostTicks = 48;

// Of so many, half a crotchet, the line is good enough to doubt a tick by.
constexpr int kSettled = 12;

// The least a tick is taken to be out by, in seconds: half of USB's millisecond.
constexpr double kLeastNoise = 0.0005;
constexpr int kNoiseTicks = 16;

// The mean difference of two values with a normal spread of 1, 2 / sqrt(pi).
constexpr double kMeanDifference = 1.128;

// In spreads of the noise: a tick further out than kFar is left out of the line until it is explained.
// What ticks are out by beyond one spread is summed (Page's test), each for no more than kMostOut, and
// at kSure it is no noise. The two make it three ticks at the least.
constexpr double kFar = 5.0;
constexpr double kMostOut = 3.3;
constexpr double kSure = 6.0;

// A doubt not borne out in so many ticks is none.
constexpr std::size_t kLongestDoubt = 32;

// The fewest ticks a tempo or a loss is read from.
constexpr std::size_t kFewest = 2;

// The ticks, a semiquaver, in which the music is brought to where the clock has it.
constexpr double kJoin = 6.0;


double Seconds(MidiFollower::Clock::time_point time)
{
	return std::chrono::duration<double>{time.time_since_epoch()}.count();
}


double Held(double interval)
{
	return std::clamp(interval, kShortest, kSilence);
}


double Square(double value)
{
	return value * value;
}
} // namespace


MidiFollower::MidiFollower(MidiInput &midi, std::string_view port, WhenLost whenLost)
    : m_pClaim{std::make_shared<const MidiClaim>(port, MidiClock::Followed)}, m_port{midi.Open(port)},
      m_whenLost{whenLost}
{
}


MidiFollower::MidiFollower(std::uint32_t port, WhenLost whenLost) : m_port{port}, m_whenLost{whenLost}
{
}


void MidiFollower::Hear(const MidiMessage &message)
{
	if (message.port != m_port || message.bytes.empty())
		return;
	switch (message.bytes.front())
	{
		case kTick: Tick(message.at); break;
		case kStart: m_count = -1; [[fallthrough]];
		case kContinue:
			m_told = true;
			m_runs = true;
			break;
		case kStop:
			if (m_runs)
				Stand(message.at);
			break;
		case kSongPosition:
			if (message.bytes.size() != kSongPositionBytes)
				break;
			m_count = (message.bytes[1] | message.bytes[2] << kDataBits) * kTicksPerSongPosition - 1;
			if (m_runs)
				m_told = true;
			else
				Stand(message.at);
			break;
		default: break;
	}
}


void MidiFollower::Update(Clock::time_point now)
{
	if (m_ticks == 0 || m_silent || Seconds(now) - m_heard <= kSilence)
		return;
	m_silent = true;
	if (!m_runs)
		return;
	if (m_whenLost == WhenLost::Stop)
		Stand(now);
	Core::Log(
	    Core::Severity::Warning, kMidi,
	    "The MIDI clock that is followed is heard no more: the music {}",
	    m_whenLost == WhenLost::Stop ? "stops" : "goes on at its last tempo");
}


bool MidiFollower::Locked() const
{
	return m_ticks >= kSettled && !m_silent;
}


double MidiFollower::Tempo() const
{
	return m_ticks > 1 ? kSecondsPerMinute / (kTicksPerCrotchet * m_interval) : 0.0;
}


void MidiFollower::Tick(Clock::time_point at)
{
	const double time = Seconds(at);
	if (m_ticks > 0 && time - m_heard > kSilence)
	{
		// As many have gone by as the tempo makes it, and the line goes on from this one.
		if (m_runs && !m_told && m_ticks > 1)
			m_count += std::llround((time - m_line) / m_interval) - 1;
		if (m_ticks > 1)
			Rephase(time);
		else
			m_ticks = 0;
	}
	else if (m_told && m_ticks > 1 && std::abs(time - m_line - m_interval) > kFar * Noise())
		Rephase(time); // The other's clock began anew as it was started.
	m_heard = time;
	m_silent = false;
	if (m_ticks > 1)
		Follow(time);
	else
	{
		if (m_ticks == 1)
			m_interval = Held(time - m_line);
		m_line = time;
		++m_ticks;
		Trust();
	}
	if (m_runs)
		Lead(at, time);
}


// The least squares line through the ticks, one tick after another: with these two gains it is that of
// all there have been, and from kMostTicks on, when they stay as they are, a phase-locked loop of
// second order.
void MidiFollower::Follow(double time)
{
	m_line += m_interval;
	const double out = time - m_line;
	const double noise = Noise();
	const bool settled = m_ticks >= kSettled;
	if (!settled || std::abs(out) <= kFar * noise)
	{
		// By how it goes from one tick to the next, which a tempo that changes hardly moves.
		m_noise += (std::abs(out - m_out) / kMeanDifference - m_noise) / std::min(m_ticks, kNoiseTicks);
		m_out = out;
		const double ticks = m_ticks;
		const double divisor = (ticks + 1.0) * (ticks + 2.0);
		m_line += out * 2.0 * (2.0 * ticks + 1.0) / divisor;
		m_interval = Held(m_interval + out * 6.0 / divisor);
		m_ticks = std::min(m_ticks + 1, kMostTicks);
	}
	if (!settled)
		return Trust();

	m_since.push_back(time);
	const double counted = std::clamp(out, -kMostOut * noise, kMostOut * noise);
	m_late = std::max(0.0, m_late + counted - noise);
	m_early = std::max(0.0, m_early - counted - noise);
	if (std::max(m_late, m_early) >= kSure * noise)
		Explain();
	else if (std::max(m_late, m_early) == 0.0 || m_since.size() >= kLongestDoubt)
		Trust();
}


// The ticks since the line was last sure are off it for one of two reasons: some were lost, and the
// rest are late by whole ticks, or the tempo has changed, and each is later than the one before.
// Whichever fits them better, from whichever tick on it does.
void MidiFollower::Explain()
{
	std::vector<double> outs = m_since;
	for (std::size_t tick = 0; tick < outs.size(); ++tick)
		outs[tick] -= m_sureLine + static_cast<double>(tick + 1) * m_sureInterval;

	double least = std::numeric_limits<double>::infinity();
	double lost = 0.0;
	double slower = 0.0;
	std::size_t of = kFewest;
	double before = 0.0;
	for (std::size_t first = 0; first + kFewest <= outs.size(); ++first)
	{
		const std::span<const double> after = std::span{outs}.subspan(first);
		double sum = 0.0;
		double weighted = 0.0;
		double weights = 0.0;
		for (std::size_t tick = 0; tick < after.size(); ++tick)
		{
			const auto weight = static_cast<double>(tick + 1);
			sum += after[tick];
			weighted += weight * after[tick];
			weights += Square(weight);
		}
		const double ticksLost = std::round(sum / static_cast<double>(after.size()) / m_sureInterval);
		const double eachSlower = weighted / weights;
		double errorLost = before;
		double errorSlower = before;
		for (std::size_t tick = 0; tick < after.size(); ++tick)
		{
			errorLost += Square(after[tick] - ticksLost * m_sureInterval);
			errorSlower += Square(after[tick] - static_cast<double>(tick + 1) * eachSlower);
		}
		if (errorSlower < least)
		{
			least = errorSlower;
			lost = 0.0;
			slower = eachSlower;
			of = after.size();
		}
		if (ticksLost != 0.0 && errorLost < least)
		{
			least = errorLost;
			lost = ticksLost;
		}
		before += Square(outs[first]);
	}

	m_line = m_sureLine + static_cast<double>(outs.size()) * m_sureInterval;
	m_interval = m_sureInterval;
	if (lost != 0.0)
	{
		m_line += lost * m_interval;
		if (m_runs)
			m_count += std::llround(lost);
	}
	else
	{
		// A line that turns about a point it is sure of is as good as one of twice as many ticks.
		m_line += static_cast<double>(of) * slower;
		m_interval = Held(m_interval + slower);
		m_ticks = std::min(m_ticks, 2 * static_cast<int>(of));
	}
	Trust();
}


// Has the tick that came at that time be just when it should have, at the tempo there was.
void MidiFollower::Rephase(double time)
{
	m_line = time - m_interval;
	m_ticks = std::min(m_ticks, kSettled);
	Trust();
}


void MidiFollower::Trust()
{
	m_sureLine = m_line;
	m_sureInterval = m_interval;
	m_since.clear();
	m_late = 0.0;
	m_early = 0.0;
}


void MidiFollower::Lead(Clock::time_point at, double time)
{
	++m_count;
	if (m_ticks < 2)
	{
		// No tempo yet: it stands where it begins until the next, which is still to be jumped to.
		m_music.Set(at, static_cast<double>(m_count) / kTicksPerCrotchet, 0.0);
		return;
	}
	const double place =
	    (static_cast<double>(m_count) + (time - m_line) / m_interval) / kTicksPerCrotchet;
	const double tempo = Tempo();
	const std::optional<double> is = m_music.PlaceAt(at);
	if (m_told || !is)
	{
		m_told = false;
		m_music.Set(at, place, tempo);
		return;
	}
	const double join = kJoin * m_interval;
	m_music.SetTempo(at, std::max(0.0, tempo + (place - *is) / join * kSecondsPerMinute));
	m_music.SetTempo(
	    at + std::chrono::round<Clock::duration>(std::chrono::duration<double>{join}), tempo);
}


void MidiFollower::Stand(Clock::time_point at)
{
	m_runs = false;
	m_told = false;
	m_music.Set(at, static_cast<double>(m_count + 1) / kTicksPerCrotchet, 0.0);
}


double MidiFollower::Noise() const
{
	return std::max(kLeastNoise, m_noise);
}
} // namespace Jettison::Input
