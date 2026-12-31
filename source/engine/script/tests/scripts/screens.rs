//! The script suite's module for a screen of the mod's own in Rust: the same calls as screens.c.
#![no_std]

#[path = "jettison_script.rs"]
mod jettison;

use jettison::*;

#[unsafe(export_name = "on_ready")]
pub extern "C" fn on_ready(_: &Screen_Ready) {
    ui_text("title", 0, "Bids");
    ui_rows("bids", 2);
    ui_text("bids.who", 1, "Anna");
    ui_number("bids.offer", 1, 12.5);
    ui_flag("open", 0, true);
    if !ui_open("ui/bids.rml", "console") {
        log(JETTISON_INFO, "goes on without");
    }
}

/// Says back what was pressed: its name, and its first argument's text and number.
#[unsafe(export_name = "on_pressed")]
pub extern "C" fn on_pressed(event: &Screen_Pressed) {
    ui_text("pressed", 0, event.name.as_str());
    if let Some(first) = event.arguments.as_slice().first() {
        ui_text("argument", 0, first.text.as_str());
        ui_number("number", 0, first.number);
    }
}

#[unsafe(export_name = "on_typed")]
pub extern "C" fn on_typed(event: &Screen_Typed) {
    ui_text("typed", event.row, event.text.as_str());
    ui_number("number", 0, event.number);
    ui_flag("flag", 0, event.flag);
}

#[unsafe(export_name = "on_closed")]
pub extern "C" fn on_closed(event: &Screen_Closed) {
    ui_flag("by_player", 0, event.byPlayer);
    ui_close(event.document.as_str());
}

/// Calls refused: a text that is not UTF-8, one past the end of memory, and one while it answers.
#[unsafe(export_name = "bad_text")]
pub extern "C" fn bad_text() {
    let bytes = b"\xc3(";
    unsafe { jettison_ui_text(b"title".as_ptr(), 5, 0, bytes.as_ptr(), bytes.len() as u32) }
}

#[unsafe(export_name = "wild_text")]
pub extern "C" fn wild_text() {
    unsafe { jettison_ui_text(b"title".as_ptr(), 5, 0, 0x7fff_fff0 as *const u8, 100) }
}

#[unsafe(export_name = "asks")]
pub extern "C" fn asks() -> f64 {
    if ui_open("ui/bids.rml", "") { 1.0 } else { 0.0 }
}
