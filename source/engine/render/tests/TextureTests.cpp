#include <jettison/render/Texture.h>

#include <jettison/core/Bytes.h>
#include <jettison/core/File.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/vfs/FileSystem.h>

#include <doctest/doctest.h>

#include <unistd.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace Jettison;
using namespace Jettison::Render;

namespace
{
// A binary PPM, which stb_image reads like a PNG and a test can write by hand: RGB triples, row by
// row from the top.
std::vector<std::byte> Ppm(
    std::uint32_t width, std::uint32_t height, const std::vector<std::uint8_t> &rgb)
{
	const std::string header =
	    "P6\n" + std::to_string(width) + " " + std::to_string(height) + "\n255\n";
	std::vector<std::byte> bytes;
	for (const char character : header)
		bytes.push_back(static_cast<std::byte>(character));
	for (const std::uint8_t value : rgb)
		bytes.push_back(std::byte{value});
	return bytes;
}


std::uint8_t Texel(const TextureData &texture, std::size_t level, std::size_t index)
{
	return static_cast<std::uint8_t>(texture.bytes[texture.levels[level].offset + index]);
}


void CheckChain(const TextureData &texture, std::size_t bytesPerTexel, std::uint32_t block)
{
	CAPTURE(texture.width);
	CAPTURE(texture.height);
	std::size_t expectedOffset = 0;
	for (std::size_t level = 0; level < texture.levels.size(); ++level)
	{
		const TextureLevel &entry = texture.levels[level];
		CHECK(entry.width == std::max(1u, texture.width >> level));
		CHECK(entry.height == std::max(1u, texture.height >> level));
		const std::size_t blocksWide = (entry.width + block - 1) / block;
		const std::size_t blocksHigh = (entry.height + block - 1) / block;
		CHECK(entry.size == blocksWide * blocksHigh * bytesPerTexel);
		CHECK(entry.offset == expectedOffset);
		expectedOffset += entry.size;
	}
	CHECK(texture.bytes.size() == expectedOffset);
	CHECK(texture.levels.back().width == 1);
	CHECK(texture.levels.back().height == 1);
}


// A KTX 2 file of RGBA8 texels, or of RGBA16F, uncompressed, of one level whose data is the bytes of
// one texel whatever the size its header gives: identifier, header, index, level index, the basic data
// format descriptor (KDF 1.3's RGBSDA, four channels), then the texel.
std::vector<std::byte> OneTexelKtx2(std::uint32_t width, std::uint32_t height, bool halfFloats = false)
{
	const std::uint32_t channelBytes = halfFloats ? 2 : 1;
	std::vector<std::byte> bytes;
	const auto put = [&bytes](std::uint64_t value, std::size_t width)
	{ Core::AppendLittleEndian(bytes, value, width); };
	for (const int value : {0xab, 0x4b, 0x54, 0x58, 0x20, 0x32, 0x30, 0xbb, 0x0d, 0x0a, 0x1a, 0x0a})
		bytes.push_back(static_cast<std::byte>(value));
	for (const std::uint32_t value :
	     {halfFloats ? 97u : 37u, channelBytes, width, height, 0u, 0u, 1u, 1u, 0u})
		put(value, 4);
	put(104, 4);
	put(92, 4);
	put(0, 4);
	put(0, 4);
	put(0, 8);
	put(0, 8);
	put(196 + (halfFloats ? 4 : 0), 8);
	put(4 * channelBytes, 8);
	put(4 * channelBytes, 8);
	put(92, 4);
	put(0, 4);
	put(2 | (88u << 16), 4);
	put(1 | (1u << 8) | (1u << 16), 4);
	put(0, 4);
	put(4 * channelBytes, 4);
	put(0, 4);
	for (const std::uint32_t channel : {0u, 1u, 2u, 15u})
	{
		const std::uint32_t offset = (channel == 15u ? 3u : channel) * 8 * channelBytes;
		const std::uint32_t isFloat = halfFloats ? 0xc0000000u : 0u;
		put(offset | (((8 * channelBytes) - 1) << 16) | (channel << 24) | isFloat, 4);
		put(0, 4);
		put(halfFloats ? 0xbf800000u : 0, 4);
		put(halfFloats ? 0x3f800000u : 255, 4);
	}
	if (halfFloats)
	{
		// To the eighth byte, a level's alignment; and 1, -2, 0.5 and 0.
		put(0, 4);
		put(0x00003800c0003c00, 8);
	}
	else
		put(0xff302010, 4);
	return bytes;
}


std::filesystem::path Sample(const char *name)
{
	return std::filesystem::path{JETTISON_TEST_CONTENT_DIR} / "textures" / "trims" / "panels" / name;
}
} // namespace


