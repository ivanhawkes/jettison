#include <jettison/geometry/PoseDriver.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <stdexcept>

#include <jettison/core/Assert.h>

namespace Jettison::Geometry
{
namespace
{
// Two poses nearer than this, in degrees, are one authored twice.
constexpr double kLeastPoseDegrees = 1.0;

// How far a pose's kernel reaches, in radians: a quarter turn. The further, the nearer a hinge's
// weights come to straight lines between its poses; at this they are within 1% of them for poses 65
// degrees apart, and 32 poses a degree apart still solve with a pivot of a hundredth.
constexpr double kKernelRadius = std::numbers::pi / 2.0;


// The rotation as a point on the unit sphere. For a swing it is where the joint's +Y points, which is
// smooth everywhere, a half turn included, where a swing and a twist taken apart are not. For a twist
// it is the angle about +Y, on a circle; at a half turn's swing, which has no twist, none.
glm::dvec3 Place(PoseMeasure measure, const glm::quat &rotation)
{
	const glm::dquat q{rotation};
	if (measure == PoseMeasure::Swing)
		return glm::normalize(
		    glm::dvec3{
		        2.0 * (q.x * q.y - q.w * q.z), q.w * q.w - q.x * q.x + q.y * q.y - q.z * q.z,
		        2.0 * (q.y * q.z + q.w * q.x)});
	const double length = q.w * q.w + q.y * q.y;
	if (!(length > 0.0))
		return {1.0, 0.0, 0.0};
	return glm::dvec3{q.w * q.w - q.y * q.y, 2.0 * q.w * q.y, 0.0} / length;
}


double Angle(const glm::dvec3 &a, const glm::dvec3 &b)
{
	return std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b));
}


// The exponential of the angle is completely monotone, so positive definite on a sphere (Gneiting,
// "Strictly and non-strictly positive definite functions on spheres", Bernoulli 19(4), 2013), where a
// Gaussian of it need not be: distinct poses solve, 160 random sets of 32 a degree apart or more with
// no pivot under a hundredth. Along a hinge it lets only the poses either side of a rotation weigh
// there: a Gaussian's far one came back past the last pose, 4% of it 20 degrees past three poses 65
// apart.
double Kernel(const glm::dvec3 &a, const glm::dvec3 &b)
{
	return std::exp(-Angle(a, b) / kKernelRadius);
}
} // namespace


PoseSolver::PoseSolver(PoseMeasure measure, std::span<const glm::quat> rotations) : m_measure{measure}
{
	const std::size_t count = rotations.size();
	JETTISON_ASSERT(count >= 2 && count <= kMaxDriverPoses);
	for (const glm::quat &rotation : rotations)
		m_places.push_back(Place(measure, rotation));
	std::vector<double> kernel(count * count);
	m_inverse.assign(count * count, 0.0);
	for (std::size_t row = 0; row < count; ++row)
	{
		m_inverse[row * count + row] = 1.0;
		for (std::size_t column = 0; column < count; ++column)
		{
			if (column < row &&
			    Angle(m_places[row], m_places[column]) < glm::radians(kLeastPoseDegrees))
				throw std::runtime_error(
				    std::format(
				        "whose poses {} and {} are within {} degree of each other by its {}", column,
				        row, kLeastPoseDegrees, measure == PoseMeasure::Swing ? "swing" : "twist"));
			kernel[row * count + column] = Kernel(m_places[row], m_places[column]);
		}
	}

	// Gauss and Jordan's elimination, which needs no pivoting as the kernel is positive definite.
	for (std::size_t pivot = 0; pivot < count; ++pivot)
	{
		const double value = kernel[pivot * count + pivot];
		JETTISON_ASSERT(value > 0.0);
		for (std::size_t column = 0; column < count; ++column)
		{
			kernel[pivot * count + column] /= value;
			m_inverse[pivot * count + column] /= value;
		}
		for (std::size_t row = 0; row < count; ++row)
		{
			if (row == pivot)
				continue;
			const double factor = kernel[row * count + pivot];
			for (std::size_t column = 0; column < count; ++column)
			{
				kernel[row * count + column] -= factor * kernel[pivot * count + column];
				m_inverse[row * count + column] -= factor * m_inverse[pivot * count + column];
			}
		}
	}
}


void PoseSolver::Weigh(const glm::quat &rotation, std::span<float> weights) const
{
	const std::size_t count = m_places.size();
	JETTISON_ASSERT(weights.size() == count);
	const glm::dvec3 place = Place(m_measure, rotation);
	std::array<double, kMaxDriverPoses> kernel{};
	for (std::size_t pose = 0; pose < count; ++pose)
		kernel[pose] = Kernel(place, m_places[pose]);

	// Each pose's function, 1 at its own and 0 at every other, its undershoot cut off, so that their
	// shares are 0 to 1. One is always above 0: the kernels times the functions sum to a quadratic form
	// of a positive definite matrix.
	std::array<double, kMaxDriverPoses> shares{};
	double total = 0.0;
	for (std::size_t pose = 0; pose < count; ++pose)
	{
		double share = 0.0;
		for (std::size_t other = 0; other < count; ++other)
			share += m_inverse[pose * count + other] * kernel[other];
		shares[pose] = std::max(share, 0.0);
		total += shares[pose];
	}
	for (std::size_t pose = 0; pose < count; ++pose)
		weights[pose] = static_cast<float>(shares[pose] / total);
}
} // namespace Jettison::Geometry
