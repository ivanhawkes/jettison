#include <jettison/geometry/PoseDriver.h>

#include <doctest/doctest.h>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace Jettison::Geometry;

namespace
{
// A turn of the joint about its own axis.
glm::quat Turn(float degrees, const glm::vec3 &axis)
{
	return glm::angleAxis(glm::radians(degrees), glm::normalize(axis));
}


std::vector<float> Weigh(const PoseSolver &solver, std::size_t poses, const glm::quat &rotation)
{
	std::vector<float> weights(poses);
	solver.Weigh(rotation, weights);
	return weights;
}

constexpr glm::vec3 kX{1.0f, 0.0f, 0.0f};
constexpr glm::vec3 kY{0.0f, 1.0f, 0.0f};
constexpr glm::vec3 kZ{0.0f, 0.0f, 1.0f};
} // namespace


TEST_CASE("PoseSolver: a pose's rotation gives that pose alone, whatever the poses' spacing")
{
	const std::vector<glm::quat> shoulder{Turn(0, kX),   Turn(45, kX),        Turn(90, kX),
	                                      Turn(-60, kX), Turn(70, kZ),        Turn(-50, kZ),
	                                      Turn(150, kX), Turn(75, {1, 0, 1}), Turn(5, {1, 0, -1})};
	const std::vector<glm::quat> roll{Turn(0, kY), Turn(80, kY), Turn(-80, kY), Turn(170, kY)};
	for (const auto &[measure, poses] :
	     {std::pair{PoseMeasure::Swing, shoulder}, std::pair{PoseMeasure::Twist, roll}})
	{
		const PoseSolver solver{measure, poses};
		for (std::size_t pose = 0; pose < poses.size(); ++pose)
			for (const float sign : {1.0f, -1.0f})
			{
				CAPTURE(pose);
				const std::vector<float> weights = Weigh(solver, poses.size(), sign * poses[pose]);
				for (std::size_t other = 0; other < poses.size(); ++other)
				{
					CAPTURE(other);
					CHECK(weights[other] == doctest::Approx(other == pose ? 1.0f : 0.0f).epsilon(1e-6));
				}
			}
	}
}


TEST_CASE(
    "PoseSolver: along a hinge the poses either side share the rotation, and the last holds past it")
{
	// Poses at 0, 20 and 130 degrees, their spacing uneven. By hand, x of the way through d radians:
	// the further's share is sinh(x d / r) / (sinh(x d / r) + sinh((1 - x) d / r)), r a quarter turn.
	const PoseSolver solver{PoseMeasure::Swing, std::vector{Turn(0, kX), Turn(20, kX), Turn(130, kX)}};
	for (const float degrees :
	     {-50.0f, -5.0f, 5.0f, 10.0f, 18.0f, 32.5f, 75.0f, 110.0f, 129.0f, 175.0f})
	{
		CAPTURE(degrees);
		const std::size_t low = degrees < 20.0f ? 0 : 1;
		const double from = low == 0 ? 0.0 : 20.0;
		const double to = low == 0 ? 20.0 : 130.0;
		const double at = std::clamp(static_cast<double>(degrees), from, to);
		const double further = std::sinh((at - from) / 90.0);
		const double nearer = std::sinh((to - at) / 90.0);
		std::vector<double> expected(3, 0.0);
		expected[low] = nearer / (further + nearer);
		expected[low + 1] = further / (further + nearer);
		const std::vector<float> weights = Weigh(solver, 3, Turn(degrees, kX));
		for (std::size_t pose = 0; pose < 3; ++pose)
			CHECK(weights[pose] == doctest::Approx(expected[pose]).epsilon(1e-6));
	}
}


