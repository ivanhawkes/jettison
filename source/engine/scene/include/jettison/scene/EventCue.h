#pragma once

#include <string_view>

namespace Jettison::Cues
{
class CueQueue;
}
namespace Jettison::Sim
{
struct SimEvent;
}

namespace Jettison::Scene
{
// What comes before the type of a simulation's event in the name of its cue: event.Physics.Picked.
inline constexpr std::string_view kEventCue = "event.";

// Sends a simulation's event as a cue (docs/cues.md): its name is kEventCue and its type's, as Reflect
// has it, and its values are the type's registered fields by their names, in their order: a number or
// a bool (0 or 1) as a number, an enumerator and a text as a name, and an entity as itself. A field of
// anything else is left out, and what is past Cues::kMaxCueValues. It has no entity or place of its
// own: an event may name several, and an answer says which it means by the value's name.
void SendEvent(Cues::CueQueue &cues, const Sim::SimEvent &event);
} // namespace Jettison::Scene
