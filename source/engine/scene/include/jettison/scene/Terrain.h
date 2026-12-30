#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <memory>
#include <optional>

#include <jettison/geometry/Terrain.h>

namespace Jettison::Resource
{
class ResourceManager;
}

namespace Jettison::Scene
{
class Scene;

// How near a cluster of a terrain is to the camera, in metres to its nearest point, when what is drawn
// on it near is loaded, and when that is drawn (docs/terrain.md, "Clusters"): 16 clusters of 1,024 m at
// most are loaded, and 9 drawn. Each is let go once it is kClusterSlack further than that, so that one
// at the very distance does not come and go.
inline constexpr double kClusterLoadDistance = 1'250.0;
inline constexpr double kClusterDrawDistance = 1'000.0;
inline constexpr double kClusterSlack = 20.0;

// How much of the groups on their way in a frame makes, in the steps of Scene::ContinueGroup: 256
// parts, under a millisecond, so a group of 20,000 takes 79 frames of the 5 s it is loaded ahead at 50
// m/s.
inline constexpr std::size_t kGroupStepsAFrame = 512;

// A terrain drawn, on the entity its clusters are under.
struct TerrainComponent
{
	Geometry::TerrainIndex index;

	// Its heights for the shadows of far hills (docs/rendering.md, "Shadows of far hills"), null where
	// the index has none. Shared with the renderer, which tells one terrain from another by it.
	std::shared_ptr<const Geometry::TerrainRelief> relief{};
};

// A cluster of the terrain it is under, on the entity of its far model (StandInComponent).
struct TerrainClusterComponent
{
	// Its place in the index.
	std::size_t cluster{0};

	// Its tiles and its groups were asked for, whether or not they could be loaded.
	bool loaded{false};

	// They are all under it, so its far model may give way as their models are in.
	bool whole{false};
};

// Draws a terrain, its origin placed there: an entity a cluster, with its far model, under the one
// returned, and what is near the camera under those (StreamTerrain). They are built rather than
// authored, so the scene writer leaves them out; Scene::DestroyTree takes the terrain away.
entt::entity AddTerrain(
    Scene &scene, const Geometry::TerrainIndex &index, Resource::ResourceManager &resources,
    const glm::dvec3 &origin = glm::dvec3{0.0});

// Has the ground about a place made ready, as it is about a traveller's camera, a share a frame, and
// returns whether it is: whether the camera would find every cluster near it whole there. For whoever
// is about to move the camera at once: a game before it moves its player, called each frame until it
// has, as what is not asked for again by the next StreamTerrain but one is let go. The models load as
// any do, which the resource manager's Loading tells. Where loads are settled a place is always ready,
// as all of it is placed at once when the camera is there.
bool ReadyTerrain(Scene &scene, const Resource::ResourceManager &resources, const glm::dvec3 &place);

// Brings in the tiles and the groups of each cluster near the camera, or near a place asked for since
// the last call (ReadyTerrain), nearest first, and lets go those of the ones it has left, of every
// terrain in the scene. A tile that cannot be loaded leaves its
// cluster's far model drawn, and is reported by the resource manager; so does a group, which is logged
// here. Nothing in the simulation can tell. Called each frame, once the camera is placed.
//
// The groups are read beside the frame and made kGroupStepsAFrame a frame, a cluster at a time in the
// order they were asked for, so the entities come in the same order however fast they are read. They
// are placed at once where the resources settle their loads, whose frames are to be the same every run,
// and for a cluster first asked for when it is already to be drawn: a scene's first frame, or a cut's.
// So is what is left to make of one asked for ahead when the camera is there. Until then, where loads
// are settled, one asked for ahead is only read.
//
// With a second camera, that of the window's other half, near is near either.
void StreamTerrain(
    Scene &scene, Resource::ResourceManager &resources, const glm::dvec3 &camera,
    const std::optional<glm::dvec3> &second = std::nullopt);
} // namespace Jettison::Scene
