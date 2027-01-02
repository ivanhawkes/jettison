//! A made-up synthesiser's sounds, chosen, changed and stored from a window with tabs (docs/midi-mods.md).
//! What it says is made up too, under the identifier MIDI keeps for no maker, 7D, and is like what makers do:
//!
//! F0 7D 00 01 F7               who are you?         F0 7D 00 41 name F7
//! F0 7D 00 02 F7               your sounds?         F0 7D 00 42 number:2 name F7 each, then F0 7D 00 43 F7
//! F0 7D 00 03 number:2 F7      that sound           F0 7D 00 44 number:2 packed sum F7
//! F0 7D 00 05 fader value F7   move a fader         done; and sent unasked as one is moved on it
//! F0 7D 00 06 number:2 packed sum F7   store that   done
//! Done is F0 7D 00 7F F7, and a no F0 7D 00 7E why F7. A sound is its name, 16 bytes, and its faders, 4.
#![no_std]
// The bindings' constants have the names the engine has for them.
#![allow(non_upper_case_globals)]

#[path = "../../../../../assets/bindings/jettison_midi.rs"]
mod midi;
#[path = "../../../../engine/script/tests/scripts/jettison_script.rs"]
mod jettison;

use core::cell::UnsafeCell;
use jettison::*;

const DOCUMENT: &str = "ui/synth/synth.rml";
const FADERS: [&str; 4] = ["cutoff", "resonance", "attack", "release"];

/// How an answer begins: FF is any byte, here the instrument's number among others like it.
const NAME: [u8; 4] = [0xf0, 0x7d, 0xff, 0x41];
const LISTED: [u8; 4] = [0xf0, 0x7d, 0xff, 0x42];
const LIST_ENDS: [u8; 4] = [0xf0, 0x7d, 0xff, 0x43];
const SOUND: [u8; 4] = [0xf0, 0x7d, 0xff, 0x44];
const REFUSED_OR_SOUND: [u8; 8] = [0xf0, 0x7d, 0xff, 0x7e, 0xf0, 0x7d, 0xff, 0x44];
const REFUSED_OR_DONE: [u8; 8] = [0xf0, 0x7d, 0xff, 0x7e, 0xf0, 0x7d, 0xff, 0x7f];

/// Both of those put the refusal first.
const REFUSED: u32 = 0;
const WAIT: f64 = 1.0;
const TRIES: u32 = 2;

const SOUNDS: usize = 512;
const NAME_SIZE: usize = 16;
const DATA_SIZE: usize = NAME_SIZE + FADERS.len();

/// A sound's message: its head of four, its number, the data with a byte of high bits for each seven, the
/// checksum and the end.
const PACKED_SIZE: usize = DATA_SIZE + DATA_SIZE.div_ceil(7);
const MESSAGE_SIZE: usize = 6 + PACKED_SIZE + 2;

/// What a question was, to know its answer by.
#[derive(Clone, Copy, PartialEq)]
enum Asked {
    Nothing,
    Who,
    List,
    Sound,
    Fader,

    /// The sound that is to be stored over, and the storing once that is kept.
    Copy,
    Store,
}

struct Window {
    port: Option<u32>,
    there: bool,

    /// The question that is out, and its number. One at a time is enough for a window.
    asked: Asked,
    question: u32,
    names: [[u8; NAME_SIZE]; SOUNDS],
    count: usize,
    find: [u8; NAME_SIZE],
    find_size: usize,

    /// The sound in hand, as its faders are now.
    number: Option<u16>,
    data: [u8; DATA_SIZE],

    /// The faders moved since the instrument was last told of each.
    moved: [bool; FADERS.len()],
}

struct Kept(UnsafeCell<Window>);

// The host calls one handler at a time, on one thread.
unsafe impl Sync for Kept {}

static WINDOW: Kept = Kept(UnsafeCell::new(Window {
    port: None,
    there: false,
    asked: Asked::Nothing,
    question: 0,
    names: [[b' '; NAME_SIZE]; SOUNDS],
    count: 0,
    find: [0; NAME_SIZE],
    find_size: 0,
    number: None,
    data: [0; DATA_SIZE],
    moved: [false; FADERS.len()],
}));

