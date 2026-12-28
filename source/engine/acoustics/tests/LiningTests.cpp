#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <numbers>

#include <jettison/acoustics/Air.h>
#include <jettison/acoustics/Linings.h>

using namespace Jettison;
using Acoustics::Absorption;
using Acoustics::Lining;
using Acoustics::RoomSound;

TEST_CASE("Linings: a room rings by its size and what it is lined with, as Sabine and Eyring have it")
{
	// 10 by 8 by 3 m, of one thing that takes 5 % of the middle, 10 % of the lows and 20 % of the
	// highs.
	constexpr double kVolume = 240.0;
	constexpr double kArea = 268.0;
	constexpr Absorption kThing{0.1f, 0.05f, 0.2f};
	const RoomSound room = Acoustics::SoundOf(kVolume, std::array{Lining{kArea, kThing}});

	// Eyring's formula as it is printed, in metric units at 20 degrees, with the air's loss.
	const auto eyring = [&](double taken, double hertz)
	{
		const double air =
		    4.0 * kVolume * Acoustics::AirLoss({}, hertz) / (10.0 * std::log10(std::numbers::e));
		return 0.161 * kVolume / (-kArea * std::log(1.0 - taken) + air);
	};
	CHECK(room.seconds == doctest::Approx(eyring(0.05, 1000.0)).epsilon(0.002));
	CHECK(room.seconds * room.low == doctest::Approx(eyring(0.1, 125.0)).epsilon(0.002));
	CHECK(room.seconds * room.bright == doctest::Approx(eyring(0.2, 5000.0)).epsilon(0.002));
	CHECK(room.across == doctest::Approx(4.0 * kVolume / kArea));
	CHECK(room.amount == RoomSound{}.amount);

	// Two linings are what they come to by their areas, in either order.
	const Lining bare{200.0, {0.1f, 0.05f, 0.1f}};
	const Lining soft{68.0, {0.1f, 0.05f, 0.4f}};
	const RoomSound one = Acoustics::SoundOf(kVolume, std::array{bare, soft});
	const RoomSound other = Acoustics::SoundOf(kVolume, std::array{soft, bare});
	CHECK(one.seconds == doctest::Approx(room.seconds));
	CHECK(one.bright > room.bright);
	CHECK(one.bright == doctest::Approx(other.bright));
}


TEST_CASE("Linings: a room of nothing but openings, and one that takes nothing, are still numbers")
{
	const RoomSound open = Acoustics::SoundOf(100.0, std::array{Lining{130.0, {1.0f, 1.0f, 1.0f}}});
	CHECK(open.seconds > 0.0f);
	CHECK(open.seconds < 0.05f);
	CHECK(std::isfinite(open.bright));

	// The air alone takes it, the highs long before the lows.
	const RoomSound hard = Acoustics::SoundOf(100.0, std::array{Lining{130.0, {0.0f, 0.0f, 0.0f}}});
	CHECK(std::isfinite(hard.seconds));
	CHECK(hard.seconds > 30.0f);
	CHECK(hard.bright < 0.2f);
	CHECK(hard.low > 5.0f);
}


TEST_CASE("Linings: the ground sample's tunnel, by its own outline, is what was set by hand")
{
	// 30.3 square metres across and 52 m long, 15.8 m of concrete round 6 m of road, open at its ends.
	const RoomSound tunnel = Acoustics::SoundOf(
	    30.3 * 52.0,
	    std::array{
	        Lining{15.8 * 52.0, {0.02f, 0.04f, 0.08f}}, Lining{6.0 * 52.0, {0.04f, 0.05f, 0.15f}},
	        Lining{2.0 * 30.3, {1.0f, 1.0f, 1.0f}}});
	CHECK(tunnel.seconds == doctest::Approx(2.2).epsilon(0.1));
	CHECK(tunnel.bright == doctest::Approx(0.45).epsilon(0.1));
	CHECK(tunnel.low == doctest::Approx(1.2).epsilon(0.1));
	CHECK(tunnel.across == doctest::Approx(5.3).epsilon(0.1));
}
