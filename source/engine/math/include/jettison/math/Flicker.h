#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

#include <jettison/math/Easing.h>

namespace Jettison::Math
{
enum class FlickerKind : std::uint8_t
{
	// A fluorescent tube that strikes, sputters and goes out, a number of times, and then catches and
	// holds. Dark until its start.
	Tube,

	// A flame's unrest, never out.
	Flame,

	// A bad contact: good for seconds, then dropping out a few times in a row.
	Fault,
};

// How a lamp misbehaves: all of it comes of these and a time, so it is the same in every run, at any
// frame rate and from wherever a run is looked at.
struct Flicker
{
	FlickerKind kind{FlickerKind::Tube};
	std::uint64_t seed{0};

	// The time in seconds it is counted from: a tube's first strike.
	double start{0.0};

	// How many times a tube goes out again before it holds, from 0 to kMostStrikes.
	int strikes{2};
};

// Past any scene: a minute of a tube failing.
inline constexpr int kMostStrikes = 100;

// The brightest a tube flashes at while it is failing, as a share of what it holds at.
inline constexpr float kTubeFlash = 0.75f;

// How bright it is at a time in seconds, from 0 to 1.
float EvaluateFlicker(const Flicker &flicker, double time);

// A moment its electricity arcs, which is heard and throws sparks: a strike, or the smaller crackle as
// a tube's flash or a bad contact drops.
struct FlickerArc
{
	double time{0.0};
	bool strike{false};
};

// Those after one time and up to another, in order. A flame has none.
std::vector<FlickerArc> ArcsBetween(const Flicker &flicker, double after, double until);

// How often a second a light may turn from brightening to darkening or back where flashing is held
// down: twice for each of three flashes, the most a second that WCAG 2.2 holds safe (2.3.1).
inline constexpr double kCalmTurns = 6.0;

// A value that moves with time as it is shown where flashing is held down: what it is at moments a
// sixth of a second apart, eased from one to the next. All that is calmed by one clock turns at the
// same moments, so neither does their sum flash more often.
// Their product can, twice as often: ease once what factors make together, not each of them.
template <typename Function> auto Calmed(double time, Function valueAt)
{
	const double turn = time * kCalmTurns;
	const double last = std::floor(turn);
	const auto before = valueAt(last / kCalmTurns);
	const auto after = valueAt((last + 1.0) / kCalmTurns);
	return before + (after - before) * Ease(Easing::InOutQuad, static_cast<float>(turn - last));
}
} // namespace Jettison::Math
