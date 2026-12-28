# A character's moves: a guide for artists and designers

How to say what a character plays and what follows what: it stands, runs, jumps, falls, lands and stands again. It is
done in one text file, with no code, and seen in the running game as the file is saved. How it works inside is in
[animation](animation.md#tags-and-the-control-file) and its reasons in [decisions](decisions.md#animation-and-cinematics).

## What you work with

- **Clips** are made in Blender, each an action of the character's armature: `Idle`, `Jump`, `Land`.
- **A blend space** plays several as one, by the character's speed: stand, walk and run ([blend spaces](animation.md#blend-spaces)).
- **The control file**, `animations/<name>.control.yaml`, says when each is played. Its **rules** choose by what is so
  now: while the character is seated, it sits. Its **machines** remember what it was doing: a jump, then a fall, then a
  landing.
- **What the game tells it**, each frame: **tags**, which are held or not (`body.airborne`); **values**, which are numbers
  (`rise`, how fast it goes up); and its **speed**. A programmer sets these. Agree their names first.

The file only shows what the game has decided. A character jumps because the game made it jump, and never because a clip did.

## A person's moves

This is the ground sample's walker (`source/samples/ground/assets/animations/walker.control.yaml`):

```yaml
version: 1
layers:
  - name: body
rules:                          # the first that holds is played
  - all: [body.seated]
    layer: body
    clip: Sit
    fade: 0.4
  - layer: body                 # asks nothing, so it holds whenever the one above does not
    machine: moves
    fade: 0.4
machines:
  - name: moves
    states:                     # it starts in the first
      - name: ground            # stands, walks and runs
        blend: animations/walker.blendspace.yaml
        ways:                   # looked at in order, and the first open one taken
          - {to: jump, all: [body.airborne], above: {rise: 1}, fade: 0.1}
          - {to: fall, all: [body.airborne], fade: 0.3}
      - name: jump
        clip: Jump
        loop: false
        ways:
          - {to: land, none: [body.airborne], fade: 0.08}
          - {to: fall, below: {rise: 0}, fade: 0.25}
      - name: fall
        clip: Fall
        ways:
          - {to: land, none: [body.airborne], fade: 0.08}
      - name: land
        clip: Land
        loop: false
        ways:
          - {to: fall, all: [body.airborne]}
          - {to: ground, above: {speed: 0.5}, fade: 0.25}   # run on through
          - {to: ground, at: end}                           # or stood up from
```

A **state** plays one thing: a `clip`, with its `speed` and whether it loops (`loop`), or a `blend`, or a
[`machine`](#moves-within-moves). A **way** leads out of it:

| In a way | Meaning |
| --- | --- |
| `to` | The state it leads to |
| `all`, `any`, `none` | Tags that must be held: every one, one at least, none of them |
| `above`, `below` | Values that must be over a number, or under it. `speed`, `x`, `y` and `z` are the character's own velocity, in metres a second, +z ahead |
| `at: end` | The clip has ended. It must be one with `loop: false` |
| `at: <event>` | An [event of the clip](animation.md#clip-events) has just passed |
| `after` | For how many seconds all the rest must have been so. Alone, how long the state is stayed in |
| `fade` | Seconds the next state fades in over, 0.2 if not said |
| `whole: true` | That fade is finished before a way out of the next state is taken |

All that a way names must be so at once.

## How to do it

- **A move that must not be broken off:** give it the one way, `at: end`. Whatever other ways you write are how it may be.
- **A move that anything breaks into:** put a rule above the machine's. It takes the character from any state, and the
  machine starts again from its first state when the rule lets go.
- **A combination of blows:** have the clip hold a tag while the next blow may follow, with the events `hold:strike.open` and
  `release:strike.open`, and ask for `all: [strike.open, body.striking]`.
- **Different numbers in and out:** begin to turn above 60 degrees a second and stop below 30, so that a value near one number
  does not flicker between two states.
- **A kerb that is no fall:** `after: 0.1` on the way to the fall, so a foot off the ground for a frame or two is not one.
- **Something for one who waits:** a way with `after: 8` alone, to a yawn, and `at: end` back.
- **Short fades.** What is left is held still while the next fades in, so a fade over about 0.3 seconds is seen to freeze.
- **Footsteps:** give a landing the events `foot.left` and `foot.right` in Blender, and it is heard on whatever it lands on.
  In a clip in the air, keep each foot's height to within 2 cm, or the cook takes it for a step.

### Moves within moves

A state may play another machine of the file. Its ways are then looked at before those of the state within, so what is
true of all of them is said once:

```yaml
machines:
  - name: body
    states:
      - name: ground
        machine: gaits
        ways: [{to: fall, all: [body.airborne]}]     # from standing or turning
      - name: fall
        clip: Fall
        ways: [{to: ground, none: [body.airborne]}]
  - name: gaits
    states:
      - name: stand
        clip: Idle
        ways: [{to: turn, above: {turn: 60}}]
      - name: turn
        clip: Turn
        ways: [{to: stand, below: {turn: 30}}]
```

The states are then `ground/stand`, `ground/turn` and `fall`.

## Seeing it work

Run a development build of the game and save the file: the character goes on in the state it was in, by the new file. The game reads
its cooked content, so have the cook running beside it, `jettison_cook <source> <output> --watch`, as a programmer sets it up.

- **The Animation panel** (F1) lists each character: its state and for how long, the last eight changes with what opened
  each, the tags it holds and its values.
- **The console** logs the same: `animation <entity>`, as `animation walker-model` in the ground sample.
- **Without the game's part**, set things yourself: `tag <entity> body.airborne`, `value <entity> rise 3`,
  `locomotion <entity> 0 0 3.5`. The game sets its own again each frame, so use a scene with nothing else setting them.

## When something goes wrong

| What you see | Look at |
| --- | --- |
| Nothing changes when the file is saved | What the cook says: it refuses a file with a mistake, naming the machine, the state and the way, and keeps the last good one. The game's log says the same of a file it is given uncooked |
| It never takes a way | The panel. `NOT SET by the game` is a value whose name differs from the game's, or that no one sets; it counts as 0 |
| It stands at rest in one state | The log: `which <model> does not have` is a clip's name that differs from Blender's action |
| It waits for an event for ever | The log says so if the clip does not have it. A blend's events are its heaviest clip's alone, and are not checked |
| It flickers between two states | The panel's changes: both ways are open at once. Part their numbers, or add `after` |
| It passes through a state unseen | Two ways open one after the other. The panel shows how long each state lasted |

## What it costs

A machine costs what rules do. Measured with `control_benchmark` (Release, the 3900X, 2026-12-28, other work on the machine at the
time, three runs each way in turn), the sample's person on a round of standing, jumping, falling and landing, in milliseconds a
frame:

| People | Chosen by | Choosing, one thread | Posing, one thread | Both, on twelve threads |
| --- | --- | --- | --- | --- |
| 100 | rules | 0.008 to 0.009 | 0.29 to 0.31 | 0.05 to 0.07 |
| 100 | a machine | 0.008 to 0.009 | 0.29 to 0.30 | 0.05 |
| 1,000 | rules | 0.10 to 0.11 | 3.1 to 3.2 | 0.35 to 0.36 |
| 1,000 | a machine | 0.10 to 0.11 | 3.0 to 3.1 | 0.33 to 0.35 |

What costs is the pose, thirty times the choice of it, and a rig of more joints than this one's eighteen costs more.
