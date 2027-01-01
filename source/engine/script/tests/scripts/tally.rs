//! What the mod tally offers other mods' scripts, generated from its definitions
//! (Script::LibraryRustModule) beside jettison_script.rs, by the same game, which the crate takes in
//! at its root as `mod jettison`. A mod that is off, that was stopped, that traps or that is at work
//! already gives none.
#![allow(non_snake_case, dead_code)]

use crate::jettison::*;

#[link(wasm_import_module = "jettison")]
unsafe extern "C" {
    #[link_name = "call:tally/add"]
    fn jettison_call_tally_add(value: *const Script_Values<'_>) -> i32;
    #[link_name = "call:tally/all"]
    fn jettison_call_tally_all(none: *const u8) -> *const Script_Values<'static>;
    #[link_name = "call:tally/bid"]
    fn jettison_call_tally_bid(value: *const Test_Ping<'_>) -> i32;
    #[link_name = "call:tally/hold"]
    fn jettison_call_tally_hold(value: *const Test_Ping<'_>) -> *const Test_Hold<'static>;
    #[link_name = "call:tally/odd"]
    fn jettison_call_tally_odd(value: *const Script_Values<'_>) -> *const Script_Values<'static>;
    #[link_name = "call:tally/round"]
    fn jettison_call_tally_round(none: *const u8) -> *const Script_Values<'static>;
    #[link_name = "call:tally/all@2"]
    fn jettison_call_tally_all_2(value: *const Script_Values<'_>) -> *const Script_Values<'static>;
}

/// Granted by "call:tally/add", for a handler: true once it is done, and false where it could not be.
pub fn call_tally_add(value: &Script_Values<'_>) -> bool {
    unsafe { jettison_call_tally_add(value) != 0 }
}

/// Granted by "call:tally/all", for a handler: what it answers, given to f, whose answer is returned.
/// None where it gives none.
pub fn call_tally_all<R>(f: impl for<'a> FnOnce(&'a Script_Values<'a>) -> R) -> Option<R> {
    unsafe { jettison_call_tally_all(core::ptr::null()).as_ref() }.map(f)
}

/// Granted by "call:tally/bid", for a handler: true once it is done, and false where it could not be.
pub fn call_tally_bid(value: &Test_Ping<'_>) -> bool {
    unsafe { jettison_call_tally_bid(value) != 0 }
}

/// Granted by "call:tally/hold", for a handler: what it answers, given to f, whose answer is returned.
/// None where it gives none.
pub fn call_tally_hold<R>(value: &Test_Ping<'_>, f: impl for<'a> FnOnce(&'a Test_Hold<'a>) -> R) -> Option<R> {
    unsafe { jettison_call_tally_hold(value).as_ref() }.map(f)
}

/// Granted by "call:tally/odd", for a handler: what it answers, given to f, whose answer is returned.
/// None where it gives none.
pub fn call_tally_odd<R>(value: &Script_Values<'_>, f: impl for<'a> FnOnce(&'a Script_Values<'a>) -> R) -> Option<R> {
    unsafe { jettison_call_tally_odd(value).as_ref() }.map(f)
}

/// Granted by "call:tally/round", for a handler: what it answers, given to f, whose answer is returned.
/// None where it gives none.
pub fn call_tally_round<R>(f: impl for<'a> FnOnce(&'a Script_Values<'a>) -> R) -> Option<R> {
    unsafe { jettison_call_tally_round(core::ptr::null()).as_ref() }.map(f)
}

/// Granted by "call:tally/all@2", for a handler: what it answers, given to f, whose answer is returned.
/// None where it gives none.
pub fn call_tally_all_2<R>(value: &Script_Values<'_>, f: impl for<'a> FnOnce(&'a Script_Values<'a>) -> R) -> Option<R> {
    unsafe { jettison_call_tally_all_2(value).as_ref() }.map(f)
}

// "tally/changed", an event of the mod's own: extern "C" fn handler(event: &Script_Values)

/// The shapes of each, which the host checks as it loads what was built against them.
#[used]
#[unsafe(link_section = "jettison_layouts")]
static JETTISON_LAYOUTS: [u8; 265] = *b"\
    call:tally/add 6b2b10aea9ae46d3\n\
    call:tally/all e19840e4dde764a3\n\
    call:tally/bid 2aad7986784d94d2\n\
    call:tally/hold b7a96b4923024723\n\
    call:tally/odd f3ed8c7f3c9adc39\n\
    call:tally/round e19840e4dde764a3\n\
    call:tally/all@2 f3ed8c7f3c9adc39\n\
    hear:tally/changed 6b2b10aea9ae46d3\n\
";
