#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <vector>

#include <jettison/animation/ClothFile.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/Rig.h>

namespace Jettison::Animation
{
// A round-ended rod: a part of the body, for cloth to lie on.
struct Capsule
{
	glm::vec3 from{0.0f};
	glm::vec3 to{0.0f};
	float radius{};
};

// How a garment hangs, in the model's space: each free vertex's place and speed, and what it is stepped
// from: where the skin had each of its vertices, and the body's capsules, on the frame before.
struct GarmentState
{
	std::vector<glm::vec3> positions;
	std::vector<glm::vec3> velocities;
	std::vector<glm::vec3> skinned;
	std::vector<Capsule> body;
};

// The garments an entity wears, one for each of its rig's (Rig::garments), and where in the scene it
// stood as they were last stepped. Presentation's: made by the scene's update for a model that has any,
// and in no save, no scene file and no hash.
struct GarmentsComponent
{
	std::vector<GarmentState> garments;
	glm::dmat4 world{1.0};

	// The version of the model file they were made for (Rig::source); another starts them again.
	std::uint64_t source{0};
};

// The wearer's garments stepped through seconds of its motion, from where its last step left them to
// the pose its skeleton has and world, its transform in the scene, whose +Y is up; and each one's
// vertices written as its mesh's joints, after its skin's own (Geometry::Garment). cloths is each
// garment's, null for one whose file is not in, which stays as the skin has it. A wearer who is moved
// faster than anyone runs takes the garments along as they hang.
//
// Position based, in small steps of one pass each, after Macklin and others' "Small Steps in Physics
// Simulation" (2019): what is held and the body's capsules go from where they were to where they are
// step by step, so a fast leg pushes the cloth and does not pass it. The same to the bit for the same
// motion on any thread.
void StepGarments(
    const Rig &rig, std::span<const Cloth *const> cloths, const glm::dmat4 &world, float seconds,
    SkeletonComponent &skeleton, GarmentsComponent &worn);
} // namespace Jettison::Animation
