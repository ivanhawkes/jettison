//! What the mod larder offers other mods' scripts, generated from its definitions
//! (Script::LibraryRustModule) beside jettison_script.rs, by the same game, which the crate takes in
//! at its root as `mod jettison`. A mod that is off, that was stopped, that traps or that is at work
//! already gives none.
#![allow(non_snake_case, dead_code)]

use crate::jettison::*;

#[link(wasm_import_module = "jettison")]
unsafe extern "C" {
    #[link_name = "call:larder/add"]
    fn jettison_call_larder_add(value: *const Script_Values<'_>) -> i32;
    #[link_name = "call:larder/all"]
    fn jettison_call_larder_all(none: *const u8) -> *const Script_Values<'static>;
}

/// Granted by "call:larder/add", for a handler: true once it is done, and false where it could not be.
pub fn call_larder_add(value: &Script_Values<'_>) -> bool {
    unsafe { jettison_call_larder_add(value) != 0 }
}

/// Granted by "call:larder/all", for a handler: what it answers, given to f, whose answer is returned.
/// None where it gives none.
pub fn call_larder_all<R>(f: impl for<'a> FnOnce(&'a Script_Values<'a>) -> R) -> Option<R> {
    unsafe { jettison_call_larder_all(core::ptr::null()).as_ref() }.map(f)
}

// "larder/changed", an event of the mod's own: extern "C" fn handler(event: &Script_Values)

/// The shapes of each, which the host checks as it loads what was built against them.
#[used]
#[unsafe(link_section = "jettison_layouts")]
static JETTISON_LAYOUTS: [u8; 103] = *b"\
    call:larder/add 6b2b10aea9ae46d3\n\
    call:larder/all e19840e4dde764a3\n\
    hear:larder/changed 6b2b10aea9ae46d3\n\
";
