//! The host API for Jettison's scripts, generated from the reflection tables of the game that wrote
//! it (Script::RustModule): the imports a script may be granted, and the game's types a script
//! sees, laid out as the host copies them in and out of a script's memory, under the names the C
//! header gives them. Do not edit it; write it again from the game, which the shell does with
//! its console's "script_bindings <directory>".
//!
//! A script is a no_std crate of one file, built as a cdylib for wasm32-unknown-unknown with
//! panic=abort and linked by wasm-ld, which takes this module in with
//!     #[path = "jettison_script.rs"] mod jettison;
//! Its handlers and inputs are exported by name, #[unsafe(export_name = "...")] pub extern "C" fn,
//! and its definition (defs/scripts/<name>.yaml) names them, with what it is granted. A module that
//! imports what it is not granted is refused as it loads; a function here is imported only by a
//! script that calls it. The module brings the crate's panic handler, a trap.
#![allow(non_camel_case_types, non_upper_case_globals, non_snake_case, dead_code)]

use core::marker::PhantomData;
use core::mem::{offset_of, size_of};
use core::slice;

pub type jettison_entity = u32;
pub const JETTISON_NO_ENTITY: jettison_entity = 0xffff_ffff;

/// A string's bytes, not terminated, and their count: the memory's they are in, for its lifetime.
/// An event's strings are the host's copy, valid for the handler's call; a read's, for f's.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct jettison_string<'a> {
    data: *const u8,
    size: u32,
    text: PhantomData<&'a [u8]>,
}
impl<'a> jettison_string<'a> {
    pub const fn new(text: &'a str) -> Self {
        Self { data: text.as_ptr(), size: text.len() as u32, text: PhantomData }
    }
    /// # Safety
    /// The host checks what a script sends, but a string read here must be size bytes at data.
    pub const unsafe fn from_raw(data: *const u8, size: u32) -> Self {
        Self { data, size, text: PhantomData }
    }
    pub fn as_bytes(&self) -> &'a [u8] {
        if self.size == 0 { &[] } else { unsafe { slice::from_raw_parts(self.data, self.size as usize) } }
    }
    /// The text, or nothing where it is not UTF-8.
    pub fn as_str(&self) -> &'a str {
        core::str::from_utf8(self.as_bytes()).unwrap_or("")
    }
}

#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_vec2 { pub x: f32, pub y: f32 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_vec3 { pub x: f32, pub y: f32, pub z: f32 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_vec4 { pub x: f32, pub y: f32, pub z: f32, pub w: f32 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_dvec2 { pub x: f64, pub y: f64 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_dvec3 { pub x: f64, pub y: f64, pub z: f64 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_dvec4 { pub x: f64, pub y: f64, pub z: f64, pub w: f64 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_quat { pub x: f32, pub y: f32, pub z: f32, pub w: f32 }
#[repr(C)] #[derive(Clone, Copy)] pub struct jettison_dquat { pub x: f64, pub y: f64, pub z: f64, pub w: f64 }

pub const JETTISON_DEBUG: i32 = 0;
pub const JETTISON_INFO: i32 = 1;
pub const JETTISON_WARNING: i32 = 2;
pub const JETTISON_ERROR: i32 = 3;

#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    core::arch::wasm32::unreachable()
}

/// Screen.Argument
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Screen_Argument<'a> {
    pub text: jettison_string<'a>,
    pub number: f64,
}
const _: () = assert!(size_of::<Screen_Argument>() == 16);
const _: () = assert!(offset_of!(Screen_Argument, text) == 0);
const _: () = assert!(offset_of!(Screen_Argument, number) == 8);

/// The items, and their count: the memory's they are in, for its lifetime.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct jettison_array_Screen_Argument<'a> {
    data: *const Screen_Argument<'a>,
    size: u32,
    items: PhantomData<&'a [Screen_Argument<'a>]>,
}
impl<'a> jettison_array_Screen_Argument<'a> {
    pub const fn new(items: &'a [Screen_Argument<'a>]) -> Self {
        Self { data: items.as_ptr(), size: items.len() as u32, items: PhantomData }
    }
    pub fn as_slice(&self) -> &'a [Screen_Argument<'a>] {
        if self.size == 0 { &[] } else { unsafe { slice::from_raw_parts(self.data, self.size as usize) } }
    }
}

