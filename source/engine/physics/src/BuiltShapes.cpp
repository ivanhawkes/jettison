#include "BuiltShapes.h"

#include <Jolt/AABBTree/NodeCodec/NodeCodecQuadTreeHalfFloat.h>
#include <Jolt/AABBTree/TriangleCodec/TriangleCodecIndexed8BitPackSOA4Flags.h>
#include <Jolt/Core/Core.h>
#include <Jolt/Core/StreamIn.h>
#include <Jolt/Core/StreamOut.h>
#include <Jolt/Physics/Collision/PhysicsMaterial.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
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

#include "Convert.h"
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

// The checks below follow what HeightFieldShape::SaveBinaryState writes in this version and
// AllocateBuffers allots, and what MeshShape::SaveBinaryState writes, a tree of
// NodeCodecQuadTreeHalfFloat's nodes and TriangleCodecIndexed8BitPackSOA4Flags' triangles, and
// WalkTree and DecodeSubShapeID follow in it. Another is let in once they have been read against its
// sources.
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


	std::span<const std::uint8_t> Rest() const
	{
		return m_left;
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


using Nodes = JPH::NodeCodecQuadTreeHalfFloat;
using Triangles = JPH::TriangleCodecIndexed8BitPackSOA4Flags;

// The most triangles a leaf holds, which the bits Jolt tells them apart by and the arrays it unpacks
// them into are for: MeshShape::MaxTrianglesPerLeaf, which is private.
constexpr std::uint32_t kLeafTriangles = 8;

// How deep a tree may be: Jolt walks it with a stack of so many, on which each level leaves all of a
// node's children but one, and asks for room for four and one more.
constexpr int kDeepest =
    (Nodes::StackSize - Nodes::NumChildrenPerNode - 1) / (Nodes::NumChildrenPerNode - 1) + 1;


// What of a mesh's tree is at a place in it. The caller has checked that it is there.
template <typename T> T At(std::span<const std::uint8_t> tree, std::uint64_t place)
{
	static_assert(std::is_trivially_copyable_v<T>);
	T value;
	std::memcpy(&value, tree.data() + place, sizeof value);
	return value;
}


bool Within(const JPH::Float3 &point)
{
	const auto within = [](float along) { return std::abs(along) <= kMaxCoordinate; };
	return within(point.x) && within(point.y) && within(point.z);
}


// The triangles of a leaf, at a place in the tree, each of their corners a vertex in it.
void CheckLeaf(
    std::string_view name, std::span<const std::uint8_t> tree, std::uint64_t place, std::uint32_t count)
{
	if (count > kLeafTriangles)
		Refuse(name, std::format("has a leaf of {} triangles, over {}", count, kLeafTriangles));

	// In blocks of four, all of which Jolt unpacks, whatever is in use of the last.
	const std::uint64_t blocks = (std::uint64_t{count} + 3) / 4;
	const std::uint64_t first = place + sizeof(Triangles::TriangleBlockHeader);
	if (first + blocks * sizeof(Triangles::TriangleBlock) > tree.size())
		Refuse(name, std::format("has a leaf at {} that runs past its {} bytes", place, tree.size()));
	const std::uint32_t flags = At<Triangles::TriangleBlockHeader>(tree, place).mFlags;
	if ((flags >> Triangles::OFFSET_TO_VERTICES_BITS) != 0)
		Refuse(name, "has something of the user's to its triangles");
	const std::uint64_t vertices = place + (std::uint64_t{flags & Triangles::OFFSET_TO_VERTICES_MASK}
	                                        << Triangles::OFFSET_NON_SIGNIFICANT_BITS);
	for (std::uint32_t triangle = 0; triangle < blocks * 4; ++triangle)
	{
		const auto block = At<Triangles::TriangleBlock>(
		    tree, first + (triangle / 4) * sizeof(Triangles::TriangleBlock));
		std::array<std::pair<std::uint32_t, std::uint32_t>, 3> corners;
		for (std::size_t corner = 0; corner < corners.size(); ++corner)
		{
			const std::uint64_t at =
			    vertices + block.mIndices[corner][triangle % 4] * sizeof(Triangles::VertexData);
			if (at + sizeof(Triangles::VertexData) > tree.size())
				Refuse(name, std::format("has a vertex at {}, past its {} bytes", at, tree.size()));
			const auto vertex = At<Triangles::VertexData>(tree, at);
			corners[corner] = {vertex.mVertexXY, vertex.mVertexZY};
		}
		if (triangle < count &&
		    (corners[0] == corners[1] || corners[1] == corners[2] || corners[2] == corners[0]))
			Refuse(name, "has a triangle with two corners at one place");
	}
}


// Every node and leaf the tree leads to, each reached once.
void CheckMesh(std::string_view name, In &in)
{
	const std::uint64_t length = in.Next<std::uint32_t>();
	const std::span<const std::uint8_t> tree = in.Rest();
	constexpr std::uint64_t kFirst = sizeof(Nodes::Header) + sizeof(Triangles::TriangleHeader);
	if (length != tree.size() || length < kFirst)
		Refuse(name, std::format("says it is {} bytes, and is {}", length, tree.size()));
	const auto header = At<Nodes::Header>(tree, 0);
	const JPH::Float3 &least = header.mRootBoundsMin;
	const JPH::Float3 &greatest = header.mRootBoundsMax;
	if (!Within(least) || !Within(greatest) || least.x > greatest.x || least.y > greatest.y ||
	    least.z > greatest.z)
		Refuse(name, "has a box that is none");

	// Its vertices are whole numbers of steps from a corner.
	const auto packed = At<Triangles::TriangleHeader>(tree, sizeof(Nodes::Header));
	const JPH::Float3 &step = packed.mScale;
	const auto past = [](float from, float by) { return from + by * float{Triangles::COMPONENT_MASK}; };
	if (!Within(packed.mOffset) || !(step.x >= 0.0f) || !(step.y >= 0.0f) || !(step.z >= 0.0f) ||
	    !Within(
	        {past(packed.mOffset.x, step.x), past(packed.mOffset.y, step.y),
	         past(packed.mOffset.z, step.z)}))
		Refuse(name, "has vertices that are nowhere");

	struct Way
	{
		std::uint32_t properties;
		int depth;
	};
	std::vector<Way> ways{{header.mRootProperties, 1}};

	// By the fours of bytes it counts places in.
	std::vector<bool> reached((tree.size() >> Nodes::OFFSET_NON_SIGNIFICANT_BITS) + 1);
	std::uint32_t highestLeaf = 0;
	while (!ways.empty())
	{
		const auto [properties, depth] = ways.back();
		ways.pop_back();
		const std::uint32_t count = properties >> Nodes::TRIANGLE_COUNT_SHIFT;

		// A node of fewer than four has so many that are none.
		if (count == Nodes::TRIANGLE_COUNT_MASK)
			continue;
		const std::uint32_t block = properties & Nodes::OFFSET_MASK;
		const std::uint64_t place = std::uint64_t{block} << Nodes::OFFSET_NON_SIGNIFICANT_BITS;
		if (place < kFirst || place + sizeof(std::uint32_t) > tree.size())
			Refuse(
			    name, std::format("leads to {}, which is not within its {} bytes", place, tree.size()));
		if (reached[block])
			Refuse(name, std::format("leads to {} twice", place));
		reached[block] = true;
		if (count != 0)
		{
			CheckLeaf(name, tree, place, count);
			highestLeaf = std::max(highestLeaf, block);
			continue;
		}
		if (place + sizeof(Nodes::Node) > tree.size())
			Refuse(
			    name, std::format("has a node at {} that runs past its {} bytes", place, tree.size()));
		if (depth > kDeepest)
			Refuse(name, std::format("is over {} nodes deep", kDeepest));
		for (const std::uint32_t child : At<Nodes::Node>(tree, place).mNodeProperties)
			ways.push_back({child, depth + 1});
	}

	// What a hit names its leaf by.
	if (const int bits = std::bit_width(highestLeaf); header.mBlockIDBits != bits)
		Refuse(name, std::format("names its leaves by {} bits, and not {}", header.mBlockIDBits, bits));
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
	const bool field = shape.kind == ShapeKind::HeightField && shape.heightField;
	const bool mesh = shape.kind == ShapeKind::Mesh;
	if ((!field && !mesh) || userData != 0 ||
	    kind != (field ? JPH::EShapeSubType::HeightField : JPH::EShapeSubType::Mesh))
		Refuse(name, "is not of its kind");
	if (field)
		CheckHeightField(name, *shape.heightField, in);
	else
		CheckMesh(name, in);

	In whole{built.bytes};
	const JPH::Shape::ShapeResult result = JPH::Shape::sRestoreFromBinaryState(whole);
	if (result.HasError())
		Refuse(name, std::format("is refused by Jolt: {}", result.GetError().c_str()));

	// As many as a square's bits can name, so that none names one past the last.
	JPH::PhysicsMaterialList materials;
	if (const std::size_t surfaces = field ? shape.heightField->surfaces.size() : 0; surfaces != 0)
		for (std::size_t material = 0; material < std::bit_ceil(surfaces); ++material)
			materials.push_back(new JPH::PhysicsMaterial);
	result.Get()->RestoreMaterialState(materials.data(), static_cast<JPH::uint>(materials.size()));
	return result.Get();
}


double KeptReach(const BuiltShape &mesh)
{
	In in{mesh.bytes};
	in.Next<JPH::EShapeSubType>();
	in.Next<std::uint64_t>();
	in.Next<std::uint32_t>();
	const auto header = in.Next<Nodes::Header>();
	const glm::dvec3 least = ToGlmFloat(JPH::Vec3{header.mRootBoundsMin});
	const glm::dvec3 greatest = ToGlmFloat(JPH::Vec3{header.mRootBoundsMax});
	return glm::length(glm::max(glm::abs(least), glm::abs(greatest)));
}
} // namespace Jettison::Physics::Detail
