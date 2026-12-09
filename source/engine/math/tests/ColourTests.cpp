#include <doctest/doctest.h>

#include <cstdint>

#include <jettison/math/Colour.h>

using namespace Jettison::Math;


TEST_CASE("Colour: the sRGB transfer function's ends, its straight part, and a byte's round trip")
{
	CHECK(SrgbToLinear(0.0f) == 0.0f);
	CHECK(SrgbToLinear(1.0f) == doctest::Approx(1.0f));
	CHECK(SrgbToLinear(0.04f) == doctest::Approx(0.04f / 12.92f));
	CHECK(SrgbToLinear(0.5f) == doctest::Approx(0.214041f).epsilon(1e-5));
	CHECK(LinearToSrgb(0.002f) == doctest::Approx(0.002f * 12.92f));
	CHECK(LinearToSrgb(0.214041f) == doctest::Approx(0.5f).epsilon(1e-5));
	for (int byte = 0; byte < 256; ++byte)
		CHECK(UnitToByte(LinearToSrgb(SrgbToLinear(static_cast<float>(byte) / 255.0f))) == byte);
}


TEST_CASE("Colour: UnitToByte rounds to the nearest and clamps")
{
	CHECK(UnitToByte(0.0f) == 0);
	CHECK(UnitToByte(1.0f) == 255);
	CHECK(UnitToByte(0.5f) == 128);
	CHECK(UnitToByte(-0.25f) == 0);
	CHECK(UnitToByte(1.5f) == 255);
}
