#include <doctest/doctest.h>

#include <glm/gtc/quaternion.hpp>

#include <jettison/math/Bounds.h>

using namespace Jettison::Math;


TEST_CASE("Bounds: a box's corners, by bit, carried by its axes")
{
	const DObb box{{10.0, 0.0, 0.0}, {1.0, 2.0, 3.0}, glm::dmat3{1.0}};
	const auto corners = Corners(box);
	CHECK(corners[0] == glm::dvec3{9.0, -2.0, -3.0});
	CHECK(corners[1] == glm::dvec3{11.0, -2.0, -3.0});
	CHECK(corners[6] == glm::dvec3{9.0, 2.0, 3.0});
	CHECK(corners[7] == glm::dvec3{11.0, 2.0, 3.0});

	// A quarter turn about Z takes the box's +X to the frame's +Y.
	const glm::dmat3 turned =
	    glm::mat3_cast(glm::angleAxis(glm::radians(90.0), glm::dvec3{0.0, 0.0, 1.0}));
	const glm::dvec3 corner = Corners(DObb{{0.0, 0.0, 0.0}, {1.0, 2.0, 3.0}, turned})[1];
	CHECK(corner.x == doctest::Approx(2.0));
	CHECK(corner.y == doctest::Approx(1.0));
	CHECK(corner.z == doctest::Approx(-3.0));
}
