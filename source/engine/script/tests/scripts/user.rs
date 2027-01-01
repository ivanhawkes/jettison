//! What the mod user offers other mods' scripts, generated from its definitions
//! (Script::LibraryRustModule) beside jettison_script.rs, by the same game, which the crate takes in
//! at its root as `mod jettison`. A mod that is off, that was stopped, that traps or that is at work
//! already gives none.
#![allow(non_snake_case, dead_code)]

use crate::jettison::*;

#[link(wasm_import_module = "jettison")]
unsafe extern "C" {
    #[link_name = "call:user/back"]
    fn jettison_call_user_back(none: *const u8) -> *const Script_Values<'static>;
}

/// Granted by "call:user/back", for a handler: what it answers, given to f, whose answer is returned.
/// None where it gives none.
pub fn call_user_back<R>(f: impl for<'a> FnOnce(&'a Script_Values<'a>) -> R) -> Option<R> {
    unsafe { jettison_call_user_back(core::ptr::null()).as_ref() }.map(f)
}

/// The shapes of each, which the host checks as it loads what was built against them.
#[used]
#[unsafe(link_section = "jettison_layouts")]
static JETTISON_LAYOUTS: [u8; 32] = *b"\
    call:user/back e19840e4dde764a3\n\
";
