#pragma once

#include <span>

#include <jettison/acoustics/Reverb.h>

namespace Jettison::Acoustics
{
// What share of the sound that meets a surface it takes, from 0 to 1, at the pitches a RoomSound's
// decay is said at: 125 Hz, 1 kHz and 5 kHz. As it starts, an ordinary room's on the whole, neither
// bare nor padded.
struct Absorption
{
	float low{0.15f};
	float middle{0.15f};
	float high{0.2f};

	bool operator==(const Absorption &) const = default;
};

// So many square metres of a room's inside, and what they are of. An opening takes all there is.
struct Lining
{
	double area{0.0};
	Absorption absorbs;
};

// How a room of so many cubic metres sounds by what lines it, all of its inside: its decay by Eyring's
// formula and the loss of a mild day's air, and the mean of the ways between its walls. A first value
// for a room much of a shape with a box, with its amount as a RoomSound starts.
RoomSound SoundOf(double volume, std::span<const Lining> linings);
} // namespace Jettison::Acoustics