/// Action.Pressed
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Action_Pressed<'a> {
    pub name: jettison_string<'a>,
    pub arguments: jettison_array_Screen_Argument<'a>,
}
const _: () = assert!(size_of::<Action_Pressed>() == 16);
const _: () = assert!(offset_of!(Action_Pressed, name) == 0);
const _: () = assert!(offset_of!(Action_Pressed, arguments) == 8);

/// Midi.Reply
pub type Midi_Reply = u8;
pub const Midi_Reply_More: Midi_Reply = 0;
pub const Midi_Reply_Last: Midi_Reply = 1;
pub const Midi_Reply_Nothing: Midi_Reply = 2;
pub const Midi_Reply_Stopped: Midi_Reply = 3;
pub const Midi_Reply_Lost: Midi_Reply = 4;

/// Midi.Answered
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Midi_Answered {
    pub question: u32,
    pub reply: Midi_Reply,
    pub which: u32,
    pub size: u32,
    pub seconds: f64,
}
const _: () = assert!(size_of::<Midi_Answered>() == 24);
const _: () = assert!(offset_of!(Midi_Answered, question) == 0);
const _: () = assert!(offset_of!(Midi_Answered, reply) == 4);
const _: () = assert!(offset_of!(Midi_Answered, which) == 8);
const _: () = assert!(offset_of!(Midi_Answered, size) == 12);
const _: () = assert!(offset_of!(Midi_Answered, seconds) == 16);

/// Midi.Heard
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Midi_Heard {
    pub port: u32,
    pub size: u32,
    pub seconds: f64,
}
const _: () = assert!(size_of::<Midi_Heard>() == 16);
const _: () = assert!(offset_of!(Midi_Heard, port) == 0);
const _: () = assert!(offset_of!(Midi_Heard, size) == 4);
const _: () = assert!(offset_of!(Midi_Heard, seconds) == 8);

/// Midi.Port
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Midi_Port {
    pub port: u32,
    pub listens: bool,
    pub sends: bool,
}
const _: () = assert!(size_of::<Midi_Port>() == 8);
const _: () = assert!(offset_of!(Midi_Port, port) == 0);
const _: () = assert!(offset_of!(Midi_Port, listens) == 4);
const _: () = assert!(offset_of!(Midi_Port, sends) == 5);

/// Midi.End
pub type Midi_End = u8;
pub const Midi_End_Gone: Midi_End = 0;
pub const Midi_End_Stopped: Midi_End = 1;
pub const Midi_End_Lost: Midi_End = 2;

/// Midi.Sent
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Midi_Sent {
    pub number: u32,
    pub end: Midi_End,
}
const _: () = assert!(size_of::<Midi_Sent>() == 8);
const _: () = assert!(offset_of!(Midi_Sent, number) == 0);
const _: () = assert!(offset_of!(Midi_Sent, end) == 4);

/// Mod.Ready
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Mod_Ready<'a> {
    pub r#mod: jettison_string<'a>,
}
const _: () = assert!(size_of::<Mod_Ready>() == 8);
const _: () = assert!(offset_of!(Mod_Ready, r#mod) == 0);

/// Screen.Closed
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Screen_Closed<'a> {
    pub document: jettison_string<'a>,
    pub byPlayer: bool,
}
const _: () = assert!(size_of::<Screen_Closed>() == 12);
const _: () = assert!(offset_of!(Screen_Closed, document) == 0);
const _: () = assert!(offset_of!(Screen_Closed, byPlayer) == 8);

/// Screen.Pressed
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Screen_Pressed<'a> {
    pub document: jettison_string<'a>,
    pub name: jettison_string<'a>,
    pub arguments: jettison_array_Screen_Argument<'a>,
}
const _: () = assert!(size_of::<Screen_Pressed>() == 24);
const _: () = assert!(offset_of!(Screen_Pressed, document) == 0);
const _: () = assert!(offset_of!(Screen_Pressed, name) == 8);
const _: () = assert!(offset_of!(Screen_Pressed, arguments) == 16);

/// Screen.Ready
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Screen_Ready {
    pub unused_: u8,
}
const _: () = assert!(size_of::<Screen_Ready>() == 1);

/// Screen.Typed
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Screen_Typed<'a> {
    pub name: jettison_string<'a>,
    pub row: u32,
    pub text: jettison_string<'a>,
    pub number: f64,
    pub flag: bool,
}
const _: () = assert!(size_of::<Screen_Typed>() == 40);
const _: () = assert!(offset_of!(Screen_Typed, name) == 0);
const _: () = assert!(offset_of!(Screen_Typed, row) == 8);
const _: () = assert!(offset_of!(Screen_Typed, text) == 12);
const _: () = assert!(offset_of!(Screen_Typed, number) == 24);
const _: () = assert!(offset_of!(Screen_Typed, flag) == 32);