TEST_CASE("Texture: the test content's KTX 2 files transcode from UASTC and ETC1S to BC7 and to RGBA8")
{
	// The hull plating's colour is UASTC with zstd, its emissive ETC1S: Basis Universal's two modes.
	for (const char *name : {"panels-color.ktx2", "panels-emissive.ktx2"})
	{
		CAPTURE(name);
		const std::vector<std::byte> bytes = Core::ReadFile(Sample(name));

		const TextureData bc7 = DecodeKtx2(bytes, TranscodeTarget::Bc7, name);
		CHECK(bc7.format == TextureFormat::Bc7Srgb);
		CHECK(bc7.width == 256);
		CHECK(bc7.height == 256);
		CHECK(bc7.levels.size() == 9);
		CheckChain(bc7, 16, 4);

		const TextureData rgba = DecodeKtx2(bytes, TranscodeTarget::Rgba8, name);
		CHECK(rgba.format == TextureFormat::Rgba8Srgb);
		CHECK(rgba.levels.size() == 9);
		CheckChain(rgba, 4, 1);
	}
}


TEST_CASE("Texture: a KTX 2 file's levels decode from their range alone as from the whole file")
{
	struct Case
	{
		std::filesystem::path path;
		std::uint32_t loadedFirst;
	};
	const std::filesystem::path content{JETTISON_TEST_CONTENT_DIR};
	for (const Case &sample :
	     {Case{Sample("panels-color.ktx2"), 1},
	      Case{content / "textures/debug/floor-grid/floor-grid-color.ktx2", 4}})
	{
		CAPTURE(sample.path);
		const std::vector<std::byte> bytes = Core::ReadFile(sample.path);
		const std::span<const std::byte> file{bytes};
		const std::uint64_t headBytes =
		    Ktx2HeadBytes(file.first(kKtx2HeaderBytes), bytes.size(), "sample");
		const std::optional<Ktx2Levels> levels =
		    ReadKtx2Levels(file.first(headBytes), bytes.size(), "sample");
		REQUIRE(levels);
		CHECK(levels->loadedFirst == sample.loadedFirst);
		CHECK((std::max(levels->width, levels->height) >> levels->loadedFirst) == kStreamedLevelTexels);
		for (const TranscodeTarget target : {TranscodeTarget::Bc7, TranscodeTarget::Rgba8})
		{
			const TextureData whole = DecodeKtx2(bytes, target, "sample");
			for (const std::uint32_t first : {levels->loadedFirst, levels->loadedFirst - 1, 0u})
			{
				CAPTURE(first);
				const auto [offset, size] = Ktx2LevelRange(*levels, first);
				const TextureData part =
				    DecodeKtx2Levels(*levels, first, file.subspan(offset, size), target, "sample");
				CHECK(part.format == whole.format);
				CHECK(part.width == whole.levels[first].width);
				CHECK(part.height == whole.levels[first].height);
				REQUIRE(part.levels.size() == whole.levels.size() - first);
				std::uint64_t counted = 0;
				for (std::size_t level = 0; level < part.levels.size(); ++level)
				{
					const TextureLevel &mine = part.levels[level];
					const TextureLevel &theirs = whole.levels[first + level];
					CHECK(mine.width == theirs.width);
					REQUIRE(mine.size == theirs.size);
					CHECK(TextureLevelBytes(part.format, mine.width, mine.height) == mine.size);
					counted += mine.size;
					CHECK(
					    std::equal(
					        part.bytes.begin() + static_cast<std::ptrdiff_t>(mine.offset),
					        part.bytes.begin() + static_cast<std::ptrdiff_t>(mine.offset + mine.size),
					        whole.bytes.begin() + static_cast<std::ptrdiff_t>(theirs.offset)));
				}

				// What the texture budget counts for the levels is what they take.
				CHECK(counted == part.bytes.size());
			}

			// Bytes that are not the range's are refused, naming the file.
			const auto [offset, size] = Ktx2LevelRange(*levels, 0);
			CHECK_THROWS_WITH_AS(
			    DecodeKtx2Levels(*levels, 0, file.subspan(offset, size - 1), target, "short.ktx2"),
			    doctest::Contains("short.ktx2"), std::runtime_error);
		}
	}
}


