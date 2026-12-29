#include <jettison/acoustics/Modes.h>

#include <algorithm>
#include <cmath>
#include <numbers>

#include <jettison/acoustics/Reverb.h>

namespace Jettison::Acoustics
{
namespace
{
// 160 dB under full scale, past which what rings on is nothing, and would in the end be numbers so
// small that a processor slows down for them.
constexpr double kGone = 1e-8;
} // namespace


void Modes::Tune(float below, std::span<const Mode> modes)
{
	*this = {};
	constexpr double kTurn = 2.0 * std::numbers::pi / kRate;
	m_pass = 1.0 - std::exp(-kTurn * double{below});
	m_count = std::min(modes.size(), kMostModes);
	for (std::size_t mode = 0; mode < m_count; ++mode)
	{
		// The poles as near the circle as has them fall by 60 dB in the time, and the zeros at either
		// end, which leave a note of the pitch as it was.
		const double keep = std::pow(10.0, -6.0 / (double{modes[mode].seconds} * kRate));
		m_keep[mode] = keep;
		m_turn[mode] = -(1.0 + keep) * std::cos(kTurn * double{modes[mode].hertz});
		m_in[mode] = 0.5 * (1.0 - keep);
		m_level[mode] = std::pow(10.0, double{modes[mode].decibels} / 20.0);
	}
}


bool Modes::Process(std::span<const float> in, std::span<float> out)
{
	double loudest = 0.0;
	for (std::size_t at = 0; at < out.size(); ++at)
	{
		const double heard = double{in[at]};
		m_passed[0] += m_pass * (heard - m_passed[0]);
		m_passed[1] += m_pass * (m_passed[0] - m_passed[1]);
		const double change = heard - m_heard[1];
		m_heard = {heard, m_heard[0]};
		std::array<double, kMostModes> rings;
		for (std::size_t mode = 0; mode < kMostModes; ++mode)
			rings[mode] =
			    m_in[mode] * change - m_turn[mode] * m_before[mode] - m_keep[mode] * m_twoBefore[mode];
		m_twoBefore = m_before;
		m_before = rings;
		double sum = m_passed[1];
		for (std::size_t mode = 0; mode < m_count; ++mode)
			sum += m_level[mode] * rings[mode];
		out[at] = static_cast<float>(sum);
		loudest = std::max({loudest, std::abs(sum), std::abs(heard)});
	}
	for (std::size_t mode = 0; mode < m_count; ++mode)
		loudest = std::max(loudest, m_level[mode] * std::abs(m_before[mode]));
	if (loudest > kGone)
		return true;
	m_passed = {};
	m_before = {};
	m_twoBefore = {};
	m_heard = {};
	std::ranges::fill(out, 0.0f);
	return false;
}
} // namespace Jettison::Acoustics
