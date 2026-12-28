#include "BuiltShapes.h"

#include <Jolt/Core/Core.h>
#include <Jolt/Core/StreamIn.h>
#include <Jolt/Core/StreamOut.h>
#include <Jolt/Physics/Collision/PhysicsMaterial.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <format>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "Shapes.h"

namespace Jettison::Physics::Detail
{
namespace
{
using JPH::uint64;

// What of JPH_VERSION_ID says how a shape is kept: the version, and whether positions are doubles
// and results the same on every platform. Its other bits are of what a build checks and draws,
// which a debug build and a release build have apart and the shapes of both have alike.
constexpr std::uint64_t kVersionBits = 0xffffff;
constexpr std::uint64_t kDoubleBit = 1ull << 24;
constexpr std::uint64_t kSameEverywhereBit = 1ull << 25;
constexpr std::uint64_t kJolt = JPH_VERSION_ID & (kVersionBits | kDoubleBit | kSameEverywhereBit);

// The checks below follow what HeightFieldShape::SaveBinaryState writes in this version, and
// AllocateBuffers allots: another is let in once they have been read against its sources.
static_assert(
    (kJolt & kVersionBits) == 0x050600, "Read the checks of a kept shape against this Jolt's sources");


[[noreturn]] void Refuse(std::string_view name, std::string_view problem)
{
	throw std::invalid_argument{
	    std::format("Physics: shape '{}', as Jolt built it, {}", name, problem)};
}


std::string JoltName(std::uint64_t jolt)
{
	return std::format(
	    "Jolt {}.{}.{} ({} precision, {})", (jolt >> 16) & 0xff, (jolt >> 8) & 0xff, jolt & 0xff,
	    (jolt & kDoubleBit) != 0 ? "double" : "single",
	    (jolt & kSameEverywhereBit) != 0 ? "the same on every platform" : "each platform its own");
}


class Out final : public JPH::StreamOut
{
  public:
	void WriteBytes(const void *pData, std::size_t size) override
	{
		const auto *pBytes = static_cast<const std::uint8_t *>(pData);
		bytes.insert(bytes.end(), pBytes, pBytes + size);
	}


	bool IsFailed() const override
	{
		return false;
	}


	std::vector<std::uint8_t> bytes;
};


class In final : public JPH::StreamIn
{
  public:
	explicit In(std::span<const std::uint8_t> bytes) : m_left{bytes}
	{
	}


	void ReadBytes(void *pData, std::size_t size) override
	{
		m_past = m_past || size > m_left.size();
		if (m_past || size == 0)
			return;
		std::memcpy(pData, m_left.data(), size);
		Pass(size);
	}


	void Pass(std::size_t size)
	{
		m_left = m_left.subspan(size);
	}


	bool IsEOF() const override
	{
		return m_past;
	}


	bool IsFailed() const override
	{
		return m_past;
	}


	std::size_t Left() const
	{
		return m_left.size();
	}


	// The next of what is kept; all noughts past the end.
	template <typename T> T Next()
	{
		static_assert(std::is_trivially_copyable_v<T>);
		T value{};
		ReadBytes(&value, sizeof value);
		return value;
	}

