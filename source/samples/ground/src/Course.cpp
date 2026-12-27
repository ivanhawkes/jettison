#include "Course.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

#include <jettison/physics/Components.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/scene/Components.h>
#include <jettison/scene/Shape.h>
#include <jettison/sim/Order.h>
#include <jettison/sim/Snapshot.h>

#include "Ground.h"

namespace Jettison::Sample
{
namespace
{
constexpr std::string_view kPost = "post";
constexpr std::string_view kCone = "cone";
constexpr std::string_view kKerb = "kerb";
constexpr std::string_view kHump = "hump";
constexpr std::string_view kRamp = "ramp-up";
constexpr std::string_view kBanked = "bank";
constexpr std::string_view kTower = "tower";
constexpr std::string_view kHall = "hall";

constexpr float kHumpRadius = 2.0f;

// A shape its pieces share: a box by half its sides, or a cylinder along Y by its radius, half its
// height and its radius again, as a scene scales one.
struct CourseShape
{
	std::string_view name;
	Scene::Shape shape;
	glm::vec3 size;
};

constexpr std::array<CourseShape, 8> kShapes{{
    {kPost, Scene::Shape::Cylinder, {0.08f, 0.5f, 0.08f}},
    {kCone, Scene::Shape::Cylinder, {0.18f, 0.3f, 0.18f}},
    {kKerb, Scene::Shape::Box, {0.3f, kKerbHeight / 2.0f, 6.0f}},
    {kHump, Scene::Shape::Cylinder, {kHumpRadius, 1.5f, kHumpRadius}},
    {kRamp, Scene::Shape::Box, {1.5f, 0.15f, 2.0f}},
    {kBanked, Scene::Shape::Box, {4.0f, 1.5f, 14.0f}},
    {kTower, Scene::Shape::Box, {5.0f, 12.0f, 5.0f}},
    {kHall, Scene::Shape::Box, {14.0f, 5.0f, 6.0f}},
}};

// Beside the straight ahead of the start, on its right: a post every 10 m, of two colours in turn, with
// 1 m of it over the ground, too low to stand between the rover and someone at the roadside.
constexpr double kStraight = 5.0;
constexpr int kPosts = 18;
constexpr double kPostSpacing = 10.0;

// The slalom's line, its first cone and the distance between them: room to weave at 6 m/s.
constexpr double kSlalom = 14.0;
constexpr double kFirstCone = -20.0;
constexpr int kCones = 7;
constexpr double kConeSpacing = 12.0;
constexpr float kConeMass = 3.0f;

// The kerb, under the left wheels alone of a rover driven along the humps' line; the humps, 10 cm high;
// and the ramp, up which it drives to drop off the end, 10 degrees and 70 cm.
constexpr double kKerbMiddle = -26.0;
constexpr double kUnderLeft = 0.95;
constexpr int kHumpCount = 6;
constexpr double kHumpSpacing = 3.0;
constexpr double kHumpHeight = 0.1;
constexpr double kRampMiddle = -85.0;
constexpr float kRampSlope = 0.174533f;

constexpr glm::vec3 kOrange{0.9f, 0.35f, 0.05f};
constexpr glm::vec3 kWhite{0.85f, 0.85f, 0.85f};
constexpr glm::vec3 kYellow{0.85f, 0.7f, 0.1f};
constexpr glm::vec3 kRed{0.7f, 0.12f, 0.1f};
constexpr glm::vec3 kBlue{0.15f, 0.3f, 0.7f};
constexpr glm::vec3 kGreen{0.15f, 0.5f, 0.25f};
constexpr glm::vec3 kBankColour{0.6f, 1.0f, 0.65f};

// A circle painted on the ground, which nothing meets.
struct CourseCircle
{
	glm::dvec3 centre;
	float radius;
	glm::vec3 colour;
};

constexpr glm::dvec3 kCircles{75.0, 0.0, -60.0};

// Held at 7 and at 10 m/s, each circle takes 5 m/s², where a full turn takes 6.
constexpr std::array<CourseCircle, 2> kPainted{{
    {kCircles, 10.0f, kYellow},
    {kCircles, 20.0f, kWhite},
}};

// A painted line's width, and how far over the ground it is drawn, so the two do not flicker through
// one another.
constexpr float kLineWidth = 0.15f;
constexpr double kPaintLift = 0.01;

// The ground's grid (materials/ground-grid.material.yaml).
constexpr std::string_view kGridMaterial = "materials/ground-grid.material.yaml";


// How high the middle of a box is whose top, tilted, starts at the ground: half its thickness, half its
// length up the slope, and the slope.
double TiltedHeight(float thickness, float length, float slope)
{
	return double{length} * std::sin(double{slope}) - double{thickness} * std::cos(double{slope});
}


const CourseShape &ShapeNamed(std::string_view name)
{
	return *std::ranges::find(kShapes, name, &CourseShape::name);
}


std::vector<CoursePiece> MakePieces()
{
	std::vector<CoursePiece> pieces;
	for (int post = 1; post <= kPosts; ++post)
		pieces.push_back(
		    {kPost,
		     {kStraight, double{ShapeNamed(kPost).size.y}, -kPostSpacing * post},
		     {},
		     post % 2 == 0 ? kWhite : kOrange});
	for (int cone = 0; cone < kCones; ++cone)
		pieces.push_back(
		    {.shape = kCone,
		     .centre = {kSlalom, double{ShapeNamed(kCone).size.y}, kFirstCone - kConeSpacing * cone},
		     .colour = cone % 2 == 0 ? kOrange : kYellow,
		     .mass = kConeMass});
	pieces.push_back(
	    {kKerb, {kHumps.x - kUnderLeft, double{ShapeNamed(kKerb).size.y}, kKerbMiddle}, {}, kWhite});
	for (int hump = 0; hump < kHumpCount; ++hump)
		pieces.push_back(
		    {kHump,
		     {kHumps.x, kHumpHeight - double{kHumpRadius},
		      kHumps.z + kHumpSpacing * (0.5 * (kHumpCount - 1) - hump)},
		     {0.0f, 0.0f, glm::half_pi<float>()},
		     kYellow,
		     true});
	const glm::vec3 &ramp = ShapeNamed(kRamp).size;
	pieces.push_back(
	    {kRamp,
	     {kHumps.x, TiltedHeight(ramp.y, ramp.z, kRampSlope), kRampMiddle},
	     {kRampSlope, 0.0f, 0.0f},
	     kOrange,
	     true});
	const glm::vec3 &bank = ShapeNamed(kBanked).size;
	pieces.push_back(
	    {kBanked,
	     {kBank.x, TiltedHeight(bank.y, bank.x, kBankSlope), kBank.z},
	     {0.0f, 0.0f, kBankSlope},
	     kBankColour,
	     true});
	const double tower = double{ShapeNamed(kTower).size.y};
	const double hall = double{ShapeNamed(kHall).size.y};
	pieces.push_back({kTower, {-60.0, tower, -185.0}, {}, kRed});
	pieces.push_back({kHall, {55.0, hall, -190.0}, {}, kBlue});
	pieces.push_back({kTower, {185.0, tower, -80.0}, {}, kYellow});
	pieces.push_back({kHall, {-180.0, hall, -70.0}, {}, kGreen});
	pieces.push_back({kTower, {-150.0, tower, 175.0}, {}, kBlue});
	pieces.push_back({kHall, {150.0, hall, 185.0}, {}, kRed});
	return pieces;
}


glm::dquat Turned(const glm::vec3 &turn)
{
	return glm::angleAxis(double{turn.x}, glm::dvec3{1.0, 0.0, 0.0}) *
	       glm::angleAxis(double{turn.y}, glm::dvec3{0.0, 1.0, 0.0}) *
	       glm::angleAxis(double{turn.z}, glm::dvec3{0.0, 0.0, 1.0});
}
} // namespace


const std::vector<CoursePiece> &CoursePieces()
{
	static const std::vector<CoursePiece> pieces = MakePieces();
	return pieces;
}


void DefineCourse(Physics::PhysicsWorld &physics)
{
	for (const CourseShape &shape : kShapes)
	{
		Physics::ShapeDefinition definition;
		if (shape.shape == Scene::Shape::Cylinder)
		{
			definition.kind = Physics::ShapeKind::Cylinder;
			definition.radius = shape.size.x;
			definition.halfHeight = shape.size.y;
		}
		else
			definition.halfExtents = shape.size;
		physics.DefineShape(std::string{shape.name}, definition);
	}
}


void MakeCourse(entt::registry &world)
{
	for (const CoursePiece &piece : CoursePieces())
	{
		const entt::entity entity = world.create();
		world.emplace<Sim::Transform>(entity, Sim::Transform{piece.centre, Turned(piece.turn)});
		world.emplace<Sim::InFrame>(entity, GroundFrame());
		world.emplace<Physics::Body>(
		    entity, Physics::Body{
		                piece.mass > 0.0f ? Physics::BodyKind::Dynamic : Physics::BodyKind::Static,
		                std::string{piece.shape}, piece.mass});
	}
}


std::vector<entt::entity> DrawCourse(entt::registry &scene)
{
	std::vector<entt::entity> cones;
	const auto draw = [&scene](Scene::MeshComponent mesh, const Scene::TransformComponent &transform)
	{
		const entt::entity entity = scene.create();
		scene.emplace<Scene::BuiltComponent>(entity);
		scene.emplace<Scene::TransformComponent>(entity, transform);
		scene.emplace<Scene::MeshComponent>(entity, std::move(mesh));
		return entity;
	};
	for (const CoursePiece &piece : CoursePieces())
	{
		const CourseShape &shape = ShapeNamed(piece.shape);
		Scene::MeshComponent mesh;
		mesh.shape = shape.shape;
		mesh.color = piece.colour;
		if (piece.grid)
			mesh.material = kGridMaterial;
		const entt::entity drawn = draw(std::move(mesh), {piece.centre, piece.turn, shape.size});
		if (piece.mass > 0.0f)
		{
			scene.emplace<Scene::SimProxyComponent>(drawn);
			cones.push_back(drawn);
		}
	}
	for (const CourseCircle &circle : kPainted)
	{
		Scene::MeshComponent mesh;
		mesh.shape = Scene::Shape::Ring;
		mesh.color = circle.colour;
		mesh.innerRadius = 1.0f - kLineWidth / circle.radius;
		draw(
		    std::move(mesh),
		    {circle.centre + glm::dvec3{0.0, kPaintLift, 0.0}, {}, glm::vec3{circle.radius}});
	}
	return cones;
}


void BindCones(entt::registry &scene, std::span<const entt::entity> cones, const entt::registry &world)
{
	std::size_t cone = 0;
	for (const entt::entity entity : Sim::InEntityOrder<Physics::Body>(world))
		if (world.get<Physics::Body>(entity).shape == kCone && cone < cones.size())
			scene.get<Scene::SimProxyComponent>(cones[cone++]).simEntity = entity;
}
} // namespace Jettison::Sample
