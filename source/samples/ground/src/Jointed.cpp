#include "Jointed.h"

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/physics/Components.h>
#include <jettison/physics/Joint.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/physics/Shape.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/sim/Order.h>
#include <jettison/sim/Snapshot.h>

#include "Ground.h"
#include "Rover.h"

namespace Jettison::Sample
{
namespace
{
constexpr std::string_view kPostShape = "gate-post";
constexpr std::string_view kGateShape = "gate";
constexpr std::string_view kTrailerShape = "trailer";
constexpr std::string_view kDrawbarShape = "drawbar";

// In kilograms.
constexpr float kGateMass = 40.0f;
constexpr float kTrailerMass = 400.0f;
constexpr float kDrawbarMass = 40.0f;

// The gate hangs off the ground, from the post's edge, and gives way at a hard blow: newtons.
constexpr double kGateHeight = 0.7;
constexpr float kGateReach = kGateHalfExtents.x + 0.05f;
constexpr float kGateBreaks = 60000.0f;
constexpr float kGateSwings = 1.8f;

// The motor that pulls it shut: at most so many newton metres, by a slow spring.
constexpr Physics::JointMotor kGateMotor{.maxLoad = 150.0f, .spring = {0.5f, 1.0f}};

// Behind the rover's middle its hitch is, ahead of the trailer's its nose, in metres, and how far each
// joint of the drawbar turns, in radians.
constexpr float kHitch = 1.6f;
constexpr float kNose = 1.0f;
constexpr float kJackknife = 1.3f;
constexpr float kPitch = 0.6f;

// The share of the trailer its wheels carry, the rest being the drawbar's, by where each is.
constexpr double kCarried = double{kNose} / (double{kNose} + kTrailerMounts[0].z);

// What the trailer's wheels drag it by, in metres a second squared.
constexpr double kDrag = 0.2;

// Turns a joint's X, which a hinge turns about, up.
const glm::quat kUpright = glm::angleAxis(glm::half_pi<float>(), glm::vec3{0.0f, 0.0f, 1.0f});


entt::entity FindShaped(const entt::registry &world, std::string_view shape)
{
	for (const auto [entity, body] : world.view<const Physics::Body>().each())
		if (body.shape == shape)
			return entity;
	return entt::null;
}


entt::entity MakeBody(
    entt::registry &world, std::string_view shape, const Sim::Transform &transform, float mass,
    const Physics::Velocity &velocity = {})
{
	const entt::entity entity = world.create();
	world.emplace<Sim::Transform>(entity, transform);
	world.emplace<Sim::InFrame>(entity, GroundFrame());
	world.emplace<Physics::Body>(
	    entity,
	    Physics::Body{
	        mass > 0.0f ? Physics::BodyKind::Dynamic : Physics::BodyKind::Static, std::string{shape},
	        mass});
	if (mass > 0.0f)
		world.emplace<Physics::Velocity>(entity, velocity);
	return entity;
}
} // namespace


void RegisterJointedTypes()
{
	static const bool registered = []
	{
		Reflect::RegisterType<TowTrailer>("Ground.TowTrailer")
		    .Field<&TowTrailer::on>("on", Reflect::Attribute::Saved);
		return true;
	}();
	(void)registered;
}


void DefineJointed(Physics::PhysicsWorld &physics)
{
	for (const auto &[name, halfExtents] :
	     {std::pair{kPostShape, kPostHalfExtents}, std::pair{kGateShape, kGateHalfExtents},
	      std::pair{kTrailerShape, kTrailerHalfExtents}, std::pair{kDrawbarShape, kDrawbarHalfExtents}})
	{
		Physics::ShapeDefinition box;
		box.halfExtents = halfExtents;
		physics.DefineShape(std::string{name}, box);
	}
}


void MakeGate(entt::registry &world)
{
	const entt::entity post = MakeBody(world, kPostShape, {kPosts[0]}, 0.0f);
	MakeBody(world, kPostShape, {kPosts[1]}, 0.0f);
	const float edge = kPostHalfExtents.x;
	const entt::entity gate = MakeBody(
	    world, kGateShape,
	    {{kPosts[0].x + double{edge} + double{kGateReach}, kGateHeight, kPosts[0].z}}, kGateMass);
	const entt::entity hinge = world.create();
	world.emplace<Physics::Joint>(
	    hinge, Physics::Joint{
	               .kind = Physics::JointKind::Hinge,
	               .first =
	                   {post, {edge, static_cast<float>(kGateHeight - kPosts[0].y), 0.0f}, kUpright},
	               .second = {gate, {-kGateReach, 0.0f, 0.0f}, kUpright},
	               .limits = Physics::JointLimits{-kGateSwings, kGateSwings},
	               .motor = kGateMotor,
	               .breakForce = kGateBreaks});
	world.emplace<Physics::JointDrive>(hinge, Physics::JointAim::Position, 0.0f);
}


void Tow(entt::registry &world, bool on)
{
	const entt::entity drawbarWas = FindDrawbar(world);
	if (drawbarWas != entt::null)
	{
		std::vector<entt::entity> gone{drawbarWas, FindTrailer(world)};
		for (const auto [entity, joint] : world.view<const Physics::Joint>().each())
			if (joint.first.body == drawbarWas || joint.second.body == drawbarWas)
				gone.push_back(entity);
		world.destroy(gone.begin(), gone.end());
	}
	const entt::entity rover = FindRover(world);
	if (!on || rover == entt::null)
		return;

	// In line behind the rover, moving with it as one piece.
	const Sim::Transform at = world.get<Sim::Transform>(rover);
	const Physics::Velocity moving = world.get<Physics::Velocity>(rover);
	const auto behind = [&](std::string_view shape, float distance, float mass)
	{
		const glm::dvec3 arm = at.orientation * glm::dvec3{0.0, 0.0, double{distance}};
		return MakeBody(
		    world, shape, {at.position + arm, at.orientation}, mass,
		    {glm::vec3{glm::dvec3{moving.linear} + glm::cross(glm::dvec3{moving.angular}, arm)},
		     moving.angular});
	};
	const float bar = kDrawbarHalfExtents.z;
	const entt::entity drawbar = behind(kDrawbarShape, kHitch + bar, kDrawbarMass);
	const entt::entity trailer = behind(kTrailerShape, kHitch + 2.0f * bar + kNose, kTrailerMass);
	world.emplace<Physics::Joint>(
	    world.create(), Physics::Joint{
	                        .kind = Physics::JointKind::Hinge,
	                        .first = {rover, {0.0f, 0.0f, kHitch}, kUpright},
	                        .second = {drawbar, {0.0f, 0.0f, -bar}, kUpright},
	                        .limits = Physics::JointLimits{-kJackknife, kJackknife}});
	world.emplace<Physics::Joint>(
	    world.create(), Physics::Joint{
	                        .kind = Physics::JointKind::Hinge,
	                        .first = {trailer, {0.0f, 0.0f, -kNose}},
	                        .second = {drawbar, {0.0f, 0.0f, bar}},
	                        .limits = Physics::JointLimits{-kPitch, kPitch}});
}


entt::entity FindGate(const entt::registry &world)
{
	return FindShaped(world, kGateShape);
}


entt::entity FindGateHinge(const entt::registry &world)
{
	const entt::entity gate = FindGate(world);
	for (const auto [entity, joint] : world.view<const Physics::Joint>().each())
		if (gate != entt::null && joint.second.body == gate)
			return entity;
	return entt::null;
}


entt::entity FindTrailer(const entt::registry &world)
{
	return FindShaped(world, kTrailerShape);
}


entt::entity FindDrawbar(const entt::registry &world)
{
	return FindShaped(world, kDrawbarShape);
}


void StepTrailer(
    entt::registry &world, const Physics::PhysicsWorld &physics, double simSeconds, double fixedStep)
{
	const entt::entity trailer = FindTrailer(world);
	if (trailer == entt::null)
		return;
	auto &transform = world.get<Sim::Transform>(trailer);
	auto &velocity = world.get<Physics::Velocity>(trailer);
	const std::uint64_t frame = world.get<Sim::InFrame>(trailer).frame;
	const double mass = double{kTrailerMass};
	const glm::dvec3 hull{kTrailerHalfExtents};
	const glm::dquat orientation = glm::normalize(transform.orientation);
	transform.orientation = orientation;
	const glm::dvec3 forward = orientation * glm::dvec3{0.0, 0.0, -1.0};
	const Motion before{
	    mass, hull, orientation, glm::dvec3{velocity.linear}, glm::dvec3{velocity.angular}};
	std::array<Wheel, kTrailerMounts.size()> wheels{};
	for (std::size_t wheel = 0; wheel < wheels.size(); ++wheel)
		wheels[wheel] = {kTrailerMounts[wheel], forward};
	std::vector<Contact> contacts = MeetGround(
	    physics, frame, trailer, transform.position, orientation, wheels, mass * kCarried, before,
	    fixedStep);
	if (contacts.empty())
		return;
	const glm::dvec3 fall = physics.Gravity(frame, transform.position, simSeconds) * fixedStep;
	Motion motion{
	    mass, hull, orientation, glm::dvec3{velocity.linear} + fall, glm::dvec3{velocity.angular}};
	double load = 0.0;
	for (const Contact &contact : contacts)
	{
		motion.Push(contact.arm, contact.normal * contact.load);
		load += contact.load;
	}
	const double most = kDrag * fixedStep;
	const double slowed = std::clamp(-glm::dot(motion.Linear(), forward), -most, most);
	Grip(motion, contacts, load > 0.0 ? slowed * mass / load : 0.0);
	velocity.linear = glm::vec3{motion.Linear() - fall};
	velocity.angular = glm::vec3{motion.Angular()};
}
} // namespace Jettison::Sample
