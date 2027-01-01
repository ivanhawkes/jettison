//! Who did how much, in Rust: the same as meter.c, an event's amounts added up by the name each came from,
//! with every one's share, its rate a second and a bar that moves.
#![no_std]

#[path = "../../../../engine/script/tests/scripts/jettison_script.rs"]
mod jettison;

use core::cell::UnsafeCell;
use jettison::*;

const DOCUMENT: &str = "ui/meter/meter.rml";
const COLOURS: [&str; 4] = ["#89b4fa", "#a6e3a1", "#fab387", "#cba6f7"];

/// How often the bars move, in seconds, and how much of the way to where they belong they go each time.
const FRAME: f64 = 0.1;
const EASE: f64 = 0.4;

/// Rows, and the bytes of a name's that are kept. What has no row left is in the whole that shares are of.
const SOURCES: usize = 12;
const NAME: usize = 32;

#[derive(Clone, Copy)]
struct Source {
    name: [u8; NAME],
    size: usize,
    amount: f64,
    width: f64,
}

const NONE: Source = Source { name: [0; NAME], size: 0, amount: 0.0, width: 0.0 };

impl Source {
    fn name(&self) -> &str {
        core::str::from_utf8(&self.name[..self.size]).unwrap_or("")
    }
}

/// What the meter holds, for as long as the script's handlers' instance is kept: the sources, the largest
/// amount first, and what the player has settled.
struct Meter {
    sources: [Source; SOURCES],
    count: usize,
    whole: f64,
    began: f64,
    last: f64,
    colour: u8,
    away: bool,
}

struct Kept(UnsafeCell<Meter>);

// The host calls one handler at a time, on one thread.
unsafe impl Sync for Kept {}

static METER: Kept = Kept(UnsafeCell::new(Meter {
    sources: [NONE; SOURCES],
    count: 0,
    whole: 0.0,
    began: 0.0,
    last: 0.0,
    colour: 0,
    away: false,
}));

fn meter() -> &'static mut Meter {
    unsafe { &mut *METER.0.get() }
}

/// As much of a name as is kept, cut between two characters.
fn kept(name: &str) -> &str {
    let mut size = name.len().min(NAME);
    while !name.is_char_boundary(size) {
        size -= 1;
    }
    &name[..size]
}

impl Meter {
    /// The rows as the amounts are, each bar a part of the way to its width.
    fn fill(&mut self) {
        let largest = self.sources[0].amount;
        let seconds = (self.last - self.began).max(1.0);
        ui_rows("sources", self.count as u32);
        for (row, source) in (0u32..).zip(&mut self.sources[..self.count]) {
            source.width += EASE * (100.0 * source.amount / largest - source.width);
            ui_text("sources.name", row, source.name());
            ui_number("sources.amount", row, source.amount);
            ui_number("sources.share", row, 100.0 * source.amount / self.whole);
            ui_number("sources.rate", row, source.amount / seconds);
            ui_number("sources.width", row, source.width);
        }
    }

    /// An amount that is none, or is not a number, adds nothing.
    fn add(&mut self, name: &str, amount: f64) {
        if !(amount > 0.0 && amount <= 1e300) {
            return;
        }
        let name = kept(name);
        self.last = time_seconds();
        if self.whole == 0.0 {
            self.began = self.last;
        }
        self.whole += amount;
        let mut at = match self.sources[..self.count].iter().position(|source| source.name() == name) {
            Some(at) => at,
            None if self.count == SOURCES => return,
            None => {
                let source = &mut self.sources[self.count];
                *source = NONE;
                source.name[..name.len()].copy_from_slice(name.as_bytes());
                source.size = name.len();
                self.count += 1;
                self.count - 1
            }
        };
        self.sources[at].amount += amount;
        while at > 0 && self.sources[at - 1].amount < self.sources[at].amount {
            self.sources.swap(at - 1, at);
            at -= 1;
        }
    }

    fn show(&mut self) {
        ui_text("colour", 0, COLOURS[self.colour as usize]);
        if self.away {
            ui_close(DOCUMENT);
            timer_stop("bars");
            return;
        }
        self.fill();
        ui_open(DOCUMENT, "panel");
        timer_start("bars", FRAME, true);
    }
}

/// What the player settled in a run before. What is not as this release keeps it is as if there were none.
#[unsafe(export_name = "on_start")]
pub extern "C" fn on_start(_: &Script_Ready) {
    let meter = meter();
    let mut settled = [0; 2];
    if setting_load("settled", &mut settled) == Some(settled.len()) && (settled[0] as usize) < COLOURS.len() {
        meter.colour = settled[0];
        meter.away = settled[1] != 0;
    }
}

#[unsafe(export_name = "on_ready")]
pub extern "C" fn on_ready(_: &Screen_Ready) {
    meter().show();
}

#[unsafe(export_name = "on_due")]
pub extern "C" fn on_due(_: &Time_Due) {
    meter().fill();
}

#[unsafe(export_name = "on_action")]
pub extern "C" fn on_action(event: &Action_Pressed) {
    let meter = meter();
    match (event.name.as_str(), event.arguments.as_slice()) {
        ("add", [name, amount]) => return meter.add(name.text.as_str(), amount.number),
        ("clear", _) => {
            meter.count = 0;
            meter.whole = 0.0;
            return;
        }
        ("toggle", _) => meter.away = !meter.away,

        // The next colour for a key, or the one the console names by its number.
        ("colour", []) => meter.colour = (meter.colour + 1) % COLOURS.len() as u8,
        ("colour", [colour, ..]) if colour.number >= 1.0 && colour.number <= COLOURS.len() as f64 => {
            meter.colour = colour.number as u8 - 1;
        }
        _ => return,
    }
    setting_store("settled", &[meter.colour, meter.away as u8]);
    meter.show();
}

/// An event of the game's with an amount and who it came from: here the app suite's, which its definition
/// names beside these.
#[unsafe(export_name = "on_amount")]
pub extern "C" fn on_amount(event: &Test_Ping) {
    meter().add(event.text.as_str(), event.value);
}
