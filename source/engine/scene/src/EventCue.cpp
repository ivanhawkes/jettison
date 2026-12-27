#include <jettison/scene/EventCue.h>

#include <entt/entt.hpp>

#include <string>

#include <jettison/cues/CueQueue.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/scene/Components.h>
#include <jettison/sim/Events.h>

namespace Jettison::Scene
{
void SendEvent(Cues::CueQueue &cues, const Sim::SimEvent &event)
{
	const entt::meta_type type = Reflect::RegisteredType(event.event.type());
	if (!type)
		return;
	Cues::Cue cue{.name = type.name()};
	for (const auto &[id, field] : type.data())
	{
		if (cue.count == Cues::kMaxCueValues)
			break;
		const std::string_view name = field.name();
		const entt::meta_type held = field.type();
		if (held == entt::resolve<std::string>())
		{
			// Where it lies in the event, which outlives the sending.
			cue.Add(
			    name, std::string_view{*static_cast<const std::string *>(
			              Reflect::AddressOf(field, event.event.base().data()))});
			continue;
		}
		const entt::meta_any value = field.get(event.event);
		if (held == entt::resolve<entt::entity>())
			cue.Add(name, value.cast<entt::entity>());
		else if (held.is_enum())
			cue.Add(name, Reflect::EnumName(value));
		else if (held.is_arithmetic())
			cue.Add(name, value.allow_cast<double>().cast<double>());
	}
	cues.Send(cue, kEventCue);
}


void PulseEmitters(entt::registry &registry, std::string_view listened, const Cues::Cue &cue)
{
	const double *pAge = cue.Get<double>(kCueAge);
	for (const auto [entity, emitter] : registry.view<ParticleEmitterComponent>().each())
	{
		if (emitter.burstOn != listened)
			continue;
		entt::entity at = entity;
		while (cue.entity != entt::null && at != cue.entity && registry.valid(at))
		{
			const auto *pParent = registry.try_get<ParentComponent>(at);
			at = pParent != nullptr ? pParent->entity : entt::null;
		}
		if (cue.entity != entt::null && at != cue.entity)
			continue;
		++emitter.pulses;
		emitter.pulseAge = pAge != nullptr ? *pAge : 0.0;
	}
}
} // namespace Jettison::Scene
