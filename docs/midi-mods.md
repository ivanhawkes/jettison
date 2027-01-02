# Making a mod for an instrument

For a mod's author: a window in the game that controls a synthesiser, a sampler or an effect by MIDI, its maker's own messages included. It lists
what is in the instrument, moves its faders, stores, and keeps copies. A script does it, in Rust or C, and the engine does the sending, the waiting and the files.

- [What you need](#what-you-need)
- [A panel that asks who is there](#a-panel-that-asks-who-is-there)
- [The functions](#the-functions)
- [Asking](#asking)
- [Sending](#sending)
- [What the instrument says unasked](#what-the-instrument-says-unasked)
- [What makers do to data](#what-makers-do-to-data)
- [Copies, before anything is stored](#copies-before-anything-is-stored)
- [A window that is a pleasure to use](#a-window-that-is-a-pleasure-to-use)
- [For a game](#for-a-game)
- [Limits](#limits)

## What you need

- The instrument's **MIDI implementation**, the part of its manual that has its messages, byte by byte.
- A cable each way, or USB. Nothing comes back by one cable.
- The bindings: `script_bindings <directory>` in the game's console writes `jettison_script.rs` and `.h`, and with them `jettison_midi.rs` and `.h`, which have [what makers do to data](#what-makers-do-to-data).
- How a script is built and declared: [scripts](scripts.md#build-the-module).

## A panel that asks who is there

MIDI has one question that most instruments answer whatever their maker. This mod lists the ports, and asks at the one you press. It is whole in
`source/test/mods/who`, and the app suite runs it.

1. **Describe the mod**, `mods/who/mod.yaml`. It is for the client alone, since an instrument is the player's and no server's:

```yaml
version: 1
name: Who is there
side: client
```

2. **Say what the script may do and hears**, `mods/who/ui/scripts/who.yaml`:

```yaml
version: 1
module: ui/scripts/who.wasm
capabilities: [ui, midi]
events:
  - {event: Screen.Ready, function: on_ready}
  - {event: Screen.Pressed, function: on_pressed}
  - {event: Midi.Answered, function: on_answered}
```

3. **Draw the window**, `mods/who/ui/who/who.rml`: a button for each port, and the answer.

```xml
<body data-model="who">
	<div id="window" class="panel">
		<div class="line" data-for="each, i : ports">
			<span class="name">{{each.name}}</span>
			<button data-event-click="press('ask', each.name)">Ask</button>
		</div>
		<p id="answer">{{answer}}</p>
	</div>
</body>
```

4. **Fill it, ask, and show what comes**, `src/who.rs`:

```rust
const ASK: [u8; 6] = [0xf0, 0x7e, 0x7f, 0x06, 0x01, 0xf7];
const ANSWER: [u8; 5] = [0xf0, 0x7e, 0xff, 0x06, 0x02]; // ff: any byte, here the instrument's own number

#[unsafe(export_name = "on_ready")]
pub extern "C" fn on_ready(_: &Screen_Ready) {
    let mut buffer = [0; 64];
    let mut count = 0;
    while let Some(name) = midi_port(count, &mut buffer) {
        ui_rows("ports", count + 1);
        ui_text("ports.name", count, name);
        count += 1;
    }
    ui_open("ui/who/who.rml", "");
}

#[unsafe(export_name = "on_pressed")]
pub extern "C" fn on_pressed(event: &Screen_Pressed) {
    if let ("ask", [name]) = (event.name.as_str(), event.arguments.as_slice()) {
        if let Some(port) = midi_open(name.text.as_str()) {
            midi_ask(port, &ASK, &ANSWER, &[], 1.0, 2);
        }
    }
}

#[unsafe(export_name = "on_answered")]
pub extern "C" fn on_answered(event: &Midi_Answered) {
    let mut bytes = [0; 64];
    let mut text = [0; 192];
    let answer = match event.reply {
        Midi_Reply_Last => midi::to_hex(midi_read(0, &mut bytes), &mut text),
        Midi_Reply_Nothing => "Nothing came. Is it on, and is there a cable each way?",
        _ => "It is not there.",
    };
    ui_text("answer", 0, answer);
}
```

The answer is `F0 7E 00 06 02`, the maker, the family, the model and the version. What your instrument says besides is in its manual.

The engine's other example, `source/test/mods/synth`, is a whole editor for an instrument that there is none of: tabs, a list of 384 sounds with a field to find them by, faders, copies, and an instrument that says no, says nothing or is unplugged.

## The functions

Granted by `midi`, to a script under `ui/scripts/` alone. One of the world's is refused it, as the world is to come out the same on a machine with no instrument.

| In Rust | What it does |
| --- | --- |
| `midi_port(index, buffer)` | The name of a port there is, from 0; none past the last |
| `midi_open(name)` | Listens and sends to that port from now on, each time it is plugged in. The number to call it by |
| `midi_send(port, message)` | Sends one whole message. Its number, or none where too many wait |
| `midi_ask(port, message, last, more, seconds, tries)` | Sends one that is answered ([below](#asking)). Its number |
| `midi_stop(number)` | Stops either |
| `midi_read(from, buffer)` | The bytes of the message that is being heard, from a place on |
| `midi_gone(number)`, `midi_coming(port)` | How many bytes have gone of one sent, and come of one that has not ended, for a bar |
| `midi_pace(port, piece, every, between)` | How fast it is sent to ([below](#sending)) |

In C each has `jettison_` before it, and sizes beside its pointers.

| Event | When | Holds |
| --- | --- | --- |
| `Midi.Port` | A port was opened, came or went | `port`, and whether it `listens` and `sends` |
| `Midi.Answered` | An answer came, or none will | `question`, `reply`, `which` of the beginnings it has, `size`, `seconds` |
| `Midi.Heard` | Anything else came: a note, a knob | `port`, `size`, `seconds` |
| `Midi.Sent` | A message sent has gone, was stopped or was lost | `number`, `end` |

**Let the player choose the port, and keep its name** with `setting_store`. A name that is not plugged in may be opened all the same: `Midi.Port` says when it is. Never open the first there is: the player may have four instruments on, and what is stored in one is not got back.

## Asking

An answer does not say what it answers, so the engine has one question out at a port at a time, whichever mod asks, and gives each answer to whoever asked.

- **Say how the answers begin.** `last` has the beginnings that end the question, one after the other, each from its `F0`; `more` those after which others come. `FF` is any byte. Put a refusal among the last ones, and `event.which` tells it from the answer.
- **One question may bring hundreds of messages**, such as a list, and then one that says it is over. That one is the last, and the rest are more.
- **Nothing is an answer too.** Some instruments say nothing for what they have not got. `Nothing` comes once no byte has come for `seconds`; `Lost` is that the port went. An answer that is long in coming is not cut short: give a second, and not the half minute that a bank takes. Meanwhile `midi_coming(port)`, asked by a [timer](scripts.md#time-and-timers), says how much there is for a bar.
- **Asked again**, up to `tries` in all, only while no answer has come. Give a question that stores something one try.
- **It never waits.** Keep the question's number, return, and go on in `on_answered`.

**A fader is dragged faster than an instrument answers.** Send its newest place once the last is answered, and none of those between, or the instrument is a minute behind:

```rust
fn send_moved(&mut self) {
    if self.asked != Asked::Nothing {
        return;
    }
    if let Some(fader) = self.moved.iter().position(|moved| *moved) {
        self.moved[fader] = false;
        // ask, with the place the fader has now; and on_answered calls send_moved again
    }
}
```

## Sending

- **A message is given whole** and goes in pieces, as fast as a cable carries it: 3125 bytes a second. `Midi.Sent` says when it has gone. Notes and other short messages go at once, or at the end of a long one.
- **Old instruments need a rest.** One that says nothing to what it is sent may need some 50 ms to take it in: `midi_pace(port, 28, 0.00896, 0.05)`. One that is on USB alone may take `midi_pace(port, 256, 0.01, 0.0)`; try it, and compare what comes back.
- **Two mods at one port** both hear all that answers no question, and have one pace, the last that either set.

## What the instrument says unasked

Turn a knob on the instrument and it may say so, by the same message you would send. Show it, and do not send it back. What a script sets with `ui_number` is not heard as `Screen.Typed`, so following takes nothing more:

```rust
if let [0xf0, 0x7d, _, 0x05, fader, value, 0xf7] = midi_read(0, &mut message) {
    ui_number(FADERS[*fader as usize], 0, *value as f64);
}
```

## What makers do to data

A byte in a message has 7 bits, and an instrument's memory 8. `jettison_midi.rs` and `.h` have the ways round it, which need no grant:

| Function | What it does | Who has it so |
| --- | --- | --- |
| `to_nibbles`, `from_nibbles` | Each byte as two, the high four bits first: `4F` is `04 0F` | Roland, Kurzweil |
| `pack`, `unpack` with `Order::FirstInBit0` | Seven bytes as eight, their high bits first in a byte, the first one's in bit 0: `80 01 FF` is `05 00 01 7F` | Korg, Sequential |
| The same with `Order::FirstInBit6` | The first one's in bit 6: `50 00 01 7F` | Elektron, and MIDI's own file dump |
| `to_bits`, `from_bits` | One run of bits, seven to a byte: `4F D8 01 29` is `27 76 00 12 48` | Kurzweil's other way |
| `sum` | The sum's low 7 bits | Kurzweil |
| `checksum` | What makes the sum's low 7 bits none | Roland, over the address and the data; Yamaha |
| `to_hex`, `from_hex` | `F0 41 F7` as text, and back | |

Makers differ from one model to the next, so hold the first answer you get against the manual. A message whose checksum is wrong was damaged on the way: say so and ask again.

## Copies, before anything is stored

What is stored over in an instrument is gone. So get what is there, keep it in a file, and only then store. `files` in the script's capabilities gives:

| In Rust | What it does |
| --- | --- |
| `file_write(name, bytes)` | Keeps a file whole, in place of one of that name. False where the mod has all it may have |
| `file_read(name, from, buffer)` | The file's size, and as much from there on as fits |
| `file_name(index, buffer)` | The name of each there is, from 0 |

They are in the player's own folder, under `mod-files/<the mod's name>/`, for the player to copy or to put others in. A message kept as it came, in a file ending `.syx`, is what other programs read too. No script takes one away, and `file_read` with no room says whether a name is taken, so none need be written over.

## A window that is a pleasure to use

- **Tabs, faders and a long list** have the engine's look by `ui/base.rcss`, and go by keyboard and gamepad ([tabs](ui.md#tabs), [a mod's own screens](ui.md#a-mods-own-screens)).
- **Say what is going on**: asking, ready, refused, nothing came, unplugged. Each is an event.
- **Fill a list once it has all come**, not at each message: filling 384 rows 384 times takes a while.
- **A picture that a script draws**, such as a copy of the instrument's screen, is not to be had yet ([J248](kanban/01-to-do/network-and-scripts/p2-ft-j248-synthesisers-run-from-a-mods-panels.md)).

## For a game

A game gives its mods MIDI or does not, and says which ports are no mod's. It owns what does it:

```cpp
Input::MidiInput m_modsIn;                          // the exchange's alone; the game listens by another
Input::MidiOutput m_modsOut;
Input::MidiExchange m_modsMidi{m_modsIn, m_modsOut};

m_modsMidi.LeaveOut([](std::string_view port) { return port == "the game's own"; });
shell.GiveModsMidi(&m_modsMidi);                    // in OpenUi

m_modsOut.Update({});                               // each frame, in UpdateUi
m_modsMidi.Update();
```

The player lets each mod hear and send, only hear, or neither: it is an [area](files-and-mods.md#how-far-a-mod-may-go), `midi`, that every game has, and a game with one of that name sets its own bounds. Kept from sending, a mod has what it was sending stopped. The console's `mod_midi` lists the ports, and what each script has open and waiting.
The engine does not check that a port was the player's choice: a mod that is let send may open any the game offers.

## Limits

`Script::HostLimits` holds them, for each script:

| Limit | Default | What it bounds |
| --- | --- | --- |
| `midiPorts` | 8 | Ports it has open |
| `midiWaiting` | 64 | Messages and questions that wait their turn. One more is not sent, and the log says so |
| `midiBytes` | 4 MiB | Their bytes, and those of what it is told of in a frame |
| `midiHeard` | 512 | Messages it is told of in a frame. More are left out, and the log says so; an answer never is |
| `files`, `fileBytes`, `filesBytes` | 256, 4 MiB, 64 MiB | A mod's files, one's size, and all of them |

A call's [fuel](scripts.md#limits-fuel-memory-and-time) is some ten a byte to go through a message: a dump of 256 KiB wants `fuel: 5000000`, or a part at a time. A file is written to the disk before the call returns, which is some milliseconds, so keep one as the player asks and not every frame.