  private:
	std::span<const std::uint8_t> m_left;
	bool m_past{false};
};


// Every height is found by its place, so what is to be checked is the measures and that there are
// as many bytes as they take: whatever those are, they are ground of some height.
void CheckHeightField(std::string_view name, const HeightField &field, In &in)
{
	const JPH::HeightFieldShapeSettings usual;
	const auto offset = in.Next<glm::vec3>();
	const auto scale = in.Next<glm::vec3>();
	const std::uint64_t samples = in.Next<std::uint32_t>();
	const std::uint64_t block = in.Next<std::uint32_t>();
	const std::uint64_t bits = in.Next<std::uint8_t>();
	const auto least = in.Next<std::uint16_t>();
	const auto greatest = in.Next<std::uint16_t>();

	// With the ring round it (Shapes.cpp).
	const std::uint64_t ringed = std::uint64_t{field.samples} + 2;
	if (block != usual.mBlockSize || samples != (ringed + block - 1) / block * block)
		Refuse(
		    name,
		    std::format(
		        "is {} samples a side in blocks of {}, and not its {}", samples, block, field.samples));
	const std::uint64_t blocks = samples / block;
	if (blocks < 2 || blocks > (1ull << JPH::HeightFieldShapeConstants::cNumBitsXY))
		Refuse(name, std::format("is {} blocks a side", blocks));
	if (bits < 1 || bits > JPH::HeightFieldShapeConstants::cMaxBitsPerSample)
		Refuse(name, std::format("has heights of {} bits", bits));
	if (scale.x != field.spacing || scale.z != field.spacing || offset.x != -field.spacing ||
	    offset.z != -field.spacing)
		Refuse(name, std::format("is not where a field of samples {} m apart is", field.spacing));
	const float top = offset.y + scale.y * std::numeric_limits<std::uint16_t>::max();
	if (!(scale.y > 0.0f) || !(offset.y >= -kMaxCoordinate) || !(top <= kMaxCoordinate))
		Refuse(name, std::format("has heights from {} m to {}", offset.y, top));

	// One that is all hole has no lowest.
	if (least != JPH::HeightFieldShapeConstants::cNoCollisionValue16 && least > greatest)
		Refuse(name, std::format("has its lowest height, {}, over its highest, {}", least, greatest));
	const std::size_t surfaces = field.surfaces.size();
	if (surfaces > kMostSurfaces)
		Refuse(
		    name,
		    std::format("has {} surfaces, and at most {} are told apart", surfaces, kMostSurfaces));
	const auto surfaceBits =
	    static_cast<std::uint64_t>(surfaces > 1 ? std::bit_width(surfaces - 1) : 0);
	const std::uint64_t squares = (samples - 1) * (samples - 1);
	const auto bytesOf = [](std::uint64_t held) { return (held + 7) / 8; };

	// Jolt counts them in 32 bits.
	if (samples * samples * std::max(bits, surfaceBits) > std::numeric_limits<std::uint32_t>::max())
		Refuse(name, std::format("is {} samples a side, more than Jolt can count", samples));
	const std::uint64_t surfaceBytes = surfaceBits != 0 ? bytesOf(squares * surfaceBits) + 1 : 0;
	if (const std::uint64_t held = in.Next<std::uint32_t>(); held != surfaceBytes)
		Refuse(
		    name, std::format(
		              "has {} bytes of what its squares are of, and {} surfaces take {}", held,
		              surfaces, surfaceBytes));
	if (in.Left() < surfaceBytes)
		Refuse(name, "is cut short");
	in.Pass(surfaceBytes);
	if (const auto held = in.Next<std::uint32_t>(); held != surfaceBits)
		Refuse(name, std::format("has {} bits to a square's surface, and not {}", held, surfaceBits));
	if (in.Next<std::uint8_t>() != 1)
		Refuse(name, "has no heights");

	// The ranges of its blocks, two by two, in ever finer grids, the finest cut to its size.
	std::uint64_t rangeBlocks = ((blocks + 1) / 2) * ((blocks + 1) / 2);
	for (std::uint64_t across = 1; across * 2 < std::bit_ceil(blocks); across *= 2)
		rangeBlocks += across * across;
	constexpr std::uint64_t kRangeBlockBytes = 16;
	constexpr std::uint64_t kEdgeBits = 3;
	const std::uint64_t heights = rangeBlocks * kRangeBlockBytes + bytesOf(samples * samples * bits) +
	                              2 + bytesOf(squares * kEdgeBits) + 1;
	if (in.Left() != heights)
		Refuse(
		    name,
		    std::format("has {} bytes of heights, and {} a side take {}", in.Left(), samples, heights));
}
} // namespace


BuiltShape Keep(const JPH::Shape &shape)
{
	Out out;
	shape.SaveBinaryState(out);
	return {kJolt, std::move(out.bytes)};
}


JPH::RefConst<JPH::Shape> Restore(std::string_view name, const ShapeDefinition &shape)
{
	const BuiltShape &built = shape.built.value();
	if (built.jolt != kJolt)
		Refuse(name, std::format("is of {}, and this is {}", JoltName(built.jolt), JoltName(kJolt)));
	In in{built.bytes};
	const auto kind = in.Next<JPH::EShapeSubType>();
	const auto userData = in.Next<std::uint64_t>();
	if (shape.kind != ShapeKind::HeightField || !shape.heightField ||
	    kind != JPH::EShapeSubType::HeightField || userData != 0)
		Refuse(name, "is not of its kind");
	CheckHeightField(name, *shape.heightField, in);

	In whole{built.bytes};
	const JPH::Shape::ShapeResult result = JPH::Shape::sRestoreFromBinaryState(whole);
	if (result.HasError())
		Refuse(name, std::format("is refused by Jolt: {}", result.GetError().c_str()));

	// As many as a square's bits can name, so that none names one past the last.
	JPH::PhysicsMaterialList materials;
	if (const std::size_t surfaces = shape.heightField->surfaces.size(); surfaces != 0)
		for (std::size_t material = 0; material < std::bit_ceil(surfaces); ++material)
			materials.push_back(new JPH::PhysicsMaterial);
	result.Get()->RestoreMaterialState(materials.data(), static_cast<JPH::uint>(materials.size()));
	return result.Get();
}
} // namespace Jettison::Physics::Detail
