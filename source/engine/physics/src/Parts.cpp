#include <jettison/physics/Parts.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>
#include <utility>

#include <jettison/physics/Components.h>
#include <jettison/physics/Flight.h>
#include <jettison/physics/PhysicsWorld.h>
#include <jettison/serialise/Binary.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/Order.h>
#include <jettison/sim/Snapshot.h>

namespace Jettison::Physics
{
namespace
{
// A part within a step's travel and this share of it more is there: the steps' shares of its seconds do
// not sum to exactly 1.
constexpr double kStepSlack = 1.0e-6;


// Raised as a part comes to rest.
void RaiseRest(Sim::SimWorld &world, entt::entity vehicle, const Part &part)
{
	const PartState state = StateOf(part);
	if (state == PartState::Out)
		world.Events().Emit(PartOut{vehicle, part.name});
	else if (state == PartState::Stowed)
		world.Events().Emit(PartStowed{vehicle, part.name});
	else
		world.Events().Emit(PartStopped{vehicle, part.name, part.position});
}


// A part's shapes without the vehicle's, which are looked for room for.
std::string AloneName(std::string_view shape, std::string_view part)
{
	return std::format("{}:{}", shape, part);
}


bool IsPosition(double value)
{
	return value >= 0.0 && value <= 1.0;
}
} // namespace


PartState StateOf(const Part &part)
{
	if (part.position != part.target)
		return PartState::Moving;
	if (part.position == 0.0)
		return PartState::Stowed;
	return part.position == 1.0 ? PartState::Out : PartState::Held;
}


const Part *FindPart(const Parts &parts, std::string_view name)
{
	const auto found = std::ranges::find(parts.parts, name, &Part::name);
	return found == parts.parts.end() ? nullptr : &*found;
}


VehicleParts::VehicleParts(PhysicsWorld &physics) : m_physics{physics}
{
}


VehicleParts &VehicleParts::Attach(Sim::SimWorld &world, PhysicsWorld &physics)
{
	RegisterTypes();
	std::unique_ptr<VehicleParts> owned{new VehicleParts{physics}};
	VehicleParts &parts = *owned;
	world.AddService(std::string{kServiceName}, std::move(owned));
	world.RegisterComponent<Parts>();
	world.ShowInSnapshots<Parts>();
	world.RegisterCommand<DrivePart>(
	    [](Sim::SimWorld &target, const DrivePart &command)
	    {
		    if (!target.Registry().valid(command.vehicle))
			    return;
		    const std::optional<Sim::Reason> refused =
		        Sim::MayFly(target.Registry(), command.vehicle, command.sender)
		            ? Drive(target, command.vehicle, command.part, command.target)
		            : Sim::MakeReason(Reason::NotAtHelm);
		    if (refused)
			    target.Events().Emit(
			        DrivePartRefused{command.sender, command.vehicle, command.part, *refused});
	    });
	Ecs::SystemDescription step{
	    std::string{kSystemName},
	    Ecs::TickPhase::Simulation,
	    Ecs::Access::Of<>().Writing<Parts, Body>(),
	    {},
	    [&parts, &world](entt::registry & /*registry*/, double fixedStep)
	    { parts.Step(world, fixedStep); }};
	step.before = {std::string{PhysicsWorld::kSystemName}};

	// Spatial::FrameIndices::kSystemName, which physics does not depend on: a game's systems go before
	// it.
	step.afterIfRegistered = {"spatial"};
	world.RegisterSystem(
	    std::move(step), {.next = [&parts](const Sim::SimWorld &target)
	                      {
		                      return parts.AtRest(target.Registry())
		                                 ? std::numeric_limits<std::uint64_t>::max()
		                                 : target.Clock().Step();
	                      }});
	return parts;
}


void VehicleParts::Define(const std::string &name, const PartsDefinition &definition)
{
	const auto refuse = [&](std::string_view problem)
	{ throw std::invalid_argument{std::format("Physics: parts '{}': {}", name, problem)}; };
	if (m_defined.contains(name))
		refuse("already defined");
	const ShapeDefinition *base = m_physics.FindShapeDefinition(definition.shape);
	if (base == nullptr)
		refuse(std::format("shape '{}' is not defined", definition.shape));
	if (definition.parts.empty())
		refuse("there are none");
	std::set<std::string_view> names;
	std::vector<const PartDefinition *> carrying;
	for (const PartDefinition &part : definition.parts)
	{
		if (part.name.empty() || !names.insert(part.name).second)
			refuse(std::format("'{}' is no name, or another part's", part.name));
		if (!(part.seconds > 0.0f) || !std::isfinite(part.seconds))
			refuse(std::format("'{}' takes {} seconds", part.name, part.seconds));
		if (!part.shapes.empty())
			carrying.push_back(&part);
	}
	if (carrying.size() > kMaxCarryingParts)
		refuse(std::format("{} have shapes, more than {}", carrying.size(), kMaxCarryingParts));

	ShapeDefinition stowed;
	stowed.kind = ShapeKind::Compound;
	stowed.parts = {*base};
	Defined defined{definition, {definition.shape}};
	for (std::size_t out = 1; out < std::size_t{1} << carrying.size(); ++out)
	{
		ShapeDefinition shape = stowed;
		std::string shapeName = definition.shape;
		for (std::size_t part = 0; part < carrying.size(); ++part)
			if ((out >> part & 1) != 0)
			{
				const std::vector<ShapeDefinition> &added = carrying[part]->shapes;
				shape.parts.insert(shape.parts.end(), added.begin(), added.end());
				shapeName += '+' + carrying[part]->name;
			}
		m_physics.DefineShape(shapeName, shape);
		defined.shapes.push_back(std::move(shapeName));
	}
	for (const PartDefinition *part : carrying)
	{
		stowed.parts = part->shapes;
		m_physics.DefineShape(AloneName(definition.shape, part->name), stowed);
	}
	m_defined.emplace(name, std::move(defined));
}


void VehicleParts::Define(const Sim::DefinitionRegistry &definitions)
{
	for (const std::string &name : definitions.Names<PartsDefinition>())
		Define(name, *definitions.Find<PartsDefinition>(name));
}


Parts VehicleParts::Stowed(std::string_view definition) const
{
	const auto found = m_defined.find(definition);
	if (found == m_defined.end())
		throw std::invalid_argument{std::format("Physics: parts '{}' are not defined", definition)};
	Parts parts{std::string{definition}, {}};
	for (const PartDefinition &part : found->second.definition.parts)
		parts.parts.push_back({part.name});
	return parts;
}


std::optional<Sim::Reason> VehicleParts::Drive(
    Sim::SimWorld &world, entt::entity vehicle, std::string_view part, double target)
{
	auto *parts = world.Registry().try_get<Parts>(vehicle);
	if (parts == nullptr)
		return Sim::MakeReason(Reason::NoSuchPart);
	const auto found = std::ranges::find(parts->parts, part, &Part::name);
	if (found == parts->parts.end())
		return Sim::MakeReason(Reason::NoSuchPart);
	if (!IsPosition(target))
		return Sim::MakeReason(Reason::NotAPosition);
	const double before = found->target - found->position;
	const double left = target - found->position;
	found->target = target;
	if (left == 0.0 && before != 0.0)
		RaiseRest(world, vehicle, *found);
	else if (left != 0.0 && (before == 0.0 || (left > 0.0) != (before > 0.0)))
		world.Events().Emit(PartStarted{vehicle, found->name, target});
	return std::nullopt;
}


std::optional<std::string> VehicleParts::Problem(const Parts &parts) const
{
	const auto found = m_defined.find(parts.definition);
	if (found == m_defined.end())
		return std::format("has parts '{}', which are not defined", parts.definition);
	if (!std::ranges::equal(
	        parts.parts, found->second.definition.parts, {}, &Part::name, &PartDefinition::name))
		return std::format("has other parts than '{}' defines", parts.definition);
	for (const Part &part : parts.parts)
		if (!IsPosition(part.position) || !IsPosition(part.target))
			return std::format(
			    "has its '{}' at {} bound for {}, not from 0 to 1", part.name, part.position,
			    part.target);
	return std::nullopt;
}


const std::string &VehicleParts::ShapeOf(const Parts &parts) const
{
	const Defined &defined = m_defined.find(parts.definition)->second;
	std::size_t out = 0;
	std::size_t bit = 1;
	for (std::size_t part = 0; part < parts.parts.size(); ++part)
	{
		if (defined.definition.parts[part].shapes.empty())
			continue;
		if (StateOf(parts.parts[part]) == PartState::Out)
			out |= bit;
		bit <<= 1;
	}
	return defined.shapes[out];
}


bool VehicleParts::HasRoom(
    const entt::registry &registry, entt::entity vehicle, std::string_view shape) const
{
	const auto *body = registry.try_get<Body>(vehicle);
	const auto *transform = registry.try_get<Sim::Transform>(vehicle);
	const std::uint64_t frame = Sim::FrameOf(registry, vehicle);
	if (body == nullptr || body->kind != BodyKind::Dynamic || transform == nullptr ||
	    frame == Sim::kNoFrame)
		return true;
	return m_physics
	    .Overlap(
	        frame, shape, *transform,
	        {.ignore = vehicle,
	         .layer = body->layer,
	         .localFrame = std::string{LocalFrameOf(registry, vehicle)},
	         .group = body->group})
	    .empty();
}


void VehicleParts::Step(Sim::SimWorld &world, double fixedStep) const
{
	entt::registry &registry = world.Registry();
	const std::vector<entt::entity> vehicles = Sim::InEntityOrder<Parts>(registry);
	for (const entt::entity vehicle : vehicles)
		if (const std::optional<std::string> problem = Problem(registry.get<Parts>(vehicle)))
			throw std::invalid_argument{
			    std::format("Physics: {} {}", Sim::Describe(vehicle), *problem)};
	for (const entt::entity vehicle : vehicles)
	{
		Parts &parts = registry.get<Parts>(vehicle);
		const PartsDefinition &definition = m_defined.find(parts.definition)->second.definition;
		for (std::size_t index = 0; index < parts.parts.size(); ++index)
		{
			Part &part = parts.parts[index];
			if (part.position == part.target)
				continue;
			const double travel = fixedStep / double{definition.parts[index].seconds};
			const double left = part.target - part.position;
			if (std::abs(left) > travel * (1.0 + kStepSlack))
			{
				part.position += std::copysign(travel, left);
				continue;
			}
			if (part.target == 1.0 && !definition.parts[index].shapes.empty() &&
			    !HasRoom(registry, vehicle, AloneName(definition.shape, part.name)))
				continue;
			part.position = part.target;
			RaiseRest(world, vehicle, part);
		}
		if (auto *body = registry.try_get<Body>(vehicle))
			if (const std::string &shape = ShapeOf(parts); body->shape != shape)
				body->shape = shape;
	}
}


bool VehicleParts::AtRest(const entt::registry &registry) const
{
	for (const auto [vehicle, parts] : registry.view<const Parts>().each())
	{
		if (Problem(parts))
			return false;
		for (const Part &part : parts.parts)
			if (part.position != part.target)
				return false;
		if (const auto *body = registry.try_get<Body>(vehicle); body && body->shape != ShapeOf(parts))
			return false;
	}
	return true;
}


void VehicleParts::Save(Serialise::BinaryWriter & /*writer*/) const
{
}


std::any VehicleParts::Prepare(
    Serialise::BinaryReader &reader, const entt::registry &loaded,
    std::span<const entt::meta_any> /*queued*/, double /*simSeconds*/) const
{
	for (const entt::entity vehicle : Sim::InEntityOrder<Parts>(loaded))
		if (const std::optional<std::string> problem = Problem(loaded.get<Parts>(vehicle)))
			reader.Fail(std::format("{} {}", Sim::Describe(vehicle), *problem));
	return {};
}


void VehicleParts::Commit(std::any & /*prepared*/) noexcept
{
}
} // namespace Jettison::Physics
