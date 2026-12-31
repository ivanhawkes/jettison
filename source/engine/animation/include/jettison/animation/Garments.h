#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

#include <jettison/animation/ClothFile.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/Rig.h>

namespace Jettison::Animation
{
// How a garment hangs, in the model's space: each free vertex's place and speed, and what it is stepped
// from: where the skin had each of its vertices, and the body's rods, on the frame before.
struct GarmentState
{
	std::vector<glm::vec3> positions;
	std::vector<glm::vec3> velocities;
	std::vector<glm::vec3> skinned;
	std::vector<Rod> body;
};

// The garments an entity wears, one for each of its rig's (Rig::garments), and where in the scene it
// stood as they were last stepped. Presentation's: made by the scene's update for a model that has any,
// and in no save, no scene file and no hash.
struct GarmentsComponent
{
	std::vector<GarmentState> garments;
	glm::dmat4 world{1.0};

	// How fast it went then, by its own axes and scale, and whether it was put somewhere else.
	glm::dvec3 speed{0.0};
	bool jumped{false};

	// How much of how they hang is drawn, the rest being as the skin has them: 1 close up, 0 far off.
	float share{1.0f};

	// The seconds gone since they were last stepped, in which SkinGarments had them.
	float waited{0.0f};

	// The version of the model file they were made for (Rig::source); another starts them again.
	std::uint64_t source{0};
};

// How fast the air goes at a place in the scene, in metres a second.
using SceneAir = std::function<glm::vec3(const glm::dvec3 &)>;

// The wearer's garments stepped through seconds of its motion, from where its last step left them to
// the pose its skeleton has and world, its transform in the scene, whose +Y is up; and each one's
// vertices written as its mesh's joints, after its skin's own (Geometry::Garment). cloths is each
// garment's, null for one whose file is not in, which stays as the skin has it. A wearer who is put
// somewhere else, or turned about, from one frame to the next takes the garments along as they hang.
// air blows on them; empty, it is still.
//
// Position based, in small steps of one pass each, after Macklin and others' "Small Steps in Physics
// Simulation" (2019): what is held and the body's rods go from where they were to where they are
// step by step, so a fast leg pushes the cloth and does not pass it. The same to the bit for the same
// motion on any thread.
void StepGarments(
    const Rig &rig, std::span<const Cloth *const> cloths, const glm::dmat4 &world, float seconds,
    SkeletonComponent &skeleton, GarmentsComponent &worn, const SceneAir &air = {});

// The garments as the skin has them through seconds, for a wearer far off: nothing is stepped, and how
// they hung is kept for when they are.
void SkinGarments(const Rig &rig, float seconds, SkeletonComponent &skeleton, GarmentsComponent &worn);
} // namespace Jettison::Animation
