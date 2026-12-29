# Tuning how a room sounds: a guide for artists

What each control in the [sound lab](sample-game.md#the-sound-lab)'s panel does, what to listen for, and numbers to start from. How a room and its doors are placed is in [rooms and doors](rooms-and-doors.md).

## In five minutes

1. Open the lab with `scripts/sound-lab.sh`, go to the room nearest yours in size (keys 1 to 8) and press Tab.
2. **Start from** the [common room](#rooms-to-start-from) most like yours, by its arrows. It sets what the room is of and the four numbers of its ring.
3. Draw **Rings for** along: it claps as you do. Then press **Voice** and set **Loudness of the ring**. Those two are most of it.
4. **Change A only and leave B alone.** X then goes between yours and what was there, at equal loudness, so the louder does not win.
5. **Write these to the files** when B sounds wrong to you. The panel lists what it will write.

**One slider at a time**, and far too much first, then back until you no longer notice it. A ring that is noticed is mostly too loud. Go and listen to something else for a minute before you decide.

## The controls

A number is worked out from the size and the materials until you move its slider. **By hand** then lights up; press it to have the worked-out one back. Move only what sounds wrong. A name in yellow is one you have changed: click it to put that number back as it was. What each does is said at the panel's foot as you point at it, and the first four below are always there, the rest and the doors under **More**.

### The ring

| Control | What it is | Lower | Higher | Mostly |
| --- | --- | --- | --- | --- |
| **Rings for** | How long a clap takes to die away | Small, furnished, close | Large, bare, empty | 0.2 to 0.8 s where people live, 1 to 3 where they work, 3 to 8 in halls |
| **Loudness of the ring** | How much of the ring there is beside the sound itself | Dry, near, clear | Wet, far off, hard to follow | 0.25 to 0.5 |
| **Rumble** | How long the low notes last, against the rest | Thin walls: wood, panels, sheet metal. Tight | Solid walls: concrete, stone. Heavy, and at last boomy | 0.7 to 1.4 |
| **Sparkle** | How long the hiss and sparkle last, against the rest | Soft or very large: cloth, people, a lot of air. Dark | Hard and small: tiles, glass, steel. Bright, and at last harsh | 0.4 to 0.9 |
| **First echo, as if across** | How far apart the walls seem, by when the first echo comes | A cupboard | A hangar | Leave it, unless the box is not the size of the place |
| **Sounds with first reflections** | How many sounds the walls give back one by one, before the ring. It tells you how near a wall is and on which side | 0: none | 8: all there are | 8. It is for the whole game and is not saved: set it to 0 to hear what it adds |

**Length and loudness are easily confused.** If a room seems too large, shorten it. If a voice is lost in it, make the ring quieter. The plinth shows both in decibels, a sound **itself** and **its ring**: where the ring is the louder, words begin to blur.

### Walls and doors

| Control | What it is | A start |
| --- | --- | --- |
| **Its walls take** | How much quieter a sound is through the wall | Thin metal or boards 25 dB, a plaster wall 35, brick or concrete 45, rock 60 |
| **Its walls muffle** | How dull it is through the wall: 0 is clear, 1 only a thump | 0.8 for thin walls, 1 for thick |
| **A shut door takes** | The same for the door | A light inside door 15 to 20 dB, a solid one 25 to 30, an airlock 45 |
| **A shut door muffles** | And how dull | 0.6 for a light door, 0.8 for a solid one, 1 for an airlock |
| **Doors** | How far each stands open, to listen with. Not saved | |

**The walls' numbers belong to the material.** Change them in the hall and every concrete wall in the game changes. The door's are those of all the lab's doors. The ring's numbers are the room's own.

To judge them, start the music, go next door and shut the door. You should know there is music, and not be able to name the tune through a good wall.

### The cabin's frame and the helmet

The frame's show in the cabin (key 8), and the helmet's wherever it is worn. V lets the air outside out, H puts the helmet on or takes it off, T talks.

| Control | Lower | Higher |
| --- | --- | --- |
| **Loudness by its frame** | Well mounted, on rubber | Bolted straight to the steel |
| **The frame is dull over** | Only a hum comes through | More of the engine itself can be told |
| **The frame's pitches** | A larger, heavier frame | A smaller, lighter one |
| **And how long they ring** | Padded, damped | Bare steel that sings |
| **The helmet takes** | A thin or open helmet | A sealed one |
| **The helmet muffles** | Clear | As if under water |
| **Your voice in it** | Hardly an answer from the visor | Boxed in |
| **The helmet's pitches** | A large helmet | A tight one |
| **And how long they ring** | Padded inside | Bare plastic |

Pitch sliders, and **The frame is dull over**, are silent while they are dragged. Let go, then listen.

### Headphones

**P**, or the panel's **Headphones**, is for whoever wears them: each sound then comes from its own side, and one behind you from behind. Leave it off on speakers, where it only colours the sound, and tune a room on speakers first.

To judge it, start a voice in the hall, shut your eyes, turn with the mouse and stop. Point to where the voice is, then look. Behind and ahead are the ones to try: with it off they are the same.

No two heads are alike, so **make it fit**, in five minutes, standing in the middle of the hall or the lounge with the panel open:

1. **G**, and the voice goes round you, once in 12 seconds. Eyes shut, follow it with a finger. Listen at the sides: does it swing evenly, or stop short, jump, or stick to an ear?
2. **Left**, then **Right**. The voice should be straight out from your shoulder, a step off. Move **Head size** until it is, a few steps at a time. Most people's is under 100 on the dummy head, 88 to 98.
3. **The far ear's shadow**, with the voice still at the side: up if it leans to the middle, down if one ear feels stopped.
4. **Whose head**, with the voice going round again: try all four, and keep the one that is evenest and most outside your head. Then do 2 once more.
5. Swap to B with **X**, which is as it was, and back. Press **J** for a clap, which shows the sides best. Turn your head with the mouse while it stands still: it should stay in its place.

| Control | Lower | Higher |
| --- | --- | --- |
| **Head size** | The voice stops short of your side, or is in your head | It smears, or clings to the ear |
| **The far ear's shadow** | Both ears share it, nearer the middle | Further out, and at last as if one ear were stopped |

What you leave it on is kept, for this lab. In another game it is `headphones head`, `size` and `shadow` in the console.

## Rooms to start from

**The game works out** is the ring from the size and materials alone, of an empty room with its doors shut. **Set by hand** is where to begin for the same room in use, with its furniture, shelves and people. Real rooms are nearly always shorter than empty ones, and bare concrete and stone are worked out with more rumble than is pleasant.

The numbers by hand are best guesses (2026-12-29), not measurements: start there and trust your ears.

| Room | Metres | Walls, floor, ceiling | The game works out | Rings for | Rumble | Sparkle | Loudness |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Cockpit | 2.5 × 2 × 1.8 | metal, carpet, glass | 0.4 s | 0.2 s | 1.0 | 0.7 | 0.25 |
| Bedroom, crew cabin | 4 × 3.5 × 2.4 | plaster, carpet, plaster | 0.6 s | 0.4 s | 1.0 | 0.7 | 0.3 |
| Living room | 6 × 5 × 2.6 | plaster, wood, plaster | 1.4 s | 0.5 s | 1.0 | 0.7 | 0.35 |
| Kitchen, galley | 4 × 3.5 × 2.5 | plaster, tiles, plaster | 1.6 s | 0.7 s | 1.0 | 0.8 | 0.4 |
| Bathroom | 2.5 × 2 × 2.4 | tiles, tiles, plaster | 2.2 s | 0.8 s | 0.8 | 0.9 | 0.45 |
| Open office, bridge | 15 × 10 × 2.8 | plaster, carpet, carpet | 0.5 s | 0.5 s | 1.1 | 0.6 | 0.3 |
| Classroom, briefing room | 9 × 7 × 3 | plaster, wood, plaster | 1.8 s | 0.7 s | 1.0 | 0.8 | 0.35 |
| Corridor in a building | 20 × 2 × 2.5 | plaster, tiles, plaster | 1.5 s | 1.2 s | 0.8 | 0.7 | 0.4 |
| Corridor in a ship | 15 × 2 × 2.3 | metal | 0.9 s | 0.8 s | 0.7 | 0.9 | 0.4 |
| Stairwell | 6 × 3 × 12 | concrete | 3.1 s | 2.5 s | 1.3 | 0.6 | 0.5 |
| Workshop, garage | 12 × 8 × 4 | concrete, concrete, metal | 3.1 s | 1.5 s | 1.1 | 0.6 | 0.4 |
| Engine room | 12 × 8 × 5 | metal | 2.2 s | 1.3 s | 0.8 | 0.8 | 0.4 |
| Car park, cellar | 50 × 30 × 2.7 | concrete | 4.1 s | 2.5 s | 1.4 | 0.5 | 0.45 |
| Warehouse | 40 × 25 × 9 | metal, concrete, metal | 5.6 s | 3 s | 1.2 | 0.5 | 0.4 |
| Hangar | 60 × 40 × 15 | metal, concrete, metal | 8.3 s | 4.5 s | 1.2 | 0.45 | 0.4 |
| Theatre, cinema | 30 × 20 × 12 | wood, carpet, plaster | 2.7 s | 1.4 s | 1.1 | 0.7 | 0.35 |
| Stone church | 30 × 12 × 12 | rock, rock, wood | 4.9 s | 3.5 s | 1.1 | 0.5 | 0.45 |
| Cathedral | 80 × 25 × 25 | rock | 10.2 s | 7 s | 1.2 | 0.4 | 0.45 |
| Cave | 20 × 12 × 6 | rock, earth, rock | 2.1 s | 1.6 s | 1.3 | 0.5 | 0.45 |
| Mine tunnel | 40 × 3 × 2.8 | rock, earth, rock | 1.0 s | 0.9 s | 1.3 | 0.5 | 0.4 |

There is no surface for acoustic ceiling tiles, so the office's ceiling is `carpet`, which takes about as much. An empty or ruined room is the same row with **Rings for** let go, back to what the game works out.

As a file, the stairwell is `defs/rooms/stairwell.yaml`:

```yaml
version: 1
walls: concrete
seconds: 2.5   # Rings for
low: 1.3       # Rumble
bright: 0.6    # Sparkle
amount: 0.5    # Loudness of the ring
```

**To try one in the lab**, stand in the room nearest its size and step **Start from** to it; the first of them, *as it was*, is the room as it was loaded. The size is the room's box and cannot be changed there: for one of another size, set **First echo, as if across** as well, to about 2 m for a small room, 5 for a workshop, 11 for a warehouse and 20 for a hangar.

## What you hear, and what to move

| It sounds | Move |
| --- | --- |
| Too large, or empty | **Rings for** down |
| Boomy, the engine a blur of rumble | **Rumble** down, towards 1 |
| Thin, or like a tin | **Rumble** up, then **Sparkle** down |
| Hissing, harsh on claps and steps | **Sparkle** down |
| Dull, as if under a blanket | **Sparkle** up, or a harder floor |
| Right, but voices cannot be followed | **Loudness of the ring** down |
| Dry, as if the sound were not in the room | **Loudness of the ring** up |
| The right length but the wrong size | **First echo** to the size it should seem |
| Like the next room | Make the two differ in length by half at least. Less is hardly noticed on the way through a door |
| Too much through the wall | **Its walls take** up |
| Through the wall, but too clear | **Its walls muffle** up |

**Check each room by all of these** before you save: a clap for the length, a voice for how clear it is, the engine for the lows, your own steps, and the way in and out by the door. Then once more on small loudspeakers or headphones, since a rumble that is right on a subwoofer is not there on them.

## Where it is saved

Only the button writes. The rooms go to `source/samples/sound-lab/assets/defs/rooms`, the walls' numbers to the ground sample's `defs/surfaces`, and the frame and the helmet to the lab's `defs/structures` and `defs/helmets`. **Throw away** puts the one in use, A or B, back to what was loaded or last saved.

What each field takes, and how it is worked out, is in [audio](audio.md#rooms).
