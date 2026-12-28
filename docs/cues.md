# Tags and cues

One way to say what is so and what has just happened, which sounds, a character's animation and a game's own
code all answer. A **tag** is what is so for as long as it is held: `body.seated`, `room.hangar`. A **cue** is
a moment: `foot.left`, `lander.landed`. The module is `cues`; it knows no one who sends or answers, so any
module may do either.

Both are [presentation](glossary.md#presentation): nothing of them is saved, hashed or sent over the network, and
none changes the [simulation](glossary.md#simulation), which has [events](glossary.md#event) of its own.
They are only a way in. A game may leave them alone and call the audio, or anything else, itself.

## Names

A name is dotted, no part of it empty (`Cues::IsName`). What asks for a name has everything beneath it too
(`Cues::IsUnder`): `foot` is `foot.left` and `foot.right`, and not `football`. These are the engine's own:

| Cue | Sent when | By |
| --- | --- | --- |
| `tag.held.<tag>` | A tag is held where it was not: its first hold | `Cues::HoldTag` |
| `tag.released.<tag>` | A tag's last hold is let go | `Cues::ReleaseTag` |
| `event.<type>` | The simulation raised an event the player hears (`Game::Hears`); the type as Reflect names it, `event.Physics.Picked` | `Scene::SendEvent` |
| a clip's event, as it is named | Playback crosses it ([clip events](animation.md#clip-events)) | `App::SendClipEvent` |
| a sequence's event, as it is named | Its time comes ([sequences](animation.md#sequences)) | the shell |

Any other name is a game's.

## Tags

`Cues::HoldTag` holds a tag once more on a presentation entity, or on the world for a null one, and `ReleaseTag` lets
one hold go. Holds are counted, so the game and a sequence may hold one tag apart. `Cues::TagsComponent` keeps them,
each parent counted with its children, so `HasTag` is one lookup.

A `Cues::TagCondition` asks of an entity's tags and the world's together: every one of `all`, one of `any` if it
names some, and none of `none`. Animation's [control files](characters.md#tag-based-control) ask it of an entity alone,
and [event sounds](audio.md#event-sounds) of both.

A tag that goes with its entity, or with a scene replaced, is not let go: no cue is sent for it. The world's tags are the
scene registry's, and stay through a scene's reload until whoever held them lets them go.

## Cues

A `Cues::Cue` has a name; perhaps an `entity`, the presentation registry's; perhaps a `place` in the
[frame](glossary.md#frame-coordinates); and up to 12 named values (`kMaxCueValues`), each a number, a name or an entity of the
simulation's. It is held inline and its texts in the queue's own 4 KiB, so sending one allocates nothing until a frame's
texts pass that or its cues pass the most there have been.

An event's fields are its cue's values, by their names: a number or a flag as a number, an enumeration's value and
a string as a name, an entity as itself. A field of any other type is left out.

A step's cue, one beneath `foot`, carries `speed`, how fast the walker goes in metres a second, where its model has an
`Animation::LocomotionComponent`, and `surface`, the name of what it lands on, where that has one
([surfaces](physics.md#surfaces)). The shell finds it by a ray of a metre down through what the frame draws, from half a metre
over the model's origin, which is taken to be at its feet (`App::Footing`). A game sending cues for a
dropped crate or a wheel uses the same two names, and the same sounds answer.

### When cues are delivered

Once a frame, on the main thread, in the presentation phase: the frame system `cues.deliver`, after `scene.update`,
`camera.sequence` and `light.sounds` ([a light's](audio.md#a-lights-sound)), and before `audio.update` ([the frame](app-shell.md#the-frame)). In order:

1. `sim.events`, in the sync phase, sends each event the game hears, in the order the steps raised them.
2. The presentation systems before `cues.deliver` send what they send, tag cues among them, as they run.
3. `cues.deliver` puts the listener at this frame's camera, sends the clips' events and then the sequences', and delivers
   everything waiting, in the order sent. Each cue goes to its listeners in the order they began to listen.
4. A cue an answer sends is delivered in the same frame, after those already waiting.
5. `audio.update` places the sounds that began.

So a cue sent before `cues.deliver` is answered in its own frame, and one sent after it, by the UI say, in the next.
A game's system that sends says `before = {"cues.deliver"}`, or names an earlier system.

Answers that go on sending are stopped: past 1,024 cues sent by answers in one delivery (`kMaxAnswerCues`) the
rest of them are dropped, and the first time is logged.

## Sending and answering

A game adds a sender and an answer by the calls the engine's own use, `App::Shell::Cues`. The ground sample's lander
sends its landing and lights a lamp for it, neither known to the engine
(`source/samples/ground/src/PadLamp.cpp`):

```cpp
shell.Cues().Listen("lander.landed", [this, &shell](const Cues::Cue &cue) { /* light a lamp at *cue.place */ });
// In a frame system, as it comes down:
shell.Cues().Send({.name = "lander.landed", .place = pLander->position});
```

An answer's cue, its texts included, is good for the call: what is kept is copied. An answer may send; it may
not listen or deliver.

The console's `cue <name> [entity]` sends one, to try what answers it. A sound needs no code: a file in `defs/sounds` names the cue ([event sounds](audio.md#event-sounds)). Nor does a burst of particles: an
emitter names it as its `burstOn` ([particles](rendering-effects.md#particles)).

## Seeing them

A wrong letter on either side is a silence. The dev tools' Cues panel (F1) lists each name sent that nothing answers, with how
often, and each listened for that has not been sent. The console's `tag <entity> <tag> [off]` holds a tag
or lets it go.

## Limits and open work

- Scripts neither send a cue nor hold a tag: a script acts only by the commands it is granted
  ([scripts](scripts.md)), and one of those may raise an event, which is a cue as any event is.
- A listener stays as long as the queue: there is no way to stop listening.
- Rumble is to answer cues too ([J149](kanban/01-to-do/ui-and-localisation/p3-ft-j149-rumble.md)).

## Decisions

Settled decisions are in [decisions](decisions.md#the-app-shell-and-tools), and those on sounds under
[audio](decisions.md#audio).

## Source

- `source/engine/cues`: the module, `Tags.h` and `CueQueue.h`. It depends on `core` alone.
- `source/engine/scene/include/jettison/scene/EventCue.h`: a simulation event as a cue.
- `source/engine/app/include/jettison/app/Footing.h`: a clip's event as a cue, and what is underfoot.
- `source/engine/app/src/Application.cpp`: `DeliverCues` and the Cues panel.
- `source/engine/audio/include/jettison/audio/EventSounds.h`: the sounds that answer.