/// Script.Ready
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Script_Ready {
    pub unused_: u8,
}
const _: () = assert!(size_of::<Script_Ready>() == 1);

/// Script.Values
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Script_Values<'a> {
    pub values: jettison_array_Screen_Argument<'a>,
}
const _: () = assert!(size_of::<Script_Values>() == 8);
const _: () = assert!(offset_of!(Script_Values, values) == 0);

/// Test.Hold
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Test_Hold<'a> {
    pub cargo: i64,
    pub owner: jettison_string<'a>,
}
const _: () = assert!(size_of::<Test_Hold>() == 16);
const _: () = assert!(offset_of!(Test_Hold, cargo) == 0);
const _: () = assert!(offset_of!(Test_Hold, owner) == 8);

/// The items, and their count: the memory's they are in, for its lifetime.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct jettison_array_int32_t<'a> {
    data: *const i32,
    size: u32,
    items: PhantomData<&'a [i32]>,
}
impl<'a> jettison_array_int32_t<'a> {
    pub const fn new(items: &'a [i32]) -> Self {
        Self { data: items.as_ptr(), size: items.len() as u32, items: PhantomData }
    }
    pub fn as_slice(&self) -> &'a [i32] {
        if self.size == 0 { &[] } else { unsafe { slice::from_raw_parts(self.data, self.size as usize) } }
    }
}

/// Test.Mood
pub type Test_Mood = u8;
pub const Test_Mood_Calm: Test_Mood = 0;
pub const Test_Mood_Cross: Test_Mood = 1;

/// Test.Inner
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Test_Inner {
    pub mood: Test_Mood,
    pub weight: i32,
}
const _: () = assert!(size_of::<Test_Inner>() == 8);
const _: () = assert!(offset_of!(Test_Inner, mood) == 0);
const _: () = assert!(offset_of!(Test_Inner, weight) == 4);

/// Test.Ping
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Test_Ping<'a> {
    pub ship: jettison_entity,
    pub count: i64,
    pub value: f64,
    pub text: jettison_string<'a>,
    pub numbers: jettison_array_int32_t<'a>,
    pub inner: Test_Inner,
    pub r#where: jettison_dvec3,
    pub flag: bool,
    // hidden (std::optional<int>): not seen by scripts
}
const _: () = assert!(size_of::<Test_Ping>() == 80);
const _: () = assert!(offset_of!(Test_Ping, ship) == 0);
const _: () = assert!(offset_of!(Test_Ping, count) == 8);
const _: () = assert!(offset_of!(Test_Ping, value) == 16);
const _: () = assert!(offset_of!(Test_Ping, text) == 24);
const _: () = assert!(offset_of!(Test_Ping, numbers) == 32);
const _: () = assert!(offset_of!(Test_Ping, inner) == 40);
const _: () = assert!(offset_of!(Test_Ping, r#where) == 48);
const _: () = assert!(offset_of!(Test_Ping, flag) == 72);

/// The items, and their count: the memory's they are in, for its lifetime.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct jettison_array_Test_Inner<'a> {
    data: *const Test_Inner,
    size: u32,
    items: PhantomData<&'a [Test_Inner]>,
}
impl<'a> jettison_array_Test_Inner<'a> {
    pub const fn new(items: &'a [Test_Inner]) -> Self {
        Self { data: items.as_ptr(), size: items.len() as u32, items: PhantomData }
    }
    pub fn as_slice(&self) -> &'a [Test_Inner] {
        if self.size == 0 { &[] } else { unsafe { slice::from_raw_parts(self.data, self.size as usize) } }
    }
}

/// Sim.ControllerKind
pub type Sim_ControllerKind = u8;
pub const Sim_ControllerKind_None: Sim_ControllerKind = 0;
pub const Sim_ControllerKind_Player: Sim_ControllerKind = 1;
pub const Sim_ControllerKind_Ai: Sim_ControllerKind = 2;

/// Sim.Controller
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Sim_Controller {
    pub kind: Sim_ControllerKind,
    pub slot: u32,
}
const _: () = assert!(size_of::<Sim_Controller>() == 8);
const _: () = assert!(offset_of!(Sim_Controller, kind) == 0);
const _: () = assert!(offset_of!(Sim_Controller, slot) == 4);