TEST_CASE("Texture: a run of one RGBA8 level cut from a partial chain is that level, not a new chain")
{
	// A 256 file of two levels, RGBA8: its 128 level is the one loaded first and the run's only level,
	// which the whole file's decode keeps as one level too, with no chain built under it.
	constexpr std::uint64_t kCoarse = std::uint64_t{128} * 128 * 4;
	constexpr std::uint64_t kFine = std::uint64_t{256} * 256 * 4;
	constexpr std::uint64_t kData = 220;
	std::vector<std::byte> bytes;
	const auto put = [&bytes](std::uint64_t value, std::size_t width)
	{ Core::AppendLittleEndian(bytes, value, width); };
	for (const int value : {0xab, 0x4b, 0x54, 0x58, 0x20, 0x32, 0x30, 0xbb, 0x0d, 0x0a, 0x1a, 0x0a})
		bytes.push_back(static_cast<std::byte>(value));
	for (const std::uint32_t value : {37u, 1u, 256u, 256u, 0u, 0u, 1u, 2u, 0u, 128u, 92u, 0u, 0u})
		put(value, 4);
	put(0, 8);
	put(0, 8);
	for (const std::uint64_t value : {kData + kCoarse, kFine, kFine, kData, kCoarse, kCoarse})
		put(value, 8);
	for (const std::uint32_t value : {92u, 0u, 2u | (88u << 16), 0x010101u, 0u, 4u, 0u})
		put(value, 4);
	for (const std::uint32_t channel : {0u, 1u, 2u, 15u})
	{
		const std::uint32_t offset = (channel == 15u ? 3u : channel) * 8;
		put(offset | (7u << 16) | (channel << 24), 4);
		put(0, 4);
		put(0, 4);
		put(255, 4);
	}
	REQUIRE(bytes.size() == kData);
	bytes.resize(kData + kCoarse + kFine, std::byte{0x80});

	const std::span<const std::byte> file{bytes};
	const TextureData whole = DecodeKtx2(bytes, TranscodeTarget::Rgba8, "two-level.ktx2");
	CHECK(whole.levels.size() == 2);
	const std::optional<Ktx2Levels> levels = ReadKtx2Levels(
	    file.first(Ktx2HeadBytes(file.first(kKtx2HeaderBytes), bytes.size(), "two-level.ktx2")),
	    bytes.size(), "two-level.ktx2");
	REQUIRE(levels);
	REQUIRE(levels->loadedFirst == 1);
	const auto [offset, size] = Ktx2LevelRange(*levels, 1);
	const TextureData tail = DecodeKtx2Levels(
	    *levels, 1, file.subspan(offset, size), TranscodeTarget::Rgba8, "two-level.ktx2");
	REQUIRE(tail.levels.size() == 1);
	CHECK(tail.width == 128);
	CHECK(tail.bytes.size() == kCoarse);
	CHECK(tail.bytes.size() == whole.levels[1].size);
}


