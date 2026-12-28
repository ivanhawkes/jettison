#include <jettison/audio/Rooms.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <stdexcept>
#include <tuple>

#include <glm/glm.hpp>

#include <jettison/core/Log.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/scene/Components.h>
#include <jettison/sim/DefinitionRegistry.h>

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


// The metres from a place to a box from -1 to 1 on each of the world's axes, 0 within it.
double DistanceTo(const glm::dmat4 &world, const glm::dvec3 &sides, const glm::dvec3 &place)
{
	const glm::dvec3 local{glm::inverse(world) * glm::dvec4{place, 1.0}};
	return glm::length(glm::max(glm::abs(local) - 1.0, 0.0) * sides);
}
} // namespace


void RegisterRooms()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<RoomSound>("Audio.RoomSound")
		    .Field<&RoomSound::seconds>("seconds", Attribute::Saved)
		    .Field<&RoomSound::bright>("bright", Attribute::Saved)
		    .Field<&RoomSound::low>("low", Attribute::Saved)
		    .Field<&RoomSound::amount>("amount", Attribute::Saved)
		    .Field<&RoomSound::across>("across", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


Rooms::Rooms(const Sim::DefinitionRegistry &definitions)
{
	for (const std::string &name : definitions.Names<RoomSound>())
	{
		const RoomSound &sound = *definitions.Find<RoomSound>(name);
		if (const std::string problem = ProblemOf(sound); !problem.empty())
			throw std::runtime_error(std::format("{}/{}: {}", kRoomDirectory, name, problem));
		m_sounds.emplace(name, sound);
	}
}


std::span<const HeardRoom> Rooms::At(const entt::registry &scene, const glm::dvec3 &place)
{
	m_boxes.clear();
	for (const auto [entity, room, world] :
	     scene.view<const Scene::RoomComponent, const Scene::WorldTransformComponent>().each())
	{
		const auto sound = m_sounds.find(room.sound);
		if (sound == m_sounds.end())
		{
			if (m_unknown.insert(room.sound).second)
				Core::Log(
				    Core::Severity::Warning, kAudio, "A room names '{}', which {} has not", room.sound,
				    kRoomDirectory);
			continue;
		}
		const glm::dvec3 sides{
		    glm::length(glm::dvec3{world.matrix[0]}), glm::length(glm::dvec3{world.matrix[1]}),
		    glm::length(glm::dvec3{world.matrix[2]})};
		const double volume = sides.x * sides.y * sides.z;
		if (!(volume > 0.0) || !std::isfinite(volume))
			continue;
		const double outside = DistanceTo(world.matrix, sides, place);
		const double edge = room.edge;
		const double within = outside <= 0.0 ? 1.0 : outside < edge ? 1.0 - outside / edge : 0.0;
		if (within > 0.0)
			m_boxes.push_back({volume, within, sound});
	}
	std::ranges::sort(m_boxes, {}, &Box::volume);

	m_heard.clear();
	double left = 1.0;
	for (auto first = m_boxes.begin(); first != m_boxes.end() && left > 0.0;)
	{
		const auto last =
		    std::ranges::upper_bound(first, m_boxes.end(), first->volume * kSameSize, {}, &Box::volume);
		double asked = 0.0;
		for (auto box = first; box != last; ++box)
			asked += box->within;
		const double share = left / std::max(asked, 1.0);
		for (; first != last; ++first)
		{
			const auto &[name, sound] = *first->sound;
			auto heard = std::ranges::find(m_heard, name, &HeardRoom::name);
			if (heard == m_heard.end())
				heard = m_heard.insert(heard, {name, sound, 0.0f});
			heard->share += static_cast<float>(first->within * share);
		}
		left -= share * asked;
	}
	std::ranges::sort(
	    m_heard, std::less{}, [](const HeardRoom &room) { return std::pair{-room.share, room.name}; });
	return m_heard;
}
} // namespace Jettison::Audio