/// Test.Order
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Test_Order {
    pub by: Sim_Controller,
    pub amount: i32,
}
const _: () = assert!(size_of::<Test_Order>() == 12);
const _: () = assert!(offset_of!(Test_Order, by) == 0);
const _: () = assert!(offset_of!(Test_Order, amount) == 8);

/// The items, and their count: the memory's they are in, for its lifetime.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct jettison_array_Test_Order<'a> {
    data: *const Test_Order,
    size: u32,
    items: PhantomData<&'a [Test_Order]>,
}
impl<'a> jettison_array_Test_Order<'a> {
    pub const fn new(items: &'a [Test_Order]) -> Self {
        Self { data: items.as_ptr(), size: items.len() as u32, items: PhantomData }
    }
    pub fn as_slice(&self) -> &'a [Test_Order] {
        if self.size == 0 { &[] } else { unsafe { slice::from_raw_parts(self.data, self.size as usize) } }
    }
}

/// Sim.ReasonValue
pub type Sim_ReasonValue = u8;
pub const Sim_ReasonValue_Integer: Sim_ReasonValue = 0;
pub const Sim_ReasonValue_Entity: Sim_ReasonValue = 1;
pub const Sim_ReasonValue_Identifier: Sim_ReasonValue = 2;

/// Sim.ReasonArgument
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Sim_ReasonArgument<'a> {
    pub kind: Sim_ReasonValue,
    pub integer: i64,
    pub entity: jettison_entity,
    pub identifier: jettison_string<'a>,
    pub definition: jettison_string<'a>,
}
const _: () = assert!(size_of::<Sim_ReasonArgument>() == 40);
const _: () = assert!(offset_of!(Sim_ReasonArgument, kind) == 0);
const _: () = assert!(offset_of!(Sim_ReasonArgument, integer) == 8);
const _: () = assert!(offset_of!(Sim_ReasonArgument, entity) == 16);
const _: () = assert!(offset_of!(Sim_ReasonArgument, identifier) == 20);
const _: () = assert!(offset_of!(Sim_ReasonArgument, definition) == 28);

/// The items, and their count: the memory's they are in, for its lifetime.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct jettison_array_Sim_ReasonArgument<'a> {
    data: *const Sim_ReasonArgument<'a>,
    size: u32,
    items: PhantomData<&'a [Sim_ReasonArgument<'a>]>,
}
impl<'a> jettison_array_Sim_ReasonArgument<'a> {
    pub const fn new(items: &'a [Sim_ReasonArgument<'a>]) -> Self {
        Self { data: items.as_ptr(), size: items.len() as u32, items: PhantomData }
    }
    pub fn as_slice(&self) -> &'a [Sim_ReasonArgument<'a>] {
        if self.size == 0 { &[] } else { unsafe { slice::from_raw_parts(self.data, self.size as usize) } }
    }
}

/// Sim.Reason
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Sim_Reason<'a> {
    pub key: jettison_string<'a>,
    pub arguments: jettison_array_Sim_ReasonArgument<'a>,
}
const _: () = assert!(size_of::<Sim_Reason>() == 16);
const _: () = assert!(offset_of!(Sim_Reason, key) == 0);
const _: () = assert!(offset_of!(Sim_Reason, arguments) == 8);

/// Test.Pong
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Test_Pong<'a> {
    pub ship: jettison_entity,
    pub total: i64,
    pub text: jettison_string<'a>,
    pub items: jettison_array_Test_Inner<'a>,
    pub sender: Sim_Controller,
    pub order: Test_Order,
    pub orders: jettison_array_Test_Order<'a>,
    pub why: Sim_Reason<'a>,
}
const _: () = assert!(size_of::<Test_Pong>() == 80);
const _: () = assert!(offset_of!(Test_Pong, ship) == 0);
const _: () = assert!(offset_of!(Test_Pong, total) == 8);
const _: () = assert!(offset_of!(Test_Pong, text) == 16);
const _: () = assert!(offset_of!(Test_Pong, items) == 24);
const _: () = assert!(offset_of!(Test_Pong, sender) == 32);
const _: () = assert!(offset_of!(Test_Pong, order) == 40);
const _: () = assert!(offset_of!(Test_Pong, orders) == 52);
const _: () = assert!(offset_of!(Test_Pong, why) == 60);

