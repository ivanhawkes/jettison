#pragma once

#include <entt/entity/entity.hpp>
#include <entt/entity/fwd.hpp>
#include <glm/glm.hpp>

#include <cstddef>

#include <jettison/scene/Components.h>

namespace Jettison::Scene
{

// How many decals put down in play stay, unless LayDecal is told otherwise. A best guess: a fight's
// marks on one room, at a cost by the pixel and not by the decal (docs/rendering.md, "Decals").
inline constexpr std::size_t kMostLaidDecals = 256;

// Puts a decal down in play, as where a shot lands: on a point of a surface facing along the normal,
// both in the scene's space, as far as half the size each way across it, up it and off it, and turned
// about the normal by that angle in radians. It is a child of what it is put on, whose scale is to be
// even, and goes where that goes; of nothing for null. On what moves, keep it shallow: it marks
// whatever else comes into its box. Returns the entity, which is no part of the scene's file.
//
// Where that makes more than the most, the oldest goes, over kLaidDecalFade seconds.
entt::entity LayDecal(
    entt::registry &registry, entt::entity onto, const DecalComponent &decal, const glm::dvec3 &point,
    const glm::dvec3 &normal, const glm::vec3 &half, float turn = 0.0f,
    std::size_t most = kMostLaidDecals);

// The seconds a decal put down in play goes over.
inline constexpr float kLaidDecalFade = 3.0f;

// Fades those that are going, and destroys what has gone: SceneUpdateSystem's, each frame.
void FadeLaidDecals(entt::registry &registry, float seconds);

} // namespace Jettison::Scene