TEST_CASE("PoseSolver: the weights are bounded, sum to 1 and move evenly between and past the poses")
{
	const std::vector<glm::quat> poses{Turn(0, kX),  Turn(40, kX),  Turn(120, kX),
	                                   Turn(60, kZ), Turn(-60, kZ), Turn(4, kZ)};
	for (const PoseMeasure measure : {PoseMeasure::Swing, PoseMeasure::Twist})
	{
		std::vector<glm::quat> given = poses;
		if (measure == PoseMeasure::Twist)
			given = {Turn(-120, kY), Turn(-50, kY), Turn(0, kY), Turn(6, kY), Turn(110, kY)};
		const PoseSolver solver{measure, given};
		for (const glm::vec3 &axis : {kX, kY, kZ, glm::vec3{1, 2, -1}, glm::vec3{-1, 0.1f, 3}})
		{
			// A whole turn, but near a swing of a half turn, where a twist is undefined.
			std::vector<float> before;
			for (int step = 0; step <= 3600; ++step)
			{
				const glm::quat rotation = Turn(static_cast<float>(step) * 0.1f, axis);
				if (measure == PoseMeasure::Twist && std::hypot(rotation.w, rotation.y) < 0.2f)
				{
					before.clear();
					continue;
				}
				const std::vector<float> weights = Weigh(solver, given.size(), rotation);
				CHECK(std::accumulate(weights.begin(), weights.end(), 0.0f) == doctest::Approx(1.0f));
				CHECK(std::ranges::min(weights) >= 0.0f);
				CHECK(std::ranges::max(weights) <= 1.0f);
				for (std::size_t pose = 0; pose < before.size(); ++pose)
					CHECK(std::abs(weights[pose] - before[pose]) < 0.05f);
				before = weights;
			}
		}
	}
}


TEST_CASE("PoseSolver: a swing does not see the joint's roll, nor a twist its swing")
{
	const std::vector<glm::quat> bends{Turn(0, kX), Turn(90, kX)};
	const PoseSolver swing{PoseMeasure::Swing, bends};
	const std::vector<glm::quat> rolls{Turn(0, kY), Turn(90, kY)};
	const PoseSolver twist{PoseMeasure::Twist, rolls};
	for (const float other : {-150.0f, -40.0f, 25.0f, 100.0f})
	{
		CAPTURE(other);
		const float half = Weigh(swing, 2, Turn(45, kX))[1];
		CHECK(Weigh(swing, 2, Turn(45, kX) * Turn(other, kY))[1] == doctest::Approx(half));
		const float rolled = Weigh(twist, 2, Turn(30, kY))[1];
		CHECK(Weigh(twist, 2, Turn(other, kX) * Turn(30, kY))[1] == doctest::Approx(rolled));
	}
}


TEST_CASE("PoseSolver: poses the measure cannot tell apart are refused, and any others solved")
{
	CHECK_THROWS_WITH_AS(
	    (PoseSolver{PoseMeasure::Swing, std::vector{Turn(0, kX), Turn(60, kX), Turn(60.5f, kX)}}),
	    "whose poses 1 and 2 are within 1 degree of each other by its swing", std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    (PoseSolver{PoseMeasure::Swing, std::vector{Turn(0, kX), Turn(60, kY)}}),
	    "whose poses 0 and 1 are within 1 degree of each other by its swing", std::runtime_error);
	CHECK_THROWS_WITH_AS(
	    (PoseSolver{PoseMeasure::Twist, std::vector{Turn(0, kX), Turn(60, kX)}}),
	    "whose poses 0 and 1 are within 1 degree of each other by its twist", std::runtime_error);

	// As many as a driver has, a degree and a bit apart, are solved, each still its own.
	std::vector<glm::quat> crowded;
	for (std::size_t pose = 0; pose < kMaxDriverPoses; ++pose)
		crowded.push_back(Turn(1.1f * static_cast<float>(pose), kX));
	const PoseSolver solver{PoseMeasure::Swing, crowded};
	for (std::size_t pose = 0; pose < crowded.size(); ++pose)
		CHECK(
		    Weigh(solver, crowded.size(), crowded[pose])[pose] == doctest::Approx(1.0f).epsilon(1e-6));
}
