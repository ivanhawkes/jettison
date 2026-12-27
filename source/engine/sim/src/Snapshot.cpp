#include <jettison/sim/Snapshot.h>

#include <jettison/core/Sorted.h>
#include <jettison/core/StringId.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Binary.h>
#include <jettison/serialise/Migration.h>
#include <jettison/sim/Authored.h>
#include <jettison/sim/Controller.h>
#include <jettison/sim/Reason.h>
#include <jettison/sim/SimWorld.h>

#include <algorithm>
#include <format>

namespace Jettison::Sim
{
namespace
{
auto Identifier(const TransformSample &sample)
{
	return entt::to_integral(sample.entity);
}


void CaptureTransforms(const entt::registry &registry, Snapshot &snapshot)
{
	const auto frameOf = [&registry](entt::entity entity)
	{
		const auto *frame = registry.try_get<InFrame>(entity);
		return frame ? frame->frame : kNoFrame;
	};

	// One with slots was captured, so its samples are in order, and the slots are still theirs.
	if (!snapshot.slots.empty() && Detail::Refresh(
	                                   snapshot.transforms, registry.storage<Transform>(),
	                                   [&frameOf](TransformSample &sample, const Transform &transform)
	                                   {
		                                   sample.transform = transform;
		                                   sample.frame = frameOf(sample.entity);
	                                   }))
		return;
	const auto view = registry.view<const Transform>();
	snapshot.transforms.clear();
	snapshot.slots.clear();
	snapshot.transforms.reserve(view.size());
	for (const auto [entity, transform] : view.each())
		snapshot.transforms.push_back({entity, transform, frameOf(entity)});
	std::ranges::sort(snapshot.transforms, {}, Identifier);
	if (snapshot.transforms.empty())
		return;

	// By the highest index, which a version sorts ahead of: not always the last.
	std::size_t indices = 0;
	for (const TransformSample &sample : snapshot.transforms)
		indices = std::max(indices, static_cast<std::size_t>(entt::to_entity(sample.entity)) + 1);
	snapshot.slots.assign(indices, Snapshot::kNoSlot);
	for (std::size_t slot = 0; slot < snapshot.transforms.size(); ++slot)
		snapshot.slots[static_cast<std::size_t>(entt::to_entity(snapshot.transforms[slot].entity))] =
		    static_cast<std::uint32_t>(slot);
}
} // namespace


void RegisterTypes()
{
	// The tables are global, and a process may hold more than one world.
	static const bool registered = []
	{
		using Reflect::Attribute;
		Reflect::RegisterType<Transform>("Sim.Transform")
		    .Field<&Transform::position>("position", Attribute::Saved)
		    .Field<&Transform::orientation>("orientation", Attribute::Saved);
		Reflect::RegisterType<InFrame>("Sim.InFrame").Field<&InFrame::frame>("frame", Attribute::Saved);
		Reflect::RegisterType<Authored>("Sim.Authored")
		    .Field<&Authored::piece>("piece", Attribute::Saved)
		    .Field<&Authored::name>("name", Attribute::Saved);
		Reflect::RegisterEnum<ControllerKind>("Sim.ControllerKind")
		    .Value<ControllerKind::None>("None")
		    .Value<ControllerKind::Player>("Player")
		    .Value<ControllerKind::Ai>("Ai");
		Reflect::RegisterType<Controller>("Sim.Controller")
		    .Field<&Controller::kind>("kind", Attribute::Saved)
		    .Field<&Controller::slot>("slot", Attribute::Saved);
		Reflect::RegisterType<ControlledBy>("Sim.ControlledBy")
		    .Field<&ControlledBy::controller>("controller", Attribute::Saved);
		Reflect::RegisterType<Helm>("Sim.Helm")
		    .Field<&Helm::controller>("controller", Attribute::Saved);
		Reflect::RegisterEnum<ReasonValue>("Sim.ReasonValue")
		    .Value<ReasonValue::Integer>("Integer")
		    .Value<ReasonValue::Entity>("Entity")
		    .Value<ReasonValue::Identifier>("Identifier");
		Reflect::RegisterType<ReasonArgument>("Sim.ReasonArgument")
		    .Field<&ReasonArgument::kind>("kind", Attribute::Saved)
		    .Field<&ReasonArgument::integer>("integer", Attribute::Saved)
		    .Field<&ReasonArgument::entity>("entity", Attribute::Saved)
		    .Field<&ReasonArgument::identifier>("identifier", Attribute::Saved)
		    .Field<&ReasonArgument::definition>("definition", Attribute::Saved);
		Reflect::RegisterType<Reason>("Sim.Reason")
		    .Field<&Reason::key>("key", Attribute::Saved)
		    .Field<&Reason::arguments>("arguments", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


const Serialise::Migrations<Serialise::BinaryRecord> &InFrame::Migrations()
{
	static const Serialise::Migrations<Serialise::BinaryRecord> migrations{"Sim.InFrame", {2}};
	return migrations;
}


std::uint64_t FrameId(std::string_view frameName)
{
	return Core::StringId{frameName}.Hash();
}


const TransformSample *Snapshot::FindSample(entt::entity entity) const
{
	if (!slots.empty())
	{
		const auto index = static_cast<std::size_t>(entt::to_entity(entity));
		if (index >= slots.size() || slots[index] >= transforms.size())
			return nullptr;

		// The slot is the index's: the version tells a reused index's entity from this one.
		const TransformSample &sample = transforms[slots[index]];
		return sample.entity == entity ? &sample : nullptr;
	}
	return Core::FindSorted(transforms, entt::to_integral(entity), Identifier);
}


const Transform *Snapshot::Find(entt::entity entity) const
{
	const TransformSample *sample = FindSample(entity);
	return sample ? &sample->transform : nullptr;
}


Snapshot Capture(const SimWorld &world)
{
	Snapshot snapshot;
	Capture(world, snapshot);
	return snapshot;
}


void Capture(const SimWorld &world, Snapshot &snapshot)
{
	snapshot.step = world.Clock().Step();
	snapshot.time = world.Clock().Now();
	CaptureTransforms(world.Registry(), snapshot);

	// Only what this world shows: a snapshot captured into may hold another world's.
	std::erase_if(snapshot.shown, [&world](const auto &entry) { return !world.Shows(entry.first); });
	for (const SimWorld::ShownComponent &shown : world.Shown())
		shown.capture(world.Registry(), snapshot.shown[shown.type]);
}


std::optional<Transform> Interpolate(
    const Snapshot &previous, const Snapshot &current, entt::entity entity, double alpha)
{
	const TransformSample *to = current.FindSample(entity);
	if (!to)
		return std::nullopt;
	const TransformSample *from = previous.FindSample(entity);
	if (!from || from->frame != to->frame)
		return to->transform;
	return Transform{
	    glm::mix(from->transform.position, to->transform.position, alpha),
	    glm::slerp(from->transform.orientation, to->transform.orientation, alpha)};
}


std::uint64_t FrameOf(const entt::registry &registry, entt::entity entity)
{
	const auto *inFrame = registry.try_get<InFrame>(entity);
	return inFrame ? inFrame->frame : kNoFrame;
}


std::string Describe(entt::entity entity)
{
	return std::format("entity {:#x}", entt::to_integral(entity));
}
} // namespace Jettison::Sim
