#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::SoundLab
{
// Where all of the sound lab is (docs/sample-game.md, "The sound lab"): what is walked on, what is
// drawn and what is heard are laid by this one plan. In metres, its floors at 0, and a facing is a
// camera's yaw, 0 along -Z.

// Each room is a shell of its own, so two side by side have twice this between them, and a ray from a
// sound in one meets that room's wall first.
inline constexpr double kShell = 0.15;

// What a room's definition says apart what they are of.
enum class Side : std::uint8_t
{
	Walls,
	Floor,
	Ceiling
};

struct Place
{
	// The room's definition (defs/rooms), empty for one out of doors; and what the player reads.
	std::string_view room;
	std::string_view title;

	// Its inside, from corner to corner.
	glm::dvec3 least;
	glm::dvec3 greatest;

	// The side with no wall, an axis as Scene::RoomComponent::mouths has it, or empty.
	std::string_view mouth;

	// Where one comes to by its key, and the foot of its plinth.
	glm::dvec3 stands;
	double facing;
	glm::dvec3 plinth;
	double plinthFacing;
};

const std::vector<Place> &Places();

// The place that is a structure's, by itself in the yard: with the air let out of the yard, there is a
// vacuum about it.
inline constexpr std::string_view kCabin = "cabin";

// The place a point is in: out of doors where it is in none.
std::size_t PlaceAt(const glm::dvec3 &point);
std::size_t PlaceNamed(std::string_view room);

struct DoorPlan
{
	std::string_view name;

	// The middle of its sill, between two shells, whether one goes through it along X, and how large it
	// is.
	glm::dvec3 sill;
	bool alongX;
	double width;
	double height;

	// How far open it is as the lab starts.
	double open;
};

const std::vector<DoorPlan> &Doors();

// The way a door's leaf slides, along its wall, and the leaf's half sides.
glm::dvec3 SlideOf(const DoorPlan &door);
glm::vec3 LeafOf(const DoorPlan &door);
inline constexpr float kLeafThickness = 0.06f;

// The place on the other side of a door from one, or none where the door is not of that place.
std::optional<std::size_t> Beyond(const DoorPlan &door, std::size_t place);

// A box of a room's shell, its doorways left out, or of what is out of doors, which is of one surface
// whatever is tuned.
struct Slab
{
	std::size_t place;
	Side side;
	glm::dvec3 middle;
	glm::vec3 half;
	std::string_view surface{};
};

const std::vector<Slab> &Slabs();

// A loudspeaker, which plays one of a few things where it stands (LabGame.h, kProgrammes).
struct Speaker
{
	glm::dvec3 foot;
	double facing;
	std::size_t programme;
	bool on;

	// Whether it is fixed to the cabin's frame.
	bool bolted{false};
};

const std::vector<Speaker> &Speakers();

// How high a loudspeaker's middle is, a head's height for one who stands before it.
inline constexpr double kSpeakerHeight = 1.35;
} // namespace Jettison::SoundLab