TEST_CASE("Texture: a KTX 2 file of BasisLZ, or no larger than its loaded levels, is read whole")
{
	const std::vector<std::byte> emissive = Core::ReadFile(Sample("panels-emissive.ktx2"));
	CHECK_FALSE(ReadKtx2Levels(
	    std::span<const std::byte>{emissive}.first(Ktx2HeadBytes(
	        std::span<const std::byte>{emissive}.first(kKtx2HeaderBytes), emissive.size(), "e")),
	    emissive.size(), "e"));
	const std::vector<std::byte> small = OneTexelKtx2(kStreamedLevelTexels, kStreamedLevelTexels);
	CHECK_FALSE(ReadKtx2Levels(small, small.size(), "small"));

	// A header naming data past the file's end is refused before anything past it is read.
	const std::vector<std::byte> panels = Core::ReadFile(Sample("panels-color.ktx2"));
	CHECK_THROWS_WITH_AS(
	    Ktx2HeadBytes(std::span<const std::byte>{panels}.first(kKtx2HeaderBytes), 200, "cut.ktx2"),
	    doctest::Contains("cut.ktx2"), std::runtime_error);
}


TEST_CASE("Texture: a KTX 2 file of half floats is read as it is, with no levels made for it")
{
	const std::vector<std::byte> bytes = OneTexelKtx2(1, 1, true);
	const TextureData texture = DecodeKtx2(bytes, TranscodeTarget::Bc7, "road-mask.ktx2");
	CHECK(texture.format == TextureFormat::Rgba16Float);
	CHECK(texture.levels.size() == 1);
	CHECK(TextureLevelBytes(texture.format, 3, 2) == 48);
	REQUIRE(texture.bytes.size() == 8);
	CHECK(Core::LoadLittleEndian(texture.bytes, 8) == 0x00003800c0003c00);
}


TEST_CASE("Texture: the level a streamed texture keeps is the finest sampled, less a level's margin")
{
	// A 2048 texture drawn a texel a pixel or nearer keeps its finest level.
	CHECK(WantedTextureLevel(2048.0, 2048, 2048, 12) == 0);
	CHECK(WantedTextureLevel(1e9, 2048, 2048, 12) == 0);

	// At 16 pixels a unit of its coordinates it is sampled at level 7, and keeps level 6 too.
	CHECK(WantedTextureLevel(16.0, 2048, 2048, 12) == 6);
	CHECK(WantedTextureLevel(15.9, 2048, 2048, 12) == 6);
	CHECK(WantedTextureLevel(15.9 / 2.0, 2048, 2048, 12) == 7);

	// Down to its coarsest; and with no size known, its finest.
	CHECK(WantedTextureLevel(1e-9, 2048, 2048, 12) == 11);
	CHECK(WantedTextureLevel(0.0, 2048, 2048, 12) == 0);
	CHECK(WantedTextureLevel(std::numeric_limits<double>::quiet_NaN(), 2048, 2048, 12) == 0);

	// A texture longer than it is high is taken by its shorter side, along which a unit of its
	// coordinates spans the fewest texels: at 16 pixels a unit a 2048 by 512 texture is sampled at
	// level 5 along its height, and keeps level 4.
	CHECK(WantedTextureLevel(16.0, 2048, 512, 12) == 4);
	CHECK(WantedTextureLevel(16.0, 512, 2048, 12) == 4);
}


TEST_CASE("Texture: the panels' seams survive the transcode, dark against the plate")
{
	const TextureData texture = DecodeKtx2(
	    Core::ReadFile(Sample("panels-color.ktx2")), TranscodeTarget::Rgba8, "hull-panels-color");

	// Texel (0, 0) is on a seam, (16, 16) in the middle of a plate.
	const std::size_t plate = (std::size_t{16} * 256 + 16) * 4;
	CHECK(Texel(texture, 0, 0) < 100);
	CHECK(Texel(texture, 0, plate) > Texel(texture, 0, 0) + 40);
	CHECK(Texel(texture, 0, 3) == 255);
}


TEST_CASE("Texture: KTX 2 data it cannot use is refused with the file's name")
{
	const std::vector<std::byte> garbage(64, std::byte{0x2a});
	CHECK_THROWS_WITH_AS(
	    DecodeKtx2(garbage, TranscodeTarget::Bc7, "textures/garbage.ktx2"),
	    doctest::Contains("textures/garbage.ktx2"), std::runtime_error);
	CHECK_THROWS_AS(DecodeKtx2({}, TranscodeTarget::Bc7, "empty"), std::runtime_error);
	CHECK_THROWS_AS(DecodeImage(garbage, true, "garbage.png"), std::runtime_error);
}


