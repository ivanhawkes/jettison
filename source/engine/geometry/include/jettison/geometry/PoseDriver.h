#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Jettison::Geometry
{
// The most poses a driver has: a ball's directions at every 45 degrees are 26, with a few more.
inline constexpr std::size_t kMaxDriverPoses = 32;

// What of a joint's turn from its rest a driver measures, about the joint's own +Y, along which Blender
// lays a bone: where the bone points, whatever its roll, or its roll alone.
enum class PoseMeasure : std::uint8_t
{
	Swing,
	Twist
};

// How much of each of a driver's poses a rotation is, by radial basis functions solved once from the
// poses (docs/characters.md, "Correctives driven by the pose").
class PoseSolver
{
  public:
	PoseSolver() = default;

	// The poses' rotations, from 2 to kMaxDriverPoses, of any length but none. Throws
	// std::runtime_error saying which, and no file, for two poses within a degree of each other by the
	// measure, which no weights would hold apart.
	PoseSolver(PoseMeasure measure, std::span<const glm::quat> rotations);

	// Each pose's weight, as many as the solver has poses: 0 to 1 and 1 together, and at a pose that
	// pose's alone. Along a hinge the poses either side of the rotation share it, all but evenly, and
	// past the last it has it alone, until the first is nearer the other way round. The same to the bit
	// for the same rotation, on any thread.
	void Weigh(const glm::quat &rotation, std::span<float> weights) const;

  private:
	PoseMeasure m_measure{PoseMeasure::Swing};

	// Where each pose is by the measure, on the unit sphere.
	std::vector<glm::dvec3> m_places;

	// The inverse of the kernel between each two poses, a row a pose.
	std::vector<double> m_inverse;
};

// The weight a driver's pose gives a shape of the mesh's.
struct DriverShape
{
	std::string shape;
	float weight{};

	// Its place among the mesh's targets, as GltfFile finds it.
	std::size_t target{};
};

// The joint's rotation from its rest, in its rest's own axes, as Blender's pose bone has it, and the
// shapes it weighs; one it leaves out that another of the driver's poses weighs is 0.
struct DriverPose
{
	glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
	std::vector<DriverShape> shapes;
};

// Shapes of a mesh's weighed by how a joint is turned: a corrective, which a pose the engine makes then
// carries.
struct PoseDriver
{
	std::string joint;
	PoseMeasure measure{PoseMeasure::Swing};
	std::vector<DriverPose> poses;

	// As GltfFile finds them: the node the joint names, the targets its poses weigh, in order, and its
	// poses solved.
	std::size_t node{};
	std::vector<std::size_t> targets;
	PoseSolver solver;
};
} // namespace Jettison::Geometry
