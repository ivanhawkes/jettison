//! A window for sharing out goods, in Rust: the same as loot.c, a table with a filter over it, and an
//! offer for the one chosen. The definition grants "ui" alone, and the document (ui/loot/loot.rml)
//! shows what is set here by the data model of the script's name.
#![no_std]

#[path = "../../../../engine/script/tests/scripts/jettison_script.rs"]
mod jettison;

use core::cell::UnsafeCell;
use jettison::*;

const DOCUMENT: &str = "ui/loot/loot.rml";
const OFFERS: &str = "ui/loot/offers.rml";
const GOODS: [&str; 6] = ["copper wire", "copper sheet", "cobalt", "lamp oil", "sailcloth", "tin sheet"];

/// What the window holds, for as long as the script's handlers' instance is kept.
struct Window {
    offers: [f64; GOODS.len()],
    filter: [u8; 32],
    filter_size: usize,
    chosen: Option<usize>,
    offer: f64,
}

struct Kept(UnsafeCell<Window>);

// The host calls one handler at a time, on one thread.
unsafe impl Sync for Kept {}

static WINDOW: Kept = Kept(UnsafeCell::new(Window {
    offers: [0.0; GOODS.len()],
    filter: [0; 32],
    filter_size: 0,
    chosen: None,
    offer: 0.0,
}));

fn window() -> &'static mut Window {
    unsafe { &mut *WINDOW.0.get() }
}

impl Window {
    fn filter(&self) -> &str {
        core::str::from_utf8(&self.filter[..self.filter_size]).unwrap_or("")
    }

    /// The rows that pass the filter: the count first, and then each one's values.
    fn fill(&self) {
        let passing = || GOODS.iter().zip(self.offers).filter(|(name, _)| name.contains(self.filter()));
        ui_rows("goods", passing().count() as u32);
        for (row, (name, offer)) in (0u32..).zip(passing()) {
            ui_text("goods.name", row, name);
            ui_number("goods.offer", row, offer);
        }
    }

    /// The goods with an offer, on a panel of the HUD that the player puts where they like.
    fn show_offers(&self) {
        let offered = || GOODS.iter().zip(self.offers).filter(|(_, offer)| *offer > 0.0);
        ui_rows("offers", offered().count() as u32);
        for (row, (name, offer)) in (0u32..).zip(offered()) {
            ui_text("offers.name", row, name);
            ui_number("offers.amount", row, offer);
        }
        ui_open(OFFERS, "panel");
    }

    /// Where there is nothing to show it on, as on a server, the window does not open, and nothing is
    /// lost.
    fn show(&self) {
        self.fill();
        ui_open(DOCUMENT, "");
    }
}

/// What a field is bound to is set before the player can type in it.
#[unsafe(export_name = "on_ready")]
pub extern "C" fn on_ready(_: &Screen_Ready) {
    let window = window();
    ui_text("filter", 0, window.filter());
    ui_text("chosen", 0, "");
    ui_number("offer", 0, window.offer);
}

#[unsafe(export_name = "on_pressed")]
pub extern "C" fn on_pressed(event: &Screen_Pressed) {
    let window = window();
    match (event.name.as_str(), event.arguments.as_slice()) {
        ("open", _) => window.show(),
        ("close", _) => ui_close(DOCUMENT),
        ("choose", [good]) => {
            window.chosen = GOODS.iter().position(|name| *name == good.text.as_str());
            ui_text("chosen", 0, good.text.as_str());
        }
        ("bid", _) => {
            if let Some(chosen) = window.chosen {
                window.offers[chosen] = window.offer;
                window.fill();
                window.show_offers();
            }
        }
        _ => {}
    }
}

/// The document shows what is typed already; the filter's rows are this script's to change.
#[unsafe(export_name = "on_typed")]
pub extern "C" fn on_typed(event: &Screen_Typed) {
    let window = window();
    let text = event.text.as_str().as_bytes();
    match event.name.as_str() {
        "offer" => window.offer = event.number,
        "filter" if text.len() <= window.filter.len() => {
            window.filter[..text.len()].copy_from_slice(text);
            window.filter_size = text.len();
            window.fill();
        }
        _ => {}
    }
}

/// The game says that there is something to share out: an event of the app suite's, which its definition
/// names beside these.
#[unsafe(export_name = "on_called")]
pub extern "C" fn on_called(_: &Test_Ping) {
    window().show();
}