TEST_CASE("Texture: a file claiming more than it holds is refused before its claim is allocated")
{
	const std::vector<std::byte> panels = Core::ReadFile(Sample("panels-color.ktx2"));
	const auto put =
	    [](std::vector<std::byte> bytes, std::size_t at, std::uint64_t value, std::size_t width)
	{
		Core::StoreLittleEndian(std::span{bytes}.subspan(at), value, width);
		return bytes;
	};

	// The header's width and height, at bytes 20 and 24.
	CHECK_THROWS_WITH_AS(
	    DecodeKtx2(put(put(panels, 20, 65536, 4), 24, 65536, 4), TranscodeTarget::Rgba8, "wide.ktx2"),
	    doctest::Contains("65536 by 65536"), std::runtime_error);

	// The supercompression global data's length, at byte 72, as the ktx2 fuzz target found one, for
	// which libktx allocated what it claimed; and the key/value data's offset, at 56.
	CHECK_THROWS_WITH_AS(
	    DecodeKtx2(put(panels, 72, 0x4100000000000000, 8), TranscodeTarget::Rgba8, "global.ktx2"),
	    doctest::Contains("its index names data past the end of the file"), std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    DecodeKtx2(put(panels, 56, 0xffffff00, 4), TranscodeTarget::Rgba8, "values.ktx2"),
	    doctest::Contains("its index names data past the end of the file"), std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    DecodeKtx2(put(panels, 40, 0x10000000, 4), TranscodeTarget::Rgba8, "levels.ktx2"),
	    doctest::Contains("levels' index does not fit"), std::runtime_error);

	// An ETC1S file's Huffman tables, the last of its supercompression global data, zeroed: libktx
	// transcoded with the empty tables they decode to, where the ktx2 fuzz target found Basis
	// Universal asserting. The global data's header is 20 bytes, then 20 for each of its images (a
	// level each here), then the endpoints and the selectors, then the tables.
	{
		std::vector<std::byte> emissive = Core::ReadFile(Sample("panels-emissive.ktx2"));
		const auto read = [&emissive](std::size_t at, int width)
		{
			std::uint64_t value = 0;
			for (int byte = width; byte-- > 0;)
				value = (value << 8) |
				        std::to_integer<std::uint64_t>(emissive[at + static_cast<std::size_t>(byte)]);
			return static_cast<std::size_t>(value);
		};
		const std::size_t global = read(64, 8);
		const std::size_t images = read(40, 4);
		const std::size_t tables =
		    global + 20 + 20 * images + read(global + 4, 4) + read(global + 8, 4);
		std::fill_n(
		    emissive.begin() + static_cast<std::ptrdiff_t>(tables), read(global + 12, 4), std::byte{0});
		CHECK_THROWS_WITH_AS(
		    DecodeKtx2(emissive, TranscodeTarget::Bc7, "tables.ktx2"), doctest::Contains("tables.ktx2"),
		    std::runtime_error);
	}

	// The same file's first level overwritten with noise in which a run's length goes on past 32 bits,
	// for which Basis Universal asserted: the run is longer than the level, and is refused as that.
	{
		std::vector<std::byte> emissive = Core::ReadFile(Sample("panels-emissive.ktx2"));
		const auto at = Core::LoadLittleEndian(std::span{emissive}.subspan(80), 8);
		const auto length = Core::LoadLittleEndian(std::span{emissive}.subspan(88), 8);
		std::uint32_t state = 1023;
		for (std::byte &byte : std::span{emissive}.subspan(at, length))
		{
			state = state * 1664525U + 1013904223U;
			byte = static_cast<std::byte>(state >> 24);
		}
		CHECK_THROWS_WITH_AS(
		    DecodeKtx2(emissive, TranscodeTarget::Bc7, "run.ktx2"), doctest::Contains("run.ktx2"),
		    std::runtime_error);
	}

	// The first level's length in the level index, which follows the 80-byte header and index.
	CHECK_THROWS_WITH_AS(
	    DecodeKtx2(put(panels, 80 + 8, std::uint64_t{1} << 40, 8), TranscodeTarget::Rgba8, "long.ktx2"),
	    doctest::Contains("long.ktx2"), std::runtime_error);

	// One texel's data, under a header that says one and under one that says four by four.
	CHECK(DecodeKtx2(OneTexelKtx2(1, 1), TranscodeTarget::Rgba8, "texel.ktx2").bytes.size() == 4);
	CHECK_THROWS_WITH_AS(
	    DecodeKtx2(OneTexelKtx2(4, 4), TranscodeTarget::Rgba8, "short.ktx2"),
	    doctest::Contains("level 0 is larger than the data it is given"), std::runtime_error);

	// Twice the width its levels' data was made for, which the transcoder refuses.
	CHECK_THROWS_WITH_AS(
	    DecodeKtx2(put(panels, 20, 512, 4), TranscodeTarget::Rgba8, "stretched.ktx2"),
	    doctest::Contains("stretched.ktx2"), std::runtime_error);

	// An image's header claims a size stb_image would allocate before it found the texels missing.
	CHECK_THROWS_WITH_AS(
	    DecodeImage(Ppm(100000, 1, {1, 2, 3}), true, "wide.ppm"), doctest::Contains("100000 by 1"),
	    std::runtime_error);

	// An image past the side stb_image's images are read at, which KTX 2 is not held to: one 16384
	// a side took the image fuzz target past its ten seconds building the mip chain.
	CHECK_THROWS_WITH_AS(
	    DecodeImage(Ppm(4097, 1, {1, 2, 3}), true, "past.ppm"),
	    doctest::Contains("4097 by 1, past the 4096 a side"), std::runtime_error);
}