/// Time.Due
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Time_Due<'a> {
    pub name: jettison_string<'a>,
}
const _: () = assert!(size_of::<Time_Due>() == 8);
const _: () = assert!(offset_of!(Time_Due, name) == 0);

#[link(wasm_import_module = "jettison")]
unsafe extern "C" {
    /// Granted by "log": a line in the game's log, under the script's name.
    #[link_name = "log"]
    pub fn jettison_log(severity: i32, text: *const u8, size: u32);
    /// For a script that answers inputs, and only while it answers one: the option's input of
    /// that name, as the game works it out. A name the game does not know traps.
    #[link_name = "input"]
    pub fn jettison_input(name: *const u8, size: u32) -> f64;
    /// Granted by "store": keeps the bytes under the key, for this script alone and in the
    /// game's saves; no bytes take the key away. A store past the script's keys or bytes
    /// traps, as does one while it answers an input.
    #[link_name = "store"]
    pub fn jettison_store(key: *const u8, key_size: u32, data: *const u8, size: u32);
    /// Granted by "store": copies what is kept under the key into the buffer, as much as
    /// fits, and returns how many bytes are kept, or -1 for none.
    #[link_name = "load"]
    pub fn jettison_load(key: *const u8, key_size: u32, buffer: *mut u8, capacity: u32) -> i32;
    /// Granted by "settings", for a handler: see setting_store and setting_load below.
    #[link_name = "setting_store"]
    pub fn jettison_setting_store(key: *const u8, key_size: u32, data: *const u8, size: u32);
    #[link_name = "setting_load"]
    pub fn jettison_setting_load(key: *const u8, key_size: u32, buffer: *mut u8, capacity: u32) -> i32;
    /// Granted by "time", for a handler: see time_seconds and the rest below.
    #[link_name = "time_seconds"]
    pub fn jettison_time_seconds() -> f64;
    #[link_name = "time_step"]
    pub fn jettison_time_step() -> u64;
    #[link_name = "timer_start"]
    pub fn jettison_timer_start(name: *const u8, size: u32, seconds: f64, repeats: i32);
    #[link_name = "timer_stop"]
    pub fn jettison_timer_stop(name: *const u8, size: u32);
    /// Granted by "ui", for a handler: see ui_open and the rest below.
    #[link_name = "ui_open"]
    pub fn jettison_ui_open(document: *const u8, size: u32, place: *const u8, place_size: u32) -> i32;
    #[link_name = "ui_close"]
    pub fn jettison_ui_close(document: *const u8, size: u32);
    #[link_name = "ui_text"]
    pub fn jettison_ui_text(name: *const u8, size: u32, row: u32, text: *const u8, text_size: u32);
    #[link_name = "ui_number"]
    pub fn jettison_ui_number(name: *const u8, size: u32, row: u32, number: f64);
    #[link_name = "ui_flag"]
    pub fn jettison_ui_flag(name: *const u8, size: u32, row: u32, flag: i32);
    #[link_name = "ui_rows"]
    pub fn jettison_ui_rows(list: *const u8, size: u32, count: u32);
    /// For a handler of a script whose definition lists what it tells or publishes: see below.
    #[link_name = "tell"]
    pub fn jettison_tell(name: *const u8, size: u32, value: *const u8);
    #[link_name = "publish"]
    pub fn jettison_publish(name: *const u8, size: u32, value: *const u8);
    /// Granted by "midi", for a handler: see midi_port and the rest below.
    #[link_name = "midi_port"]
    pub fn jettison_midi_port(index: u32, buffer: *mut u8, capacity: u32) -> i32;
    #[link_name = "midi_open"]
    pub fn jettison_midi_open(name: *const u8, size: u32) -> i32;
    #[link_name = "midi_pace"]
    pub fn jettison_midi_pace(port: u32, piece: u32, every: f64, between: f64);
    #[link_name = "midi_send"]
    pub fn jettison_midi_send(port: u32, message: *const u8, size: u32) -> u32;
    #[link_name = "midi_ask"]
    pub fn jettison_midi_ask(
        port: u32, message: *const u8, size: u32, last: *const u8, last_size: u32, more: *const u8,
        more_size: u32, seconds: f64, tries: u32,
    ) -> u32;
    #[link_name = "midi_stop"]
    pub fn jettison_midi_stop(number: u32);
    #[link_name = "midi_read"]
    pub fn jettison_midi_read(from: u32, buffer: *mut u8, capacity: u32) -> u32;
    #[link_name = "midi_gone"]
    pub fn jettison_midi_gone(number: u32) -> u32;
    #[link_name = "midi_coming"]
    pub fn jettison_midi_coming(port: u32) -> u32;
    /// Granted by "files", for a handler: see file_write and the rest below.
    #[link_name = "file_write"]
    pub fn jettison_file_write(name: *const u8, name_size: u32, data: *const u8, size: u32) -> i32;
    #[link_name = "file_read"]
    pub fn jettison_file_read(
        name: *const u8, name_size: u32, from: u32, buffer: *mut u8, capacity: u32,
    ) -> i32;
    #[link_name = "file_name"]
    pub fn jettison_file_name(index: u32, buffer: *mut u8, capacity: u32) -> i32;
    /// Granted by "send:Test.Pong": the command, into the game's queue, applied at the start of the
    /// next step and recorded with the player's.
    #[link_name = "send:Test.Pong"]
    pub fn jettison_send_Test_Pong(command: *const Test_Pong<'_>);
    /// Granted by "read:Test.Hold", for a handler: the entity's Test_Hold in the newest snapshot, or
    /// null for one that has none there. It is the handler's until it returns.
    #[link_name = "read:Test.Hold"]
    pub fn jettison_read_Test_Hold(entity: jettison_entity) -> *const Test_Hold<'static>;
    /// Granted by "find:Test.Hold", for a handler: see find_Test_Hold below.
    #[link_name = "find:Test.Hold"]
    pub fn jettison_find_Test_Hold(after: jettison_entity, found: *mut jettison_entity, capacity: u32) -> u32;
}

pub fn log(severity: i32, text: &str) {
    unsafe { jettison_log(severity, text.as_ptr(), text.len() as u32) }
}

pub fn input(name: &str) -> f64 {
    unsafe { jettison_input(name.as_ptr(), name.len() as u32) }
}

pub fn store(key: &str, data: &[u8]) {
    unsafe { jettison_store(key.as_ptr(), key.len() as u32, data.as_ptr(), data.len() as u32) }
}

/// How many bytes are kept under the key, as much of them as fits copied into the buffer.
pub fn load(key: &str, buffer: &mut [u8]) -> Option<usize> {
    let kept = unsafe {
        jettison_load(key.as_ptr(), key.len() as u32, buffer.as_mut_ptr(), buffer.len() as u32)
    };
    if kept < 0 { None } else { Some(kept as usize) }
}

/// Granted by "settings", for a handler: the same as store and load, but kept for the player, apart from
/// every save, and shared by this mod's scripts alone.
pub fn setting_store(key: &str, data: &[u8]) {
    let (key_size, size) = (key.len() as u32, data.len() as u32);
    unsafe { jettison_setting_store(key.as_ptr(), key_size, data.as_ptr(), size) }
}

pub fn setting_load(key: &str, buffer: &mut [u8]) -> Option<usize> {
    let (key_size, capacity) = (key.len() as u32, buffer.len() as u32);
    let kept = unsafe { jettison_setting_load(key.as_ptr(), key_size, buffer.as_mut_ptr(), capacity) };
    if kept < 0 { None } else { Some(kept as usize) }
}

/// Granted by "time", for a handler: presentation's seconds since the run began, the same all through a
/// frame.
pub fn time_seconds() -> f64 {
    unsafe { jettison_time_seconds() }
}

/// The step the newest snapshot is after.
pub fn time_step() -> u64 {
    unsafe { jettison_time_step() }
}

/// Starts a timer of that name, or starts it again, heard as Time.Due once that many seconds have gone,
/// 0.1 at the least, and again each time they have if it repeats. One past the timers a script may have
/// traps.
pub fn timer_start(name: &str, seconds: f64, repeats: bool) {
    unsafe { jettison_timer_start(name.as_ptr(), name.len() as u32, seconds, repeats as i32) }
}

pub fn timer_stop(name: &str) {
    unsafe { jettison_timer_stop(name.as_ptr(), name.len() as u32) }
}

/// Granted by "ui", for a handler: opens a document of this script's own mod, in the mod's own files,
/// over the game, for an empty place, or in the place the game gives by that name. True once it is
/// open, and false where it is not and the script should go on: there are no screens (a server), the
/// player has just put the mod's away, too many are open, or the place is not given or is taken. A
/// document that is not the mod's traps.
pub fn ui_open(document: &str, place: &str) -> bool {
    let (size, place_size) = (document.len() as u32, place.len() as u32);
    unsafe { jettison_ui_open(document.as_ptr(), size, place.as_ptr(), place_size) != 0 }
}

pub fn ui_close(document: &str) {
    unsafe { jettison_ui_close(document.as_ptr(), document.len() as u32) }
}

/// Sets what the documents show under a name: "title", or "bids.who" for the row of the list "bids",
/// counted from 0. The row is passed over for a name in no list.
pub fn ui_text(name: &str, row: u32, text: &str) {
    let (size, text_size) = (name.len() as u32, text.len() as u32);
    unsafe { jettison_ui_text(name.as_ptr(), size, row, text.as_ptr(), text_size) }
}

pub fn ui_number(name: &str, row: u32, number: f64) {
    unsafe { jettison_ui_number(name.as_ptr(), name.len() as u32, row, number) }
}

pub fn ui_flag(name: &str, row: u32, flag: bool) {
    unsafe { jettison_ui_flag(name.as_ptr(), name.len() as u32, row, flag as i32) }
}

/// How many rows a list has: those past it go, and those it gains are empty.
pub fn ui_rows(list: &str, count: u32) {
    unsafe { jettison_ui_rows(list.as_ptr(), list.len() as u32, count) }
}

/// Tells an event of this mod's own by its name, of the type the definition lists, to each script that hears
/// it, after every other event of the frame. Its value is copied.
pub fn tell<T>(name: &str, value: &T) {
    unsafe { jettison_tell(name.as_ptr(), name.len() as u32, (value as *const T).cast()) }
}

/// What every mod's documents show from now on by that name, of the type the definition lists it with.
pub fn publish<T>(name: &str, value: &T) {
    unsafe { jettison_publish(name.as_ptr(), name.len() as u32, (value as *const T).cast()) }
}

/// Granted by "midi", for a handler of a script under ui/scripts alone: the name of a port there is now,
/// by its place from 0, as much of it as fits in the buffer. None past the last, and where there is no MIDI
/// or the player keeps it from the mod: then nothing opens or is sent either, and the script goes on.
pub fn midi_port(index: u32, buffer: &mut [u8]) -> Option<&str> {
    let size = unsafe { jettison_midi_port(index, buffer.as_mut_ptr(), buffer.len() as u32) };
    if size < 0 { None } else { core::str::from_utf8(&buffer[..buffer.len().min(size as usize)]).ok() }
}

/// Listens and sends to the port of that name from now on, each time it is plugged in: one the player has
/// chosen, and no other. Gives the number to call it by. Midi.Port says at once, and each time that
/// changes, whether it is there.
pub fn midi_open(name: &str) -> Option<u32> {
    let port = unsafe { jettison_midi_open(name.as_ptr(), name.len() as u32) };
    if port < 0 { None } else { Some(port as u32) }
}

/// How fast the port is sent system exclusive messages: so many bytes at a time, 1024 at the most, so many
/// seconds from one such piece to the next, and from one message's end to the next one's beginning. Unasked
/// it is what a cable carries, 28 bytes each 0.00896, and 0 between messages.
pub fn midi_pace(port: u32, piece: u32, every: f64, between: f64) {
    unsafe { jettison_midi_pace(port, piece, every, between) }
}

/// Sends a whole message, a note or a system exclusive one of any length, in its turn and in no time of the
/// script's. Gives its number, of which Midi.Sent says when it has gone; none where too many wait.
pub fn midi_send(port: u32, message: &[u8]) -> Option<u32> {
    let number = unsafe { jettison_midi_send(port, message.as_ptr(), message.len() as u32) };
    if number == 0 { None } else { Some(number) }
}

/// Sends one that is answered, once whatever was asked before at the port has been, by whichever mod. What
/// answers it is told by how it begins: each from its F0, one after the other, with FF for any data byte.
/// One of the last ones ends the question; after one of the more ones others come. It is given up once
/// nothing has come for so many seconds, since it was sent or since the last answer; and asked so many times
/// in all while nothing has come at all. Gives its number, which Midi.Answered has.
pub fn midi_ask(
    port: u32, message: &[u8], last: &[u8], more: &[u8], seconds: f64, tries: u32,
) -> Option<u32> {
    let (size, last_size, more_size) = (message.len() as u32, last.len() as u32, more.len() as u32);
    let (message, last, more) = (message.as_ptr(), last.as_ptr(), more.as_ptr());
    let number = unsafe {
        jettison_midi_ask(port, message, size, last, last_size, more, more_size, seconds, tries)
    };
    if number == 0 { None } else { Some(number) }
}

/// Stops what is sent or asked by that number. An instrument half way through one is told its end.
pub fn midi_stop(number: u32) {
    unsafe { jettison_midi_stop(number) }
}

/// While the script hears Midi.Heard or Midi.Answered: the message's bytes from a place on, as many as fit.
pub fn midi_read(from: u32, buffer: &mut [u8]) -> &[u8] {
    let count = unsafe { jettison_midi_read(from, buffer.as_mut_ptr(), buffer.len() as u32) };
    &buffer[..count as usize]
}

/// How many bytes of what is sent have gone.
pub fn midi_gone(number: u32) -> u32 {
    unsafe { jettison_midi_gone(number) }
}

/// How many bytes have come at a port of a message that has not ended.
pub fn midi_coming(port: u32) -> u32 {
    unsafe { jettison_midi_coming(port) }
}

/// Granted by "files", for a handler of a script under ui/scripts alone: writes a file whole, in place of one
/// of that name, in a folder of the mod's own among the player's. A name is of letters, digits, spaces and
/// -_.() and of 64 at the most; any other traps. False where the mod has all it may have.
pub fn file_write(name: &str, data: &[u8]) -> bool {
    let (name_size, size) = (name.len() as u32, data.len() as u32);
    unsafe { jettison_file_write(name.as_ptr(), name_size, data.as_ptr(), size) != 0 }
}

/// A file's size, and as many of its bytes from a place on as fit copied into the buffer.
pub fn file_read(name: &str, from: u32, buffer: &mut [u8]) -> Option<usize> {
    let (name_size, capacity) = (name.len() as u32, buffer.len() as u32);
    let size =
        unsafe { jettison_file_read(name.as_ptr(), name_size, from, buffer.as_mut_ptr(), capacity) };
    if size < 0 { None } else { Some(size as usize) }
}

/// The name of one of the mod's files, by its place from 0.
pub fn file_name(index: u32, buffer: &mut [u8]) -> Option<&str> {
    let size = unsafe { jettison_file_name(index, buffer.as_mut_ptr(), buffer.len() as u32) };
    if size < 0 { None } else { core::str::from_utf8(&buffer[..buffer.len().min(size as usize)]).ok() }
}

pub fn send_Test_Pong(command: &Test_Pong) {
    unsafe { jettison_send_Test_Pong(command) }
}

/// The entity's Test_Hold in the newest snapshot, given to f, whose answer is returned: the
/// copy is the host's only until the call returns, so f may not keep it.
pub fn read_Test_Hold<R>(entity: jettison_entity, f: impl for<'a> FnOnce(&'a Test_Hold<'a>) -> R) -> Option<R> {
    unsafe { jettison_read_Test_Hold(entity).as_ref() }.map(f)
}

/// The entities that have one in the newest snapshot, in the order of their identifiers, from
/// the first after the one given, or from the first of all for JETTISON_NO_ENTITY: as many as
/// the buffer holds, 256 at the most. Ask again after the last of them until there are none.
pub fn find_Test_Hold(after: jettison_entity, buffer: &mut [jettison_entity]) -> &[jettison_entity] {
    let count = unsafe { jettison_find_Test_Hold(after, buffer.as_mut_ptr(), buffer.len() as u32) };
    &buffer[..count as usize]
}

/// The layout of each type above, which the host checks a module's against as it loads: one
/// built against other bindings is refused for a type it uses whose layout has changed.
#[used]
#[unsafe(link_section = "jettison_layouts")]
static JETTISON_LAYOUTS: [u8; 463] = *b"\
    Action.Pressed 963ee347b93cd994\n\
    Midi.Answered 32656151c2f0d2cc\n\
    Midi.Heard 19aef3a27038261d\n\
    Midi.Port f7a3a8d122ff6036\n\
    Midi.Sent 3a77c37e8c009812\n\
    Mod.Ready 21576fd56042b0a8\n\
    Screen.Closed 99471096f38206fd\n\
    Screen.Pressed 45177724424aaee9\n\
    Screen.Ready a071eec22e8bf34f\n\
    Screen.Typed 73356e698c10f7f3\n\
    Script.Ready 124959d335a33e84\n\
    Script.Values 821f5a15ddcb8e95\n\
    Test.Hold f76533c0b959c634\n\
    Test.Ping d872d931b586c16b\n\
    Test.Pong 8cbf7cf4ae90bf3b\n\
    Time.Due 42855418864b5c6b\n\
";
