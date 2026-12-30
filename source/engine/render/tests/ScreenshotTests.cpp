#include <jettison/render/Screenshot.h>

#include <doctest/doctest.h>
#include <stb_image.h>


#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include <jettison/test/Scratch.h>

using namespace Jettison::Render;

namespace
{

// Three by two, every pixel different, in the order given; alpha is a byte no output should show.
Screenshot Frame(PixelOrder order)
{
	const std::vector<std::uint8_t> rgb{255, 0,  0,  0,  255, 0,  0, 0, 255,
	                                    10,  20, 30, 40, 50,  60, 1, 2, 3};
	Screenshot frame{3, 2, order, {}};
	for (std::size_t pixel = 0; pixel < 6; ++pixel)
	{
		const std::uint8_t r = rgb[pixel * 3];
		const std::uint8_t g = rgb[pixel * 3 + 1];
		const std::uint8_t b = rgb[pixel * 3 + 2];
		if (order == PixelOrder::Bgra)
			frame.pixels.insert(frame.pixels.end(), {b, g, r, 77});
		else
			frame.pixels.insert(frame.pixels.end(), {r, g, b, 77});
	}
	return frame;
}
} // namespace


TEST_CASE("a screenshot is written as the RGB of its pixels, top row first, in either order")
{
	const Jettison::Test::Scratch scratch{"screenshot"};
	for (const PixelOrder order : {PixelOrder::Rgba, PixelOrder::Bgra})
	{
		CAPTURE(static_cast<int>(order));

		// In a directory that is not there yet, which is made.
		const std::filesystem::path path = scratch.Directory() / "shots" / "frame.png";
		REQUIRE(WriteScreenshot({path}, Frame(order)));

		int width = 0;
		int height = 0;
		int channels = 0;
		stbi_uc *pixels = stbi_load(path.string().c_str(), &width, &height, &channels, 0);
		REQUIRE(pixels != nullptr);
		CHECK(width == 3);
		CHECK(height == 2);
		CHECK(channels == 3);
		const std::vector<std::uint8_t> read(pixels, pixels + 18);
		stbi_image_free(pixels);
		CHECK(
		    read == std::vector<std::uint8_t>{
		                255, 0, 0, 0, 255, 0, 0, 0, 255, 10, 20, 30, 40, 50, 60, 1, 2, 3});
	}
}


TEST_CASE("a screenshot is brought down to a width in the frame's shape, and never up")
{
	const Jettison::Test::Scratch scratch{"screenshot"};
	const std::filesystem::path path = scratch.Directory() / "small.png";
	const auto size = [&path](std::uint32_t asked)
	{
		REQUIRE(WriteScreenshot(
		    {path, asked}, {40, 22, PixelOrder::Rgba, std::vector<std::uint8_t>(3520)}));
		int width = 0;
		int height = 0;
		int channels = 0;
		REQUIRE(stbi_info(path.string().c_str(), &width, &height, &channels) != 0);
		return std::pair{width, height};
	};
	CHECK(size(20) == std::pair{20, 11});
	CHECK(size(30) == std::pair{30, 17});
	CHECK(size(1) == std::pair{1, 1});
	CHECK(size(40) == std::pair{40, 22});
	CHECK(size(80) == std::pair{40, 22});
	CHECK(size(0) == std::pair{40, 22});
}


TEST_CASE("a screenshot whose bytes do not fill its size is refused")
{
	const Jettison::Test::Scratch scratch{"screenshot"};
	Screenshot frame = Frame(PixelOrder::Rgba);
	frame.pixels.pop_back();
	CHECK_FALSE(WriteScreenshot({scratch.Directory() / "short.png"}, frame));
	CHECK_FALSE(std::filesystem::exists(scratch.Directory() / "short.png"));
	CHECK_FALSE(WriteScreenshot({scratch.Directory() / "empty.png"}, Screenshot{}));

	// A path that names a directory cannot be written, and says so.
	CHECK_FALSE(WriteScreenshot({scratch.Directory()}, Frame(PixelOrder::Rgba)));
}
