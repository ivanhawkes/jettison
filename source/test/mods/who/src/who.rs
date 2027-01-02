//! Asks an instrument what it is, by the question MIDI has for that and most answer (docs/midi-mods.md).
#![no_std]
// The bindings' constants have the names the engine has for them.
#![allow(non_upper_case_globals)]

#[path = "../../../../../assets/bindings/jettison_midi.rs"]
mod midi;
#[path = "../../../../engine/script/tests/scripts/jettison_script.rs"]
mod jettison;

use jettison::*;

/// To every instrument at the port, 7F: who are you? And how the answer begins, FF for the instrument's own
/// number.
const ASK: [u8; 6] = [0xf0, 0x7e, 0x7f, 0x06, 0x01, 0xf7];
const ANSWER: [u8; 5] = [0xf0, 0x7e, 0xff, 0x06, 0x02];

#[unsafe(export_name = "on_ready")]
pub extern "C" fn on_ready(_: &Screen_Ready) {
    let mut buffer = [0; 64];
    let mut count = 0;
    while let Some(name) = midi_port(count, &mut buffer) {
        ui_rows("ports", count + 1);
        ui_text("ports.name", count, name);
        count += 1;
    }
    ui_text("answer", 0, if count == 0 { "There is no instrument." } else { "" });
    ui_open("ui/who/who.rml", "");
}

/// The player chose a port. Only now is anything sent.
#[unsafe(export_name = "on_pressed")]
pub extern "C" fn on_pressed(event: &Screen_Pressed) {
    if let ("ask", [name]) = (event.name.as_str(), event.arguments.as_slice()) {
        if let Some(port) = midi_open(name.text.as_str()) {
            midi_ask(port, &ASK, &ANSWER, &[], 1.0, 2);
            ui_text("answer", 0, "Asking.");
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
