#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <optional>
#include <string_view>

namespace Jettison::Physics
{
class SnapshotPicker;
}
namespace Jettison::Sim
{
struct Snapshot;
}

namespace Jettison::App
{
// What stands between the listener and a sound (Audio::Obstructed), from the bodies as the frame draws
// them: a ray from one to the other through the two newest snapshots (Physics::SnapshotPicker), which
// reads no simulation state. Any body it meets first but the sound's own does, whatever its size, and
// sensors none; the body the listener is in or follows is passed through. A sound within a decimetre
// of a surface is on it, not behind it. It says the surface of what does, empty where its shape names
// none, the picker's while it lives, or nothing where nothing does.
//
// Each asking is one ray, tested against every body of the frame.
struct Obstruction
{
	const Physics::SnapshotPicker &picker;
	const Sim::Snapshot &previous;
	const Sim::Snapshot &current;
	double alpha;

	// The frame the bodies, the listener and the sound are in (Sim::InFrame).
	std::uint64_t frame;
	entt::entity listenerBody;

	std::optional<std::string_view> operator()(
	    const glm::dvec3 &listener, const glm::dvec3 &sound, entt::entity emitter) const;
};
} // namespace Jettison::App
