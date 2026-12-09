#include <jettison/core/Bytes.h>

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

using namespace Jettison::Core;


TEST_CASE("AsText and AsBytes: views of the same memory, either way")
{
	constexpr std::string_view text{"ab\0c", 4};
	const std::span<const std::byte> bytes = AsBytes(text);
	REQUIRE(bytes.size() == 4);
	CHECK(bytes[0] == std::byte{'a'});
	CHECK(bytes[2] == std::byte{0});
	CHECK(static_cast<const void *>(bytes.data()) == static_cast<const void *>(text.data()));
	CHECK(AsText(bytes) == text);
	CHECK(AsText({}).empty());
}


TEST_CASE("Byte order: little-endian stored, appended and loaded at each width, big-endian loaded")
{
	std::vector<std::byte> out;
	AppendLittleEndian(out, 0x0102, 2);
	AppendLittleEndian(out, 0x0a0b0c0d, 4);
	AppendLittleEndian(out, 0xffffffffffffff01ULL, 8);
	AppendLittleEndian(out, 0x1234, 1);
	REQUIRE(out.size() == 15);
	CHECK(out[0] == std::byte{0x02});
	CHECK(out[1] == std::byte{0x01});
	CHECK(out[2] == std::byte{0x0d});
	CHECK(out[14] == std::byte{0x34});
	CHECK(LoadLittleEndian(out, 2) == 0x0102);
	CHECK(LoadLittleEndian(std::span{out}.subspan(2), 4) == 0x0a0b0c0d);
	CHECK(LoadLittleEndian(std::span{out}.subspan(6), 8) == 0xffffffffffffff01ULL);
	CHECK(LoadBigEndian(out, 2) == 0x0201);
	CHECK(LoadBigEndian(std::span{out}.subspan(2), 3) == 0x0d0c0b);

	std::array<std::byte, 8> stored{};
	StoreLittleEndian(std::span{stored}.subspan(2), 0xaabbccdd, 4);
	CHECK(stored[1] == std::byte{0});
	CHECK(stored[2] == std::byte{0xdd});
	CHECK(stored[5] == std::byte{0xaa});
	CHECK(stored[6] == std::byte{0});
	CHECK(LoadLittleEndian(std::span{stored}.subspan(2), 4) == 0xaabbccdd);
}
