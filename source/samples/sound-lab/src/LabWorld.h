#pragma once

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <string>

#include <jettison/host/Session.h>

namespace Jettison::SoundLab
{
// A person's capsule, by its middle: how high that is over the feet, and how high the eyes, in metres.
inline constexpr float kWalkerRadius = 0.2f;
inline constexpr float kWalkerHalfHeight = 0.65f;
inline constexpr double kWalkerMiddle = 0.85;
inline constexpr double kWalkerEyes = 1.65;

// A door's leaf, by its place in Doors(): how far open it is, from 0 to 1, and how far it is on its way
// to be. Shown in snapshots.
struct Leaf
{
	std::uint32_t door{0};
	double open{0.0};
	double toOpen{0.0};

	bool operator==(const Leaf &) const = default;
};

// The bodies of Slabs(), by their places there.
struct Shell
{
	std::uint32_t slab{0};

	bool operator==(const Shell &) const = default;
};

struct MoveDoor
{
	std::uint32_t door{0};
	double open{0.0};
};

// Puts the walker's feet at a place.
struct PutWalker
{
	glm::dvec3 feet{0.0};
};

// What a room's walls, floor and ceiling are of from the next step, by the names of defs/surfaces,
// which is what is asked of what stands before a sound.
struct LineRoom
{
	std::string room;
	std::string walls;
	std::string floor;
	std::string ceiling;
};

// The lab's world: the rooms' shells, the doors, and one who walks.
class LabWorld final : public Host::Game
{
  public:
	void RegisterTypes() override;

	void LoadContent(
	    const Vfs::FileSystem &files, std::span<const Host::Package> packages,
	    Sim::DefinitionRegistry &definitions) override;

	void RegisterWorld(Sim::SimWorld &world, const Sim::DefinitionRegistry &definitions) override;

	void CreateInitialState(Sim::SimWorld &world) override;

  private:
	const Sim::DefinitionRegistry *m_pDefinitions{nullptr};
};

std::uint64_t LabFrame();

// Whether a room is of that already.
bool IsLined(const entt::registry &world, const LineRoom &lining);

entt::entity FindWalker(const entt::registry &world);
entt::entity FindLeaf(const entt::registry &world, std::size_t door);
} // namespace Jettison::SoundLab