fn window() -> &'static mut Window {
    unsafe { &mut *WINDOW.0.get() }
}

fn text(bytes: &[u8]) -> &str {
    core::str::from_utf8(bytes).unwrap_or("?").trim_end()
}

fn say(state: &str) {
    ui_text("state", 0, state);
}

/// A number as MIDI has it, its high seven bits first.
fn halves(number: u16) -> [u8; 2] {
    [(number >> 7) as u8 & 0x7f, number as u8 & 0x7f]
}

fn whole(high: u8, low: u8) -> u16 {
    (high as u16) << 7 | low as u16
}

/// Keeps a sound's message in a file of its own, "sound 012-00.syx" and so on: a copy is the player's, and
/// none is written over.
fn keep(number: u16, message: &[u8]) -> bool {
    let mut name = *b"sound 000-00.syx";
    name[6] += (number / 100 % 10) as u8;
    name[7] += (number / 10 % 10) as u8;
    name[8] += (number % 10) as u8;
    for copy in 0..100 {
        name[10] = b'0' + copy / 10;
        name[11] = b'0' + copy % 10;
        if file_read(text(&name), 0, &mut []).is_none() {
            return file_write(text(&name), message);
        }
    }
    false
}

/// Whether it is a sound's message, and came as it was sent.
fn is_sound(message: &[u8]) -> bool {
    message.len() == MESSAGE_SIZE
        && message[..2] == SOUND[..2]
        && message[3] == SOUND[3]
        && midi::sum(&message[6..6 + PACKED_SIZE]) == message[6 + PACKED_SIZE]
}

impl Window {
    fn ask(&mut self, asked: Asked, message: &[u8], last: &[u8], more: &[u8]) {
        let Some(port) = self.port else { return };
        self.question = midi_ask(port, message, last, more, WAIT, TRIES).unwrap_or(0);
        self.asked = if self.question != 0 { asked } else { Asked::Nothing };
        if asked != Asked::Fader {
            say("asking");
        }
    }

    fn show_ports(&self, used: &str) {
        let mut buffer = [0; 64];
        let mut count = 0;
        while let Some(name) = midi_port(count, &mut buffer) {
            ui_rows("ports", count + 1);
            ui_text("ports.name", count, name);
            ui_flag("ports.used", count, name == used);
            count += 1;
        }
        ui_rows("ports", count);
    }

    /// The port that the player chose, now or in a game before.
    fn open(&mut self, name: &str) {
        self.forget();
        self.there = false;
        self.port = midi_open(name);
        say("away");
        self.show_ports(name);
    }

    /// What is known of an instrument that is not there any more.
    fn forget(&mut self) {
        midi_stop(self.question);
        self.asked = Asked::Nothing;
        self.question = 0;
        self.count = 0;
        self.number = None;
        self.moved = [false; FADERS.len()];
        ui_text("instrument", 0, "");
        ui_number("number", 0, -1.0);
        self.show_sounds();
    }

    fn show_sounds(&self) {
        let find = &self.find[..self.find_size];
        let has = |name: &[u8]| {
            find.is_empty() || name.windows(find.len()).any(|part| part.eq_ignore_ascii_case(find))
        };
        let passing =
            || self.names[..self.count].iter().enumerate().filter(move |(_, name)| has(&name[..]));
        ui_rows("sounds", passing().count() as u32);
        for (row, (number, name)) in (0u32..).zip(passing()) {
            ui_number("sounds.number", row, number as f64);
            ui_text("sounds.name", row, text(name));
        }
        ui_number("count", 0, self.count as f64);
    }

    fn show_copies(&self) {
        let mut buffer = [0; 64];
        let mut count = 0;
        while let Some(name) = file_name(count, &mut buffer) {
            ui_rows("copies", count + 1);
            ui_text("copies.name", count, name);
            count += 1;
        }
    }

