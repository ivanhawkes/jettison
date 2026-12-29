#include <jettison/audio/Rooms.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <functional>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <tuple>
#include <utility>

#include <glm/glm.hpp>

#include <jettison/animation/Rig.h>
#include <jettison/audio/SurfaceSounds.h>
#include <jettison/core/Log.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/scene/Components.h>
#include <jettison/sim/DefinitionRegistry.h>

#include "Follow.h"

namespace Jettison::Audio
{
namespace
{
constexpr Core::Category kAudio{"audio"};

// What a room can be: from a cupboard to past any hall. A ring shorter than the least is none, and one
// longer than the most is a mistake in the file.
constexpr float kLeastSeconds = 0.05f;
constexpr float kMostSeconds = 30.0f;
constexpr float kLeastBright = 0.05f;
constexpr float kLeastLow = 0.1f;
constexpr float kMostLow = 4.0f;
constexpr float kMostAmount = 4.0f;
constexpr float kLeastAcross = 0.5f;
constexpr float kMostAcross = 200.0f;

// Boxes within this of one another's volume are of a size: as a vehicle turns, the sizes read back from
// its transforms differ in their last digits, and must not have one box before the other by turns.
constexpr double kSameSize = 1.01;

// Boxes within this many metres of one another meet, as two of one room or a door and its room, so that
// nobody need place one to the centimetre; and how far past each side of a door its rooms are looked
// for.
constexpr double kMeets = 0.5;
constexpr double kBeyondDoor = 0.25;

// How many of a scene's models are looked at a frame for rooms and doors: 20,000 are gone over in under
// a second.
constexpr std::size_t kModelsLookedAt = 512;

// The quietest a room's ring is heard through a door, 50 dB under itself.
constexpr double kFaintestThrough = 0.003;

// How finely a box is gone over for what of it lies in the room's other boxes: a tenth or so of a
// side, as near as a box is to the room it stands for.
constexpr int kLooksASide = 8;

// What an opening takes of a sound: all of it.
constexpr Acoustics::Absorption kOpening{1.0f, 1.0f, 1.0f};

// A room heard, or rung by a sound, is kept until another is this much louder: 3 dB.
constexpr double kKept = std::numbers::sqrt2;


std::string ProblemOf(const RoomSound &sound)
{
	const auto outside = [](float value, float least, float most)
	{ return !(value >= least && value <= most); };
	if (outside(sound.seconds, kLeastSeconds, kMostSeconds))
		return std::format(
		    "rings for {} seconds, not {} to {}", sound.seconds, kLeastSeconds, kMostSeconds);
	if (outside(sound.bright, kLeastBright, 1.0f))
		return std::format("is bright by {}, not {} to 1", sound.bright, kLeastBright);
	if (outside(sound.low, kLeastLow, kMostLow))
		return std::format("is low by {}, not {} to {}", sound.low, kLeastLow, kMostLow);
	if (outside(sound.amount, 0.0f, kMostAmount))
		return std::format("is heard by {}, not 0 to {}", sound.amount, kMostAmount);
	if (outside(sound.across, kLeastAcross, kMostAcross))
		return std::format(
		    "is {} metres across, not {} to {}", sound.across, kLeastAcross, kMostAcross);
	return {};
}


// What a definition writes, over what is worked out.
RoomSound Written(const RoomDefinition &definition, const RoomSound &rest)
{
	return {
	    .seconds = definition.seconds.value_or(rest.seconds),
	    .bright = definition.bright.value_or(rest.bright),
	    .low = definition.low.value_or(rest.low),
	    .amount = definition.amount,
	    .across = definition.across.value_or(rest.across)};
}


// What of a room's ring is heard so far from an opening of that area, and of a sound in the room
// beyond. A ring of pressure p puts p^2 S / 4 rho c through the opening, which goes out over half a
// sphere. In the opening itself it is all of it.
double ThroughOpening(double area, double metres)
{
	return std::sqrt(area / (area + 8.0 * std::numbers::pi * metres * metres));
}


// Past where that is the quietest heard.
double FarthestThrough(double area)
{
	return std::sqrt(area / (8.0 * std::numbers::pi)) / kFaintestThrough;
}


// An entity's box, its own the first and its model's after.
std::uint64_t IdOf(entt::entity entity, std::size_t box)
{
	constexpr int kEntityShift = 32;
	return std::uint64_t{entt::to_integral(entity)} << kEntityShift | (box + 1);
}
} // namespace


void RegisterRooms()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<RoomDefinition>("Audio.RoomDefinition")
		    .Field<&RoomDefinition::seconds>("seconds", Attribute::Saved)
		    .Field<&RoomDefinition::bright>("bright", Attribute::Saved)
		    .Field<&RoomDefinition::low>("low", Attribute::Saved)
		    .Field<&RoomDefinition::amount>("amount", Attribute::Saved)
		    .Field<&RoomDefinition::across>("across", Attribute::Saved)
		    .Field<&RoomDefinition::walls>("walls", Attribute::Saved)
		    .Field<&RoomDefinition::floor>("floor", Attribute::Saved)
		    .Field<&RoomDefinition::ceiling>("ceiling", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


namespace
{
// How far open a game has an entity's door, or as it was authored.
float OpenOf(const entt::registry &scene, entt::entity entity, std::string_view door, float authored)
{
	const auto *pDoors = scene.try_get<Scene::DoorsComponent>(entity);
	if (pDoors == nullptr)
		return authored;
	const auto set = pDoors->open.find(door);
	return set == pDoors->open.end() ? authored : std::clamp(set->second, 0.0f, 1.0f);
}


void AddAuthored(const entt::registry &scene, RoomBoxes &boxes)
{
	for (const auto [entity, room, world] :
	     scene.view<const Scene::RoomComponent, const Scene::WorldTransformComponent>().each())
		boxes.rooms.push_back({room.sound, world.matrix, IdOf(entity, 0), &room, 1.0f, entity});
	for (const auto [entity, door, world] :
	     scene.view<const Scene::DoorComponent, const Scene::WorldTransformComponent>().each())
		boxes.doors.push_back(
		    {{}, world.matrix, IdOf(entity, 0), nullptr, OpenOf(scene, entity, {}, door.open), entity});
}


bool HasBoxes(const Animation::Rig *pRig)
{
	return pRig != nullptr && !(pRig->rooms.empty() && pRig->doors.empty());
}


void AddModels(
    const entt::registry &scene, entt::entity entity, const Animation::Rig &rig, RoomBoxes &boxes)
{
	const auto *pWorld = scene.try_get<Scene::WorldTransformComponent>(entity);
	if (pWorld == nullptr)
		return;
	std::size_t index = 0;
	for (const Animation::RigBox &room : rig.rooms)
		boxes.rooms.push_back(
		    {room.name, pWorld->matrix * glm::dmat4{room.transform}, IdOf(entity, ++index), nullptr,
		     1.0f, entity});
	for (const Animation::RigBox &door : rig.doors)
		boxes.doors.push_back(
		    {door.name, pWorld->matrix * glm::dmat4{door.transform}, IdOf(entity, ++index), nullptr,
		     OpenOf(scene, entity, door.name, 1.0f), entity});
}
} // namespace


void FindRoomBoxes(
    const entt::registry &scene, const Resource::ResourceManager *pResources, RoomBoxes &boxes)
{
	boxes.rooms.clear();
	boxes.doors.clear();
	AddAuthored(scene, boxes);
	if (pResources == nullptr)
		return;
	for (const auto [entity, component] : scene.view<const Scene::RigComponent>().each())
		if (const Animation::Rig *pRig = pResources->TryGet(component.rig); HasBoxes(pRig))
			AddModels(scene, entity, *pRig, boxes);
}


float HeardRoom::Gain() const
{
	// By a quarter of a wave, so two rooms that share the listener are as loud together as either.
	return std::max(
	    std::sin(std::clamp(share, 0.0f, 1.0f) * std::numbers::pi_v<float> / 2.0f),
	    std::clamp(through, 0.0f, 1.0f));
}


float Rooms::Hold::Gain() const
{
	HeardRoom held;
	held.share = static_cast<float>(share);
	held.through = static_cast<float>(through);
	return held.Gain();
}


Rooms::Rooms(const Sim::DefinitionRegistry &definitions, const Resource::ResourceManager *pResources)
    : m_surfaces{SurfaceSoundsOf(definitions)}, m_structures{StructureSoundsOf(definitions)},
      m_pResources{pResources}
{
	for (const std::string &name : definitions.Names<RoomDefinition>())
	{
		const RoomDefinition &sound = *definitions.Find<RoomDefinition>(name);
		if (const std::string problem = ProblemWith(sound); !problem.empty())
			throw std::runtime_error(std::format("{}/{}: {}", kRoomDirectory, name, problem));
		m_sounds.emplace(name, sound);
	}
}


std::string Rooms::ProblemWith(const RoomDefinition &definition) const
{
	std::string problem = ProblemOf(Written(definition, {}));
	for (const std::string &surface : {definition.walls, definition.floor, definition.ceiling})
		if (problem.empty() && !surface.empty() && !m_surfaces.contains(surface))
			problem =
			    std::format("is lined with '{}', which {} has not", surface, kSurfaceSoundDirectory);
	return problem;
}


const RoomDefinition *Rooms::Definition(std::string_view name) const
{
	const auto found = m_sounds.find(name);
	return found != m_sounds.end() ? &found->second : nullptr;
}


void Rooms::Define(std::string_view name, const RoomDefinition &definition)
{
	if (const std::string problem = ProblemWith(definition); !problem.empty())
		throw std::invalid_argument(std::format("{}/{}: {}", kRoomDirectory, name, problem));
	m_sounds.insert_or_assign(std::string{name}, definition);
	m_workedOut.clear();
}


void Rooms::DefineStructure(std::string_view name, const StructureSound &structure)
{
	if (const std::string problem = ProblemOf(structure); !problem.empty())
		throw std::invalid_argument(std::format("{}/{}: {}", kStructureDirectory, name, problem));
	m_structures.insert_or_assign(std::string{name}, structure);
}


std::optional<RoomSound> Rooms::WorkedOut(std::string_view name) const
{
	const auto room =
	    std::ranges::find_if(m_rooms, [&](const Room &known) { return known.sound->first == name; });
	if (room == m_rooms.end())
		return std::nullopt;
	return LinedSound(static_cast<std::size_t>(room - m_rooms.begin()));
}


glm::dvec3 Rooms::Cuboid::Nearest(const glm::dvec3 &place) const
{
	return middle + axes * glm::clamp((place - middle) * axes, -half, half);
}


bool Rooms::Cuboid::Holds(const glm::dvec3 &place) const
{
	return glm::all(glm::lessThanEqual(glm::abs((place - middle) * axes), half));
}


bool Rooms::Cuboid::Near(const glm::dvec3 &place, double metres) const
{
	const glm::dvec3 to = place - middle;
	return glm::dot(to, to) <= (reach + metres) * (reach + metres);
}


Rooms::Cuboid Rooms::CuboidOf(const glm::dmat4 &world)
{
	Cuboid cuboid{.middle = glm::dvec3{world[3]}};
	for (int axis = 0; axis < 3; ++axis)
	{
		cuboid.half[axis] = glm::length(glm::dvec3{world[axis]});
		cuboid.axes[axis] = glm::dvec3{world[axis]} / cuboid.half[axis];
	}
	cuboid.reach = glm::length(cuboid.half);
	return cuboid;
}


// By going from the one to the nearest of the other and back, which comes to where they are nearest.
bool Rooms::Meet(const Cuboid &a, const Cuboid &b)
{
	constexpr int kSteps = 8;
	if (!a.Near(b.middle, b.reach + kMeets))
		return false;
	glm::dvec3 inA = a.Nearest(b.middle);
	glm::dvec3 inB = b.Nearest(inA);
	for (int step = 0; step < kSteps && glm::distance(inA, inB) > kMeets; ++step)
	{
		inA = a.Nearest(inB);
		inB = b.Nearest(inA);
	}
	return glm::distance(inA, inB) <= kMeets;
}


// The boxes of the models that have any. A scene may hold tens of thousands that have none, so a few
// are looked at a frame, in turn.
void Rooms::LookForModels(const entt::registry &scene)
{
	const auto *pModels = scene.storage<Scene::RigComponent>();
	if (m_pResources == nullptr || pModels == nullptr)
		return;
	const auto rigOf = [&](entt::entity entity)
	{ return pModels->contains(entity) ? m_pResources->TryGet(pModels->get(entity).rig) : nullptr; };
	const std::size_t looks = std::min(kModelsLookedAt, pModels->size());
	for (std::size_t look = 0; look < looks; ++look)
	{
		m_nextModel = m_nextModel + 1 < pModels->size() ? m_nextModel + 1 : 0;
		const entt::entity entity = pModels->data()[m_nextModel];
		if (HasBoxes(rigOf(entity)))
			m_models.insert(entity);
	}
	std::erase_if(m_models, [&](entt::entity entity) { return !HasBoxes(rigOf(entity)); });
	for (const entt::entity entity : m_models)
		AddModels(scene, entity, *rigOf(entity), m_found);
}


void Rooms::WarnOfDoors(const entt::registry &scene)
{
	for (const auto [entity, doors] : scene.view<const Scene::DoorsComponent>().each())
	{
		const auto *pComponent = scene.try_get<Scene::RigComponent>(entity);
		const Animation::Rig *pRig = pComponent != nullptr && m_pResources != nullptr
		                                 ? m_pResources->TryGet(pComponent->rig)
		                                 : nullptr;

		// Its model's doors are not known while it loads.
		if (pComponent != nullptr && pRig == nullptr)
			continue;
		for (const auto &[name, open] : doors.open)
		{
			const bool known =
			    name.empty() ? scene.all_of<Scene::DoorComponent>(entity)
			                 : pRig != nullptr &&
			                       std::ranges::count(pRig->doors, name, &Animation::RigBox::name) > 0;
			if (!known && m_unknownDoors.insert(name).second)
				Core::Log(
				    Core::Severity::Warning, kAudio,
				    "A door is opened by the name '{}', which the entity's model has not", name);
		}
	}
}


void Rooms::LayBoxes(const entt::registry &scene)
{
	m_boxes.clear();
	m_found.rooms.clear();
	m_found.doors.clear();
	AddAuthored(scene, m_found);
	LookForModels(scene);
	WarnOfDoors(scene);
	m_airless = !scene.view<const Scene::StructureComponent>().empty() &&
	            scene.view<const Scene::AirComponent>().empty();
	for (const RoomBox &found : m_found.rooms)
	{
		const auto sound = m_sounds.find(found.name);
		if (sound == m_sounds.end())
		{
			if (m_unknown.emplace(found.name).second)
				Core::Log(
				    Core::Severity::Warning, kAudio, "A room names '{}', which {} has not", found.name,
				    kRoomDirectory);
			continue;
		}
		const Cuboid shape = CuboidOf(found.world);
		const double volume = shape.half.x * shape.half.y * shape.half.z;
		if (!(volume > 0.0) || !std::isfinite(volume))
			continue;
		const double edge{found.pRoom != nullptr ? found.pRoom->edge : Scene::RoomComponent{}.edge};
		m_boxes.push_back(
		    {shape, volume, m_airless ? std::min(edge, kBesideBox) : edge, found.id, sound, kOpen,
		     found.pRoom, NearestWith<Scene::StructureComponent>(scene, found.entity)});
	}
	std::ranges::sort(m_boxes, {}, [](const Box &box) { return std::pair{box.volume, box.id}; });
}


// A room is every box of one sound that can be got to from one of them through the others, and is known
// from one frame to the next by the least of their ids.
// shortcut: every box is held against every other, and every door against every box, each frame: 5 us
// for twenty of each and 50 for a hundred. A grid of them once a game has hundreds.
void Rooms::JoinRooms()
{
	m_rooms.clear();
	for (std::size_t first = 0; first < m_boxes.size(); ++first)
	{
		if (m_boxes[first].room != kOpen)
			continue;
		Room &room = m_rooms.emplace_back(
		    m_boxes[first].id, m_boxes[first].sound, m_boxes[first].structure, m_airless);
		m_boxes[first].room = m_rooms.size() - 1;
		m_reached.assign(1, first);
		while (!m_reached.empty())
		{
			const Box &at = m_boxes[m_reached.back()];
			m_reached.pop_back();
			room.id = std::min(room.id, at.id);
			room.volume += at.volume;
			for (std::size_t other = first + 1; other < m_boxes.size(); ++other)
				if (Box &box = m_boxes[other]; box.room == kOpen && box.sound == at.sound &&
				                               box.structure == at.structure &&
				                               Meet(at.shape, box.shape))
				{
					box.room = at.room;
					m_reached.push_back(other);
				}
		}
	}
}


// As a room is first met, and again only as its boxes come to another size together.
// shortcut: each box is looked over against every other: 50 us for a tunnel of two, once. A grid of
// them once a level has rooms of a hundred.
void Rooms::FindSounds()
{
	for (std::size_t index = 0; index < m_rooms.size(); ++index)
	{
		Room &room = m_rooms[index];
		const RoomDefinition &written = room.sound->second;
		if (written.seconds && written.bright && written.low && written.across)
		{
			room.rings = Written(written, {});
			continue;
		}
		Kept &workedOut = m_workedOut.try_emplace(room.id, room.sound).first->second;
		if (workedOut.sound != room.sound || std::max(workedOut.volume, room.volume) >
		                                         std::min(workedOut.volume, room.volume) * kSameSize)
			workedOut = {room.sound, room.volume, Written(written, LinedSound(index))};
		room.rings = workedOut.rings;
	}
	if (m_workedOut.size() > m_rooms.size())
		std::erase_if(
		    m_workedOut, [this](const auto &workedOut)
		    { return std::ranges::find(m_rooms, workedOut.first, &Room::id) == m_rooms.end(); });
}


Rooms::Linings Rooms::LiningsOf(const RoomDefinition &definition) const
{
	const auto lining = [this](const std::string &surface)
	{
		const auto found = m_surfaces.find(surface);
		return found != m_surfaces.end() ? found->second.absorbs : Acoustics::Absorption{};
	};
	const auto orWalls = [&](const std::string &surface)
	{ return lining(surface.empty() ? definition.walls : surface); };
	return {
	    {{0.0, lining(definition.walls)},
	     {0.0, orWalls(definition.floor)},
	     {0.0, orWalls(definition.ceiling)},
	     {0.0, kOpening}}};
}


std::size_t Rooms::LiningOf(const Box &box, int axis, double way)
{
	const std::string mouth{way < 0.0 ? '-' : '+', static_cast<char>('x' + axis)};
	if (box.pRoom != nullptr && std::ranges::count(box.pRoom->mouths, mouth) > 0)
		return 3;
	if (axis != 1)
		return 0;
	return way < 0.0 ? 1 : 2;
}


// Whether a place is in one of the first so many boxes that is another of the same room.
bool Rooms::InAnother(const Box &box, std::size_t boxes, const glm::dvec3 &place) const
{
	return std::ranges::any_of(
	    std::span{m_boxes}.first(boxes), [&](const Box &other)
	    { return &other != &box && other.room == box.room && other.shape.Holds(place); });
}


// What is worked out of a room from its boxes, by going over places in each and on its sides: what of
// one lies in another is counted once, and where one goes on into another there is no wall. A box's
// floor and ceiling are by its own up, whichever way what carries it is turned.
RoomSound Rooms::LinedSound(std::size_t room) const
{
	Linings linings = LiningsOf(m_rooms[room].sound->second);
	const auto at = [](int look) { return (2.0 * look + 1.0) / kLooksASide - 1.0; };
	double volume = 0.0;
	for (std::size_t index = 0; index < m_boxes.size(); ++index)
	{
		const Box &box = m_boxes[index];
		if (box.room != room)
			continue;
		const Cuboid &shape = box.shape;
		constexpr double kLook = 2.0 / kLooksASide;
		for (int x = 0; x < kLooksASide; ++x)
			for (int y = 0; y < kLooksASide; ++y)
				for (int z = 0; z < kLooksASide; ++z)
					if (const glm::dvec3 place =
					        shape.middle + shape.axes * (shape.half * glm::dvec3{at(x), at(y), at(z)});
					    !InAnother(box, index, place))
						volume += box.volume * kLook * kLook * kLook;
		for (int axis = 0; axis < 3; ++axis)
			for (const double way : {-1.0, 1.0})
			{
				const int along = (axis + 1) % 3;
				const int up = (axis + 2) % 3;
				Acoustics::Lining &side = linings[LiningOf(box, axis, way)];
				for (int one = 0; one < kLooksASide; ++one)
					for (int other = 0; other < kLooksASide; ++other)
					{
						glm::dvec3 place{0.0};
						place[along] = at(one) * shape.half[along];
						place[up] = at(other) * shape.half[up];
						const auto off = [&](double metres)
						{
							place[axis] = way * (shape.half[axis] + metres);
							return shape.middle + shape.axes * place;
						};

						// The second is a wall two boxes share, had by the first of them.
						if (!InAnother(box, m_boxes.size(), off(kMeets)) &&
						    !InAnother(box, index, off(-kMeets)))
							side.area += shape.half[along] * shape.half[up] * kLook * kLook;
					}
			}
	}
	RoomSound sound = Acoustics::SoundOf(volume, linings);
	sound.seconds = std::clamp(sound.seconds, kLeastSeconds, kMostSeconds);
	sound.bright = std::clamp(sound.bright, kLeastBright, 1.0f);
	sound.low = std::clamp(sound.low, kLeastLow, kMostLow);
	sound.across = std::clamp(sound.across, kLeastAcross, kMostAcross);
	return sound;
}


// Those of the box of it a place is in, or is nearest to. Where the room goes on past a side straight
// before the place there is no wall, nor in a door as far as it is open.
RoomWalls Rooms::WallsAt(std::size_t room, const glm::dvec3 &place) const
{
	const Box *pBox = nullptr;
	double least = std::numeric_limits<double>::infinity();
	for (const Box &box : m_boxes)
		if (box.room == room)
			if (const double off = glm::distance(place, box.shape.Nearest(place)); off < least)
			{
				least = off;
				pBox = &box;
			}
	const Cuboid &shape = pBox->shape;
	const Linings linings = LiningsOf(m_rooms[room].sound->second);
	RoomWalls walls{shape.middle, shape.axes, shape.half};
	const glm::dvec3 within = glm::clamp((place - shape.middle) * shape.axes, -shape.half, shape.half);
	for (std::size_t side = 0; side < walls.absorbs.size(); ++side)
	{
		const auto axis = static_cast<int>(side / 2);
		const double way = side % 2 == 0 ? -1.0 : 1.0;
		const auto before = [&](double metres)
		{
			glm::dvec3 on = within;
			on[axis] = way * (shape.half[axis] + metres);
			return shape.middle + shape.axes * on;
		};
		Acoustics::Absorption &absorbs = walls.absorbs[side];
		absorbs = InAnother(*pBox, m_boxes.size(), before(kMeets))
		              ? kOpening
		              : linings[LiningOf(*pBox, axis, way)].absorbs;
		for (const auto &[of, index] :
		     std::ranges::equal_range(m_doorsOf, room, {}, &std::pair<std::size_t, std::size_t>::first))
		{
			const Opening &opening = m_doors[index].opening;
			const glm::dvec3 in = glm::abs((before(0.0) - opening.middle) * opening.axes);
			if (in.x > opening.half.x || in.y > opening.half.y || in.z > opening.half.z + kMeets)
				continue;
			const auto open = static_cast<float>(std::exp(opening.logOpen));
			for (float *pTaken : {&absorbs.low, &absorbs.middle, &absorbs.high})
				*pTaken += (1.0f - *pTaken) * open;
		}
	}
	return walls;
}


void Rooms::HangDoors()
{
	m_doors.clear();
	for (const RoomBox &found : m_found.doors)
	{
		const Cuboid shape = CuboidOf(found.world);
		if (!std::isfinite(shape.reach) || !(shape.half.x * shape.half.y * shape.half.z > 0.0))
			continue;
		int through = 0;
		for (int axis = 1; axis < 3; ++axis)
			if (shape.half[axis] < shape.half[through])
				through = axis;
		HangDoor(shape, through, 1.0, double{found.open}, RoomBeyond(shape, -shape.axes[through]));
	}
	for (const RoomBox &found : m_found.rooms)
	{
		if (found.pRoom == nullptr || found.pRoom->mouths.empty())
			continue;
		const auto box = std::ranges::find(m_boxes, found.id, &Box::id);
		if (box == m_boxes.end())
			continue;
		for (const std::string &mouth : found.pRoom->mouths)
		{
			const int axis = mouth[1] - 'x';
			const double way = mouth[0] == '-' ? -1.0 : 1.0;
			Cuboid side = box->shape;
			side.middle += side.axes[axis] * way * side.half[axis];
			side.half[axis] = 0.0;
			HangDoor(side, axis, way, 1.0, box->room);
		}
	}
	m_doorsOf.clear();
	for (std::size_t door = 0; door < m_doors.size(); ++door)
		if (m_doors[door].area > 0.0)
			for (const std::size_t room : m_doors[door].rooms)
				m_doorsOf.emplace_back(room, door);
	std::ranges::sort(m_doorsOf);
}


// An opening that far open, the way through it by the axis that is along, and the room it leads from.
void Rooms::HangDoor(const Cuboid &shape, int through, double way, double open, std::size_t from)
{
	const glm::dvec3 out = shape.axes[through] * way;
	const std::size_t to = RoomBeyond(shape, out);
	if (from == to)
		return;
	glm::dvec3 half = shape.half;
	std::ranges::sort(&half.x, &half.x + 3);
	const bool vacuum = m_airless && (from == kOpen || to == kOpen);
	const double area = vacuum ? 0.0 : 4.0 * half.y * half.z * open;
	const int along = (through + 1) % 3;
	const int up = (through + 2) % 3;
	m_doors.push_back(
	    {shape,
	     area,
	     FarthestThrough(area),
	     {from, to},
	     {shape.middle,
	      {shape.axes[along], shape.axes[up], out},
	      {shape.half[along], shape.half[up], shape.half[through]},
	      glm::length(glm::dvec2{shape.half[along], shape.half[up]}),
	      std::log(open)}});
	for (const std::size_t room : {from, to})
		if (room != kOpen)
			m_rooms[room].walled = true;
}


// The room a door leads to that way: that of the box nearest to just past it, the smallest first, or
// none. A box no nearer to there than to the door's other side, and not about both, is that side's.
std::size_t Rooms::RoomBeyond(const Cuboid &door, const glm::dvec3 &out) const
{
	const glm::dvec3 past = out * (std::min({door.half.x, door.half.y, door.half.z}) + kBeyondDoor);
	const glm::dvec3 here = door.middle + past;
	const glm::dvec3 there = door.middle - past;
	std::size_t room = kOpen;
	double nearest = kMeets;
	for (const Box &box : m_boxes)
	{
		if (!box.shape.Near(here, kMeets))
			continue;
		const double distance = glm::distance(here, box.shape.Nearest(here));
		if (distance >= nearest ||
		    (distance > 0.0 && distance >= glm::distance(there, box.shape.Nearest(there))))
			continue;
		nearest = distance;
		room = box.room;
	}
	return room;
}


void Rooms::HoldAt(const glm::dvec3 &place)
{
	m_holds.assign(m_rooms.size(), {});
	m_near.clear();
	for (const Box &box : m_boxes)
	{
		if (!box.shape.Near(place, box.edge))
			continue;
		const double outside = glm::distance(place, box.shape.Nearest(place));
		if (outside <= 0.0 || outside < box.edge)
			m_near.emplace_back(&box, outside <= 0.0 ? 1.0 : 1.0 - outside / box.edge);
	}
	double left = 1.0;
	for (auto first = m_near.begin(); first != m_near.end() && left > 0.0;)
	{
		const auto last = std::ranges::upper_bound(
		    first, m_near.end(), first->first->volume * kSameSize, {},
		    [](const auto &near) { return near.first->volume; });
		double asked = 0.0;
		for (auto near = first; near != last; ++near)
			asked += near->second;
		const double share = left / std::max(asked, 1.0);
		for (; first != last; ++first)
			m_holds[first->first->room].share += first->second * share;
		left -= share * asked;
	}

	for (const Door &door : m_doors)
	{
		if (door.area == 0.0 || !door.shape.Near(place, door.farthest))
			continue;
		const double through =
		    ThroughOpening(door.area, glm::distance(place, door.shape.Nearest(place)));
		for (std::size_t side = 0; side < door.rooms.size(); ++side)
		{
			if (door.rooms[side] == kOpen)
				continue;

			// As far as the place is on the door's other side or in the room itself, and not in a
			// third.
			const std::size_t other = door.rooms[1 - side];
			Hold &hold = m_holds[door.rooms[side]];
			const double beside = hold.share + (other != kOpen ? m_holds[other].share : left);
			const double heard = through * std::min(beside, 1.0);
			if (heard > kFaintestThrough && heard > hold.through)
			{
				hold.through = heard;
				hold.pDoor = &door;
			}
		}
	}
}


glm::dvec3 Rooms::NearestIn(std::size_t room, const glm::dvec3 &place) const
{
	glm::dvec3 nearest{0.0};
	double least = std::numeric_limits<double>::infinity();
	for (const Box &box : m_boxes)
	{
		if (box.room != room)
			continue;
		const glm::dvec3 in = box.shape.Nearest(place);
		if (const double distance = glm::distance(in, place); distance < least)
		{
			least = distance;
			nearest = in;
		}
	}
	return nearest;
}


// By what each room about the listener has of them, as they were last held.
void Rooms::FindStructure(const entt::registry &scene)
{
	m_structure.reset();
	for (const Room &of : m_rooms)
	{
		if (of.structure == entt::null)
			continue;
		double share = 0.0;
		for (std::size_t room = 0; room < m_rooms.size(); ++room)
			if (m_rooms[room].structure == of.structure)
				share += m_holds[room].share;
		if (!(share > (m_structure ? double{m_structure->share} : 0.0)))
			continue;
		const std::string &name = scene.get<Scene::StructureComponent>(of.structure).sound;
		const auto sound = m_structures.find(name);
		if (sound != m_structures.end())
			m_structure = {of.structure, static_cast<float>(share), &sound->second};
		else if (m_unknownStructures.insert(name).second)
			Core::Log(
			    Core::Severity::Warning, kAudio, "A structure names '{}', which {} has not", name,
			    kStructureDirectory);
	}
}


std::optional<HeardStructure> Rooms::Structure() const
{
	return m_structure;
}


std::span<const HeardRoom> Rooms::At(const entt::registry &scene, const glm::dvec3 &place)
{
	LayBoxes(scene);
	JoinRooms();
	FindSounds();
	HangDoors();
	m_place = place;
	m_placeRoom = WalledRoomAt(place);
	m_legsFound = false;
	HoldAt(place);
	FindStructure(scene);
	std::swap(m_heard, m_before);
	m_heard.clear();
	for (std::size_t room = 0; room < m_rooms.size(); ++room)
	{
		const Hold &hold = m_holds[room];
		if (!(hold.Gain() > 0.0f))
			continue;
		HeardRoom &heard = m_heard.emplace_back(
		    m_rooms[room].sound->first, m_rooms[room].rings, static_cast<float>(hold.share));
		heard.id = m_rooms[room].id;
		heard.through = static_cast<float>(hold.through);
		if (hold.pDoor == nullptr)
			continue;

		// The square is about what the opening takes up of the way round the listener.
		heard.from = hold.pDoor->shape.middle;
		heard.around = static_cast<float>(std::max(hold.share, hold.through * hold.through));
	}
	const auto loudness = [this](const HeardRoom &room)
	{
		const bool kept = std::ranges::find(m_before, room.id, &HeardRoom::id) != m_before.end();
		return double{room.Gain() * room.sound.amount} * (kept ? kKept : 1.0);
	};
	std::ranges::sort(
	    m_heard, std::less{},
	    [&](const HeardRoom &room) { return std::tuple{-loudness(room), room.name, room.id}; });
	m_heard.resize(std::min(m_heard.size(), kRoomsHeard));

	m_listened.clear();
	for (HeardRoom &heard : m_heard)
	{
		const auto room =
		    static_cast<std::size_t>(std::ranges::find(m_rooms, heard.id, &Room::id) - m_rooms.begin());
		m_listened.push_back({room, NearestIn(room, place)});
		if (heard.share > 0.0f && m_rooms[room].walled)
			heard.walls = WallsAt(room, place);
	}
	return m_heard;
}


std::optional<RoomWay> Rooms::WayFrom(const glm::dvec3 &sound, std::uint64_t before)
{
	if (m_heard.empty())
		return std::nullopt;
	HoldAt(sound);
	std::optional<RoomWay> way;
	double loudest = 0.0;
	for (std::size_t room = 0; room < m_heard.size(); ++room)
	{
		const HeardRoom &heard = m_heard[room];
		const float gain = m_holds[m_listened[room].room].Gain();
		const double loudness =
		    double{gain * heard.Gain() * heard.sound.amount} * (heard.id == before ? kKept : 1.0);
		if (!(loudness > loudest))
			continue;
		loudest = loudness;
		way = RoomWay{.room = room, .gain = gain};
	}
	if (way)
	{
		const Listened &listened = m_listened[way->room];
		way->within = static_cast<float>(m_holds[listened.room].share);
		way->metres = glm::distance(NearestIn(listened.room, sound), listened.place);
	}
	return way;
}
} // namespace Jettison::Audio
