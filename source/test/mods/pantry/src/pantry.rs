//! A panel of the list that the library larder keeps, which its document has from what the library publishes, and
//! how much is wanted in all, asked of it. Its key adds flour, or what the console gives: pantry add rice 2.
#![no_std]

#[path = "../../../../engine/script/tests/scripts/jettison_script.rs"]
mod jettison;
mod larder;

use jettison::*;

/// How often it looks whether the larder is there, in seconds.
const LOOK: f64 = 1.0;

fn fill() {
    let whole = larder::call_larder_all(|list| list.values.as_slice().iter().map(|line| line.number).sum());
    ui_flag("without", 0, whole.is_none());
    ui_number("whole", 0, whole.unwrap_or(0.0));
}

#[unsafe(export_name = "on_ready")]
pub extern "C" fn on_ready(_: &Screen_Ready) {
    fill();
    ui_open("ui/pantry/pantry.rml", "panel");
    timer_start("look", LOOK, true);
}

/// No event says that the larder is off, so it is seen by asking.
#[unsafe(export_name = "on_due")]
pub extern "C" fn on_due(_: &Time_Due) {
    fill();
}

#[unsafe(export_name = "on_larder")]
pub extern "C" fn on_larder(_: &Mod_Ready) {
    fill();
}

#[unsafe(export_name = "on_changed")]
pub extern "C" fn on_changed(_: &Script_Values) {
    fill();
}

#[unsafe(export_name = "on_action")]
pub extern "C" fn on_action(event: &Action_Pressed) {
    let given = event.arguments.as_slice();
    let one = [Screen_Argument {
        text: given.first().map_or(jettison_string::new("flour"), |what| what.text),
        number: given.get(1).map_or(1.0, |many| many.number),
    }];
    if !larder::call_larder_add(&Script_Values { values: jettison_array_Screen_Argument::new(&one) }) {
        fill();
    }
}