TEST_CASE("Texture: a development image gets a mip chain, filtered in linear light when sRGB")
{
	// Black and white side by side: in linear light their average is 0.5, which sRGB encodes as
	// 188; a filter that averaged the encoded bytes would make 128, visibly too dark.
	const std::vector<std::byte> pair = Ppm(2, 1, {0, 0, 0, 255, 255, 255});
	const TextureData srgb = DecodeImage(pair, true, "pair.png");
	CHECK(srgb.format == TextureFormat::Rgba8Srgb);
	REQUIRE(srgb.levels.size() == 2);
	CheckChain(srgb, 4, 1);
	CHECK(Texel(srgb, 1, 0) == 188);
	CHECK(Texel(srgb, 1, 3) == 255);

	const TextureData linear = DecodeImage(pair, false, "pair-normal.png");
	CHECK(linear.format == TextureFormat::Rgba8Unorm);
	CHECK(Texel(linear, 1, 0) == 128);

	// An odd size folds its last column into its neighbour: three texels to one, each weighed once.
	const std::vector<std::byte> odd = Ppm(3, 1, {30, 0, 0, 60, 0, 0, 90, 0, 0});
	const TextureData folded = DecodeImage(odd, false, "odd.png");
	REQUIRE(folded.levels.size() == 2);
	CHECK(folded.levels[1].width == 1);
	CHECK(Texel(folded, 1, 0) == 60);

	const TextureData tall =
	    DecodeImage(Ppm(5, 3, std::vector<std::uint8_t>(std::size_t{5} * 3 * 3, 200)), true, "tall");
	CHECK(tall.levels.size() == 3);
	CheckChain(tall, 4, 1);
	CHECK(Texel(tall, 2, 0) == 200);
}


TEST_CASE("Texture: an image's top level alone is the chain's first, with no chain built")
{
	const std::vector<std::byte> pair = Ppm(2, 1, {0, 0, 0, 255, 255, 255});
	const TextureData top = DecodeImageTopLevel(pair, true, "pair.png");
	const TextureData chain = DecodeImage(pair, true, "pair.png");
	REQUIRE(top.levels.size() == 1);
	CHECK(top.width == 2);
	CHECK(top.height == 1);
	CHECK(top.bytes.size() == chain.levels[0].size);
	CHECK(std::equal(top.bytes.begin(), top.bytes.end(), chain.bytes.begin()));
}