    fn get(&mut self, asked: Asked, number: u16) {
        let [high, low] = halves(number);
        self.ask(asked, &[0xf0, 0x7d, 0, 0x03, high, low, 0xf7], &REFUSED_OR_SOUND, &[]);
    }

    /// A sound's message into the window, if it is whole.
    fn take(&mut self, message: &[u8]) -> bool {
        if !is_sound(message) {
            return false;
        }
        midi::unpack(&message[6..6 + PACKED_SIZE], &mut self.data, midi::Order::FirstInBit0);
        self.number = Some(whole(message[4], message[5]));
        self.moved = [false; FADERS.len()];
        ui_number("number", 0, self.number.unwrap_or(0) as f64);
        ui_text("sound", 0, text(&self.data[..NAME_SIZE]));
        for (fader, name) in FADERS.iter().enumerate() {
            ui_number(name, 0, self.data[NAME_SIZE + fader] as f64);
        }
        true
    }

    /// The newest place of a fader that was moved, once the instrument has answered for the last: a fader
    /// dragged goes faster than it can say yes.
    fn send_moved(&mut self) {
        if self.asked != Asked::Nothing {
            return;
        }
        if let Some(fader) = self.moved.iter().position(|moved| *moved) {
            self.moved[fader] = false;
            let value = self.data[NAME_SIZE + fader];
            self.ask(
                Asked::Fader, &[0xf0, 0x7d, 0, 0x05, fader as u8, value, 0xf7], &REFUSED_OR_DONE, &[],
            );
        }
    }

    /// Stores the sound in hand, now that the one that was there is kept.
    fn store(&mut self) {
        let Some(number) = self.number else { return };
        let [high, low] = halves(number);
        let mut message = [0; MESSAGE_SIZE];
        message[..6].copy_from_slice(&[0xf0, 0x7d, 0, 0x06, high, low]);
        midi::pack(&self.data, &mut message[6..], midi::Order::FirstInBit0);
        message[6 + PACKED_SIZE] = midi::sum(&message[6..6 + PACKED_SIZE]);
        message[MESSAGE_SIZE - 1] = 0xf7;
        self.ask(Asked::Store, &message, &REFUSED_OR_DONE, &[]);
    }

    /// A copy into the window and its faders, to be heard, and stored if the player says so.
    fn restore(&mut self, name: &str) {
        let mut message = [0; MESSAGE_SIZE];
        if file_read(name, 0, &mut message) != Some(MESSAGE_SIZE) || !self.take(&message) {
            return say("wrong");
        }
        self.moved = [true; FADERS.len()];
        say("changed");
        self.send_moved();
    }
}

#[unsafe(export_name = "on_ready")]
pub extern "C" fn on_ready(_: &Screen_Ready) {
    let window = window();
    ui_text("find", 0, "");
    ui_text("sound", 0, "");
    for name in FADERS {
        ui_number(name, 0, 0.0);
    }
    ui_rows("copies", 0);
    window.show_copies();
    window.forget();
    say("none");
    let mut kept = [0; 64];
    match setting_load("port", &mut kept) {
        Some(size) if size > 0 && size <= kept.len() => window.open(text(&kept[..size])),
        _ => window.show_ports(""),
    }
}

#[unsafe(export_name = "on_pressed")]
pub extern "C" fn on_pressed(event: &Screen_Pressed) {
    let window = window();
    match (event.name.as_str(), event.arguments.as_slice()) {
        ("open", _) => {
            ui_open(DOCUMENT, "");
        }
        ("close", _) => ui_close(DOCUMENT),
        ("look", _) => {
            let mut kept = [0; 64];
            let size = setting_load("port", &mut kept).unwrap_or(0).min(kept.len());
            window.show_ports(text(&kept[..size]));
        }
        ("use", [port]) => {
            setting_store("port", port.text.as_str().as_bytes());
            window.open(port.text.as_str());
        }
        ("get", [number]) => window.get(Asked::Sound, number.number as u16),
        ("again", _) => {
            if let Some(number) = window.number {
                window.get(Asked::Sound, number);
            }
        }
        ("store", _) => {
            if let Some(number) = window.number {
                window.get(Asked::Copy, number);
            }
        }
        ("restore", [name]) => window.restore(name.text.as_str()),
        _ => {}
    }
}

