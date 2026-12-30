#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Geometry
{
// What a mesh's extras say of it as a garment (Extras.h, "garment"): the cloth it is of, by the name of
// cloths/<name>.cloth.yaml, and how far a vertex that hangs free may go from where the skin has it, in
// metres.
struct GarmentMark
{
	std::string cloth;
	float reach{};
};

// How free a garment's vertex is, a number a vertex: 0 held where the bones put it, to 1, which may go
// the garment's whole reach from there.
inline constexpr std::string_view kFreeAttribute = "_FREE";

// Where a triangle's corner is on the cloth as it was cut, flat, in metres: two numbers a vertex, those
// of a seam apart. A garment with it has its lengths at rest from it, and one without from its shape as
// drawn.
inline constexpr std::string_view kPatternAttribute = "_PATTERN";

// The most of a garment's vertices that may be free: several times a long coat's (540), and as many as
// a worker steps in a few milliseconds.
inline constexpr std::size_t kMaxFreeVertices = 4096;

// The joints a vertex is weighed to, JOINTS_0's and JOINTS_1's.
inline constexpr std::size_t kGarmentInfluences = 8;

// A vertex of a garment as the solver has it, one for all the file has at its place.
struct GarmentVertex
{
	glm::vec3 position{0.0f};
	glm::vec3 normal{0.0f};
	glm::vec3 normalPull{0.0f};
	float free{};

	// Its skin's, the weights 1 together.
	std::array<std::uint32_t, kGarmentInfluences> joints{};
	std::array<float, kGarmentInfluences> weights{};
};

enum class GarmentLinkKind : std::uint8_t
{
	// Along the cloth.
	Edge,
	// Across a square of it, either way.
	Shear,
	// From one side of a fold to the other.
	Bend
};

// Two vertices, at least one of them free, and how far apart they are at rest.
struct GarmentLink
{
	std::uint32_t a{};
	std::uint32_t b{};
	float length{};
	GarmentLinkKind kind{GarmentLinkKind::Edge};
};

// How far along the cloth a free vertex is from the nearest that is held, further than which it cannot
// be.
struct GarmentTether
{
	std::uint32_t held{};
	std::uint32_t free{};
	float length{};
};

// What a free vertex's neighbour does to how the cloth is turned and stretched there: the matrix from
// the cloth at rest to the cloth as it is, by least squares, is the sum over its neighbours of the way
// to each as it is, times pull, and of the cloth's normal as it is, times the vertex's normalPull.
struct GarmentPull
{
	std::uint32_t vertex{};
	std::uint32_t neighbour{};
	glm::vec3 pull{0.0f};
};

// A garment (docs/characters.md, "Clothes"): the part of a mesh that is simulated, its free vertices
// and the held ones they hang from. Each of its vertices is one more joint of its mesh's skin, after
// the skin's own and in this order, which a free vertex of the mesh is posed by alone.
struct Garment
{
	GarmentMark mark;

	// The node that draws its mesh, and its skin's joints.
	std::size_t node{};
	std::size_t skinJoints{};

	// The free ones first, freeVertices of them, by their places.
	std::vector<GarmentVertex> vertices;
	std::size_t freeVertices{};
	std::vector<std::array<std::uint32_t, 3>> triangles;

	// From what is held outwards, so that one pass carries a pull all the way down.
	std::vector<GarmentLink> links;
	std::vector<GarmentTether> tethers;
	std::vector<GarmentPull> pulls;

	// The cloth its triangles are, in square metres.
	float area{};

	// The joint that poses the mesh's vertex at that place, none for one held, which its skin's do.
	std::optional<std::uint32_t> JointAt(const glm::vec3 &position) const;
};

// A mesh as a garment is made of it: its finest level's vertices and triangles as the file has them.
struct GarmentSource
{
	std::vector<GarmentVertex> vertices;
	std::vector<std::array<std::uint32_t, 3>> triangles;

	// A place on the flat cloth for each vertex, or none at all.
	std::vector<glm::vec2> pattern;
};

// The garment a mesh is by its mark. Throws std::runtime_error saying what is wrong and where, in
// Blender's axes, and no file, for a mesh of which nothing is free or more than kMaxFreeVertices are; a
// free vertex nothing holds; a looseness outside 0 to 1; a vertex with no weights; or a pattern whose
// lengths are not the mesh's within a factor of two.
Garment MakeGarment(GarmentMark mark, GarmentSource source);
} // namespace Jettison::Geometry
