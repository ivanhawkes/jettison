# Rooms and doors: a guide for artists

How to make a place ring as it should, and be heard through its doors, with nothing but empties in Blender.

## How it works

- **A room is a box.** Whoever is in it, and every sound in it, rings as that room does. Where there is no box nothing rings, so the open air needs nothing.
- **A door is a box** in the wall between two rooms, or between a room and the outside. A room is heard from outside it through its doors and no other way,
  louder the larger the door, the further it is open and the nearer one stands.
- **A sound comes by the doors too.** A voice in the next room is heard from the door between, and hardly through the wall. Two doors on, it is heard from the last of them.
- **The walls give a sound back** at once, before the room rings, each from its own side. That is told from the box round you, so a box that fits its walls sounds nearer the truth than one a metre too wide.
- **An opening that never shuts**, a cave's mouth or a hole in a wall, is a door that nobody shuts.
- **You draw no links.** A door joins the rooms it stands between, and where two ships dock, their hatches join by themselves.

## In Blender

Put them in the file of the model they belong to. They go wherever the model goes, and are never drawn.

1. **Add, Empty, Cube.** Leave its **Size** (in the empty's own tab) at 1 m.
2. **Move, turn and scale** it (G, R, S) until the cube you see is the room or the doorway. Do not apply the scale: the box is the empty's scale.
3. **Name it**, in the outliner:

| Name | What it is |
| --- | --- |
| `room-hangar` | A room that sounds like `hangar`: the name of a file in `defs/rooms` |
| `door-hatch` | A door called `hatch`: any name you like, which the game opens it by |

4. **Export** the model as always.

Blender adds `.001` to a second of one name. That is fine: two `room-hangar` are two boxes of one sound, and two `door-hatch` open together. Hang nothing under these empties.

**Rooms.** Fill the space from wall to wall, and a little into the walls does no harm. A bend, or an odd shape, is several boxes of one name that touch: they are one
room. Two boxes of one name that do not touch are two rooms. A small room within a large one, a cabin in a hangar, needs no care: the smaller box wins.

**What a room is of** is a word or two in its own file, `defs/rooms/<name>.yaml`, and the game works out how it rings from that and the size of its boxes:

```yaml
version: 1
walls: concrete   # and the floor and the ceiling, but where they say otherwise
floor: carpet
```

The names are the files of `defs/surfaces`. The floor is the side below when the empty stands upright, so do not lay one on its side.

**Doors.** Fill the opening, and go right through the wall, a hand's breadth out on each side. The box must be thinner through the wall than it is wide or high, as doors are:
that is how it is known which way is through. The room must begin within half a metre of the door.

## Without a model

A level's own rooms can be written in its scene file, as the ground sample's tunnel and cave are. A `scale` is half the box's size.

```yaml
- id: hall-room
  transform: {translation: [0, 3, 12], scale: [10, 3, 14]}
  room: {sound: hall, mouths: [+z]}   # the side to its +z stands open
- id: hall-door
  transform: {translation: [10, 1.1, 12], scale: [0.2, 1.1, 0.6]}
  door: {open: 1}                     # 0 is shut
```

`mouths` is short for a door as large as the whole side: `+x`, `-x`, `+y`, `-y`, `+z` or `-z`, of the box's own axes.

## See and hear it

In the running game's console:

| To | Type |
| --- | --- |
| See the boxes, rooms in blue-green and doors in pink | `rooms on` |
| Ask what is heard where you stand | `rooms` |
| Clap, in the ground sample or the test content | `cue clap` |
| Hear the walls give a sound back, or not, to compare | `rooms reflections 0`, and `rooms reflections 8` to go back |
| Turn the ring up, to hear what you are doing | `volume rooms 2`, and `volume rooms 1` to go back |

**Each room is tuned by its own file**, `defs/rooms/<name>.yaml`, which can be changed as you listen: `amount` is how loud it rings, `seconds` how long, `bright` and `low` how dull and how deep ([what each takes](audio.md#rooms)). All but `amount` can be left out.

### When to write a room's numbers

What is worked out is a first value. Stand in the room, type `rooms` for the numbers it has, clap, and write in the file those you would have otherwise. What is written is kept as it is, and the others are still worked out.

| Write `seconds` | Why |
| --- | --- |
| For a cave, a mine, a ruin: anything of one hard thing with no large opening | How long it rings then hangs on a single guess. Rock that takes 3 % of a sound or 10 % is 4.0 s or 1.8 in one cave |
| For a small hard room, tiled or steel | It comes out as if it stood empty. A tiled room of 4 by 5 m is worked out to 4 s; with shelves and people in it, it is far less |
| For a full room, a store or a wood | What stands in it is not counted |
| Where the box is much larger than the place | A box half as large again each way rings half as long again. Or make the box fit |
| For a hangar whose great door stands open | A door counts as shut |

The game comes near with rooms that open wide, as a tunnel does, and with those that have something soft in them, a floor of earth or a carpet.

## What the game does

- **A model's door is open** until the game says otherwise. The game gives how far open each is, from 0 to 1, as it moves.
- **That is not saved.** A game says it again after it has loaded a save: a model's by the door's name, a scene's own by the empty name.
- **A door onto a vacuum is the game's to keep shut.** The engine does not know where there is air.

```cpp
scene.get_or_emplace<Scene::DoorsComponent>(ship).open["hatch"] = 0.3f;
```

## When something is wrong

| What you find | Why |
| --- | --- |
| Nothing rings | No `defs/rooms` file has that name: the log says so once. Or the empty has something under it |
| The box is not where the cube is, or not its size | The scale was applied, or the empty's Size is not 1 m |
| A room is not heard through its door | The door stops short of the room, or both its sides are in one room, or it is wider through the wall than across. A room two doors away is not heard to ring, only what sounds in it |
| A voice in the same room is faint, and from the wrong side | It, or the listener, is outside every box by more than a hand: the box stops short of the wall |
| A voice in the next room comes straight through the wall | The room has no door. One with no door is taken to be a place with no walls, such as a wood |
| A place in the open is as if walled in | It has a door, or a mouth on some of its sides only. Give it none, or `mouths` on every open side |
| Too much, or too little, comes through a wall | `wallDecibels` in the `defs/surfaces` file of what the wall's collision is of ([what it takes](audio.md#through-the-wall)) |
| A room rings far too long, or too little | It was worked out from what it is of: [write `seconds`](#when-to-write-a-rooms-numbers) |
| The game will not start, and names a room's file | A number no room can have, or a surface that `defs/surfaces` has not |
| A door stays open | The game opens it by another name: the log says so once |
| A room is heard through a wall | Its box sticks out through the wall |