TEST_CASE("Texture: the decoder is chosen by extension, and the map word sets the colour space")
{
	const std::vector<std::byte> image = Ppm(1, 1, {10, 20, 30});
	const auto format = [&](const char *path)
	{ return DecodeTexture(image, path, TranscodeTarget::Bc7).format; };
	CHECK(format("textures/plate.ppm") == TextureFormat::Rgba8Srgb);
	CHECK(format("textures/plate-color.ppm") == TextureFormat::Rgba8Srgb);
	CHECK(format("textures/plate-emissive.ppm") == TextureFormat::Rgba8Srgb);
	CHECK(format("textures/plate-normal.ppm") == TextureFormat::Rgba8Unorm);
	CHECK(format("textures/plate-orm.ppm") == TextureFormat::Rgba8Unorm);
	CHECK(format("textures/plate-detail-color.ppm") == TextureFormat::Rgba8Unorm);
	CHECK(format("textures/plate_normal.linear.ppm") == TextureFormat::Rgba8Srgb);
	CHECK_THROWS_AS(
	    DecodeTexture(image, "textures/plate.ktx2", TranscodeTarget::Bc7), std::runtime_error);

	TextureData compressed =
	    DecodeKtx2(Core::ReadFile(Sample("panels-emissive.ktx2")), TranscodeTarget::Bc7, "lights");
	CHECK_THROWS_AS(BuildMipChain(compressed), std::logic_error);

	const TextureData solid = SolidTexture(1, 2, 3, 4, false);
	CHECK(solid.format == TextureFormat::Rgba8Unorm);
	CHECK(solid.levels.size() == 1);
	CHECK(Texel(solid, 0, 3) == 4);
}


TEST_CASE("Texture: a texture changed on disk reloads through the resource manager")
{
	const std::filesystem::path directory =
	    std::filesystem::temp_directory_path() / ("jettison-texture-tests-" + std::to_string(getpid()));
	std::filesystem::remove_all(directory);
	std::filesystem::create_directories(directory / "textures");
	const auto put = [&](const std::vector<std::byte> &bytes)
	{
		std::ofstream file{directory / "textures" / "plate.ppm", std::ios::binary | std::ios::trunc};
		file.write(
		    reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	};
	put(Ppm(2, 2, std::vector<std::uint8_t>(12, 100)));

	{
		Vfs::FileSystem files;
		files.AddMount({"base", directory, false});
		Jobs::IoWorker worker;
		Resource::ResourceManager manager{files, worker, {.hotReload = false, .pollInterval = {}}};

		// The loader the renderer registers, less its GPU finish: decode only.
		manager.RegisterLoader(
		    Resource::Loader<TextureData>{
		        [](std::span<const std::byte> bytes, std::string_view path)
		        {
			        return std::make_unique<TextureData>(
			            DecodeTexture(bytes, path, TranscodeTarget::Bc7));
		        },
		        {},
		        {}});

		const auto handle = manager.Load<TextureData>("textures/plate.ppm");
		worker.WaitIdle();
		manager.Update();
		REQUIRE(manager.TryGet(handle) != nullptr);
		CHECK(manager.TryGet(handle)->width == 2);
		CHECK(manager.RevisionOf(handle) == 1);

		// A different size as well as a different time: the stamp sees either.
		put(Ppm(3, 1, std::vector<std::uint8_t>(9, 50)));
		manager.CheckForChanges();
		worker.WaitIdle();
		manager.Update();
		REQUIRE(manager.TryGet(handle) != nullptr);
		CHECK(manager.TryGet(handle)->width == 3);
		CHECK(manager.TryGet(handle)->levels.size() == 2);
		CHECK(manager.RevisionOf(handle) == 2);
		manager.Release(handle);
	}
	std::error_code error;
	std::filesystem::remove_all(directory, error);
}
