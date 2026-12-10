#include <jettison/math/Intersect.h>

#include <doctest/doctest.h>

#include <glm/gtc/quaternion.hpp>

#include <limits>

using namespace Jettison::Math;


TEST_CASE("Intersects: boxes overlap when they share a point, faces included")
{
	const DAabb a{{0.0, 0.0, 0.0}, {1.0, 1.0, 1.0}};
	CHECK(Intersects(a, DAabb{{0.5, 0.5, 0.5}, {2.0, 2.0, 2.0}}));
	CHECK(Intersects(a, DAabb{{1.0, 0.0, 0.0}, {2.0, 1.0, 1.0}}));
	CHECK_FALSE(Intersects(a, DAabb{{1.5, 0.0, 0.0}, {2.0, 1.0, 1.0}}));
	CHECK_FALSE(Intersects(a, DAabb{{0.0, 0.0, -3.0}, {1.0, 1.0, -2.0}}));
}


TEST_CASE("Intersects: a sphere is kept unless wholly outside one plane of the frustum")
{
	// A box of planes about the origin, two units across, facing in.
	BasicFrustum<double, 4> frustum;
	frustum.planes = {
	    glm::dvec4{1.0, 0.0, 0.0, 1.0}, glm::dvec4{-1.0, 0.0, 0.0, 1.0}, glm::dvec4{0.0, 1.0, 0.0, 1.0},
	    glm::dvec4{0.0, -1.0, 0.0, 1.0}};
	CHECK(Intersects(frustum, DSphere{{0.0, 0.0, 0.0}, 0.1}));
	CHECK(Intersects(frustum, DSphere{{1.5, 0.0, 0.0}, 0.5}));
	CHECK_FALSE(Intersects(frustum, DSphere{{1.6, 0.0, 0.0}, 0.5}));

	// Outside near a corner but inside each plane: kept, conservatively.
	CHECK(Intersects(frustum, DSphere{{1.3, 1.3, 0.0}, 0.4}));
	const double nan = std::numeric_limits<double>::quiet_NaN();
	CHECK(Intersects(frustum, DSphere{{nan, 0.0, 0.0}, 0.1}));
}


TEST_CASE("Intersects: turned boxes, apart along a face's normal and along a cross of edges")
{
	const DObb unit{{0.0, 0.0, 0.0}, {1.0, 1.0, 1.0}, glm::dmat3{1.0}};
	CHECK(Intersects(unit, DObb{{1.9, 0.0, 0.0}, {1.0, 1.0, 1.0}, glm::dmat3{1.0}}));
	CHECK_FALSE(Intersects(unit, DObb{{2.1, 0.0, 0.0}, {1.0, 1.0, 1.0}, glm::dmat3{1.0}}));

	// Turned 45 degrees about Z, its edge reaches sqrt(2) along X.
	const glm::dmat3 turned =
	    glm::mat3_cast(glm::angleAxis(glm::radians(45.0), glm::dvec3{0.0, 0.0, 1.0}));
	CHECK(Intersects(unit, DObb{{2.3, 0.0, 0.0}, {1.0, 1.0, 1.0}, turned}));
	CHECK_FALSE(Intersects(unit, DObb{{2.5, 0.0, 0.0}, {1.0, 1.0, 1.0}, turned}));

	// Off the origin, with unequal half extents.
	const DObb slab{{10.0, 5.0, 0.0}, {4.0, 0.5, 2.0}, glm::dmat3{1.0}};
	CHECK(Intersects(slab, DObb{{14.5, 5.0, 0.0}, {1.0, 1.0, 1.0}, glm::dmat3{1.0}}));
	CHECK_FALSE(Intersects(slab, DObb{{10.0, 6.6, 0.0}, {1.0, 1.0, 1.0}, glm::dmat3{1.0}}));

	// Two edges crossed at right angles, apart only along their cross: each box turned 45 degrees,
	// one about Z and one about X, so no face separates them.
	const glm::dmat3 aboutX =
	    glm::mat3_cast(glm::angleAxis(glm::radians(45.0), glm::dvec3{1.0, 0.0, 0.0}));
	const DObb ridge{{0.0, 0.0, 0.0}, {1.0, 1.0, 1.0}, turned};
	CHECK_FALSE(Intersects(ridge, DObb{{2.0, 2.0, 0.0}, {1.0, 1.0, 1.0}, aboutX}));
}