#[unsafe(export_name = "on_typed")]
pub extern "C" fn on_typed(event: &Screen_Typed) {
    let window = window();
    let name = event.name.as_str();
    if name == "find" {
        let typed = event.text.as_str().as_bytes();
        let size = typed.len().min(NAME_SIZE);
        window.find[..size].copy_from_slice(&typed[..size]);
        window.find_size = size;
        window.show_sounds();
    } else if let Some(fader) = FADERS.iter().position(|each| *each == name) {
        window.data[NAME_SIZE + fader] = event.number as u8 & 0x7f;
        window.moved[fader] = true;
        say("changed");
        window.send_moved();
    }
}

#[unsafe(export_name = "on_port")]
pub extern "C" fn on_port(event: &Midi_Port) {
    let window = window();
    if window.port != Some(event.port) {
        return;
    }
    window.there = event.listens && event.sends;
    window.forget();
    if window.there {
        window.ask(Asked::Who, &[0xf0, 0x7d, 0, 0x01, 0xf7], &NAME, &[]);
    } else {
        say("away");
    }
}

/// What it says unasked: a fader moved on the instrument itself, which the window follows and does not send
/// back. One that the player is moving here stays where that is.
#[unsafe(export_name = "on_heard")]
pub extern "C" fn on_heard(event: &Midi_Heard) {
    let window = window();
    let mut message = [0; 8];
    if window.port != Some(event.port) || window.number.is_none() {
        return;
    }
    if let [0xf0, 0x7d, _, 0x05, fader, value, 0xf7] = midi_read(0, &mut message) {
        let fader = *fader as usize;
        if fader < FADERS.len() && !window.moved[fader] {
            window.data[NAME_SIZE + fader] = *value;
            ui_number(FADERS[fader], 0, *value as f64);
            say("changed");
        }
    }
}

#[unsafe(export_name = "on_answered")]
pub extern "C" fn on_answered(event: &Midi_Answered) {
    let window = window();
    if event.question != window.question {
        return;
    }
    let mut buffer = [0; MESSAGE_SIZE];
    let message = midi_read(0, &mut buffer);
    if event.reply == Midi_Reply_More {
        // One of the sounds, and more to come.
        if message.len() > 7 {
            let number = whole(message[4], message[5]) as usize;
            let name = &message[6..message.len() - 1];
            if number < SOUNDS && name.len() <= NAME_SIZE {
                window.names[number] = [b' '; NAME_SIZE];
                window.names[number][..name.len()].copy_from_slice(name);
                window.count = window.count.max(number + 1);
                ui_number("count", 0, window.count as f64);
            }
        }
        return;
    }
    let asked = core::mem::replace(&mut window.asked, Asked::Nothing);
    window.question = 0;
    match event.reply {
        Midi_Reply_Last => {}
        Midi_Reply_Nothing => return say("silent"),
        Midi_Reply_Lost => return say("away"),
        _ => return,
    }
    match asked {
        Asked::Who => {
            ui_text("instrument", 0, text(&message[4..message.len() - 1]));
            window.ask(Asked::List, &[0xf0, 0x7d, 0, 0x02, 0xf7], &LIST_ENDS, &LISTED);
        }
        Asked::List => {
            window.show_sounds();
            say("ready");
        }
        _ if event.which == REFUSED => say("refused"),
        Asked::Sound => say(if window.take(message) { "ready" } else { "wrong" }),
        Asked::Copy => {
            let Some(number) = window.number else { return };
            if !is_sound(message) {
                return say("wrong");
            }
            if !keep(number, message) {
                return say("unkept");
            }
            window.show_copies();
            return window.store();
        }
        Asked::Store => say("stored"),
        Asked::Fader | Asked::Nothing => {}
    }
    window.send_moved();
}
