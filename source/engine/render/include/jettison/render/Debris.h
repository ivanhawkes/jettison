#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <map>
#include <span>
#include <vector>

#include <jettison/render/FrameData.h>

namespace Jettison::Jobs
{
class WorkerPool;
}

namespace Jettison::Render
{
// Debris: particles that are small models (docs/rendering-effects.md, "Debris"). They are the GPU's,
// stepped and landed as any particle is, and read back once the frame that stepped them is done. Here
// each is told from the one before it in its slot, turned as it flies and laid flat where it lies, for
// the renderer to draw as it draws any other model. Nothing here touches the device.

struct DebrisChip
{
	// Which of all its emitter has made it is, and whether its slot holds one.
	std::uint32_t serial{0};
	bool alive{false};

	// In its emitter's frame; and how many metres across its model's bounds are.
	glm::vec3 position{0.0f};
	glm::quat turn{1.0f, 0.0f, 0.0f, 0.0f};
	float size{0.0f};

	// Which of its file's meshes it is, as a share of them.
	float which{0.0f};

	// Once it lies: the surface's normal, how far over the surface it was laid, and how much of the way
	// it has gone from there to lying flat, from 0 to 1.
	glm::vec3 normal{0.0f};
	float height{0.0f};
	float settled{0.0f};

	// Whether the last step left it lying just as it was, as the next would.
	bool atRest{false};
};

// An emitter whose slots were read back: as the GPU was told of it then, and what its particles are.
struct DebrisRead
{
	std::uint64_t key{0};
	GpuEmitter gpu;
	float tumble{0.0f};
	float sizeJitter{0.0f};
};

class DebrisChips
{
  public:
	// Moves the chips on to the emitters read, whose slots are one after another in particles. Those of
	// an emitter that is not among them go. Each chip is moved on by itself, on the workers.
	void Update(
	    std::span<const DebrisRead> reads, std::span<const GpuParticle> particles,
	    Jobs::WorkerPool &workers);

	// An emitter's, one a slot.
	std::span<const DebrisChip> Of(std::uint64_t key) const;

	void Clear()
	{
		m_emitters.clear();
	}

  private:
	std::map<std::uint64_t, std::vector<DebrisChip>> m_emitters;
};
} // namespace Jettison::Render
