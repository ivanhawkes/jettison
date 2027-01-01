//! The script suite's library in Rust: the same as library.c.
#![no_std]

#[path = "jettison_script.rs"]
mod jettison;
#[path = "user.rs"]
mod user;

use core::cell::UnsafeCell;
use core::ptr::null;
use jettison::*;
use user::*;

const ENTRIES: usize = 64;
const NAME: usize = 16;
const HUGE: usize = 40000;

type Entry = Screen_Argument<'static>;
type Values = Script_Values<'static>;

const NONE: Entry = Screen_Argument { text: jettison_string::new(""), number: 0.0 };

struct Library {
    entries: [Entry; ENTRIES],
    names: [[u8; NAME]; ENTRIES],
    count: usize,
    begun: i32,
    one: [Entry; 1],
    answer: Values,
}

struct Kept(UnsafeCell<Library>);

// The host calls one function at a time, on one thread.
unsafe impl Sync for Kept {}

static LIBRARY: Kept = Kept(UnsafeCell::new(Library {
    entries: [NONE; ENTRIES],
    names: [[0; NAME]; ENTRIES],
    count: 0,
    begun: 0,
    one: [NONE],
    answer: Script_Values { values: jettison_array_Screen_Argument::new(&[]) },
}));

static BIG: [u8; HUGE] = [b'a'; HUGE];

fn library() -> &'static mut Library {
    unsafe { &mut *LIBRARY.0.get() }
}

#[unsafe(export_name = "on_begun")]
pub extern "C" fn on_begun(_: &Script_Ready) {
    library().begun += 1;
}

#[unsafe(export_name = "add")]
pub extern "C" fn add(value: &Script_Values, caller: &jettison_string) {
    for given in value.values.as_slice() {
        let library = library();
        if library.count == ENTRIES {
            return;
        }
        let name = &mut library.names[library.count];
        let size = caller.as_bytes().len().min(NAME);
        name[..size].copy_from_slice(&caller.as_bytes()[..size]);
        let text = unsafe { jettison_string::from_raw(name.as_ptr(), size as u32) };
        library.entries[library.count] = Screen_Argument { text, number: given.number };
        library.count += 1;
    }
    let entries = &library().entries[..library().count];
    let Some(last) = entries.last() else { return };
    tell("changed", &Script_Values { values: jettison_array_Screen_Argument::new(&[*last]) });
    let total = [Screen_Argument { number: entries.iter().map(|each| each.number).sum(), ..NONE }];
    publish("total", &Script_Values { values: jettison_array_Screen_Argument::new(&total) });
}

#[unsafe(export_name = "all")]
pub extern "C" fn all(_: *const u8, _: &jettison_string) -> *const Values {
    let library = library();
    library.answer.values = jettison_array_Screen_Argument::new(&library.entries[..library.count]);
    &library.answer
}

/// A later version of it, offered beside the first: no more of them than it is given the number of.
#[unsafe(export_name = "some")]
pub extern "C" fn some(value: &Script_Values, _: &jettison_string) -> *const Values {
    let library = library();
    let most = (value.values.as_slice()[0].number as usize).min(library.count);
    library.answer.values = jettison_array_Screen_Argument::new(&library.entries[..most]);
    &library.answer
}

/// By the library's own grant, whoever calls.
#[unsafe(export_name = "bid")]
pub extern "C" fn bid(value: &Test_Ping, caller: &jettison_string) {
    send_Test_Pong(&Test_Pong {
        ship: value.ship,
        total: value.count,
        text: *caller,
        items: jettison_array_Test_Inner::new(&[]),
        sender: Sim_Controller { kind: Sim_ControllerKind_None, slot: 0 },
        order: Test_Order { by: Sim_Controller { kind: Sim_ControllerKind_None, slot: 0 }, amount: 0 },
        orders: jettison_array_Test_Order::new(&[]),
        why: Sim_Reason { key: jettison_string::new(""), arguments: jettison_array_Sim_ReasonArgument::new(&[]) },
    });
}

/// What it read itself, handed on as it is.
#[unsafe(export_name = "hold")]
pub extern "C" fn hold(value: &Test_Ping, _: &jettison_string) -> *const Test_Hold<'static> {
    unsafe { jettison_read_Test_Hold(value.ship) }
}

#[unsafe(export_name = "odd")]
pub extern "C" fn odd(value: &Script_Values, _: &jettison_string) -> *const Values {
    let library = library();
    library.one = [NONE];
    match value.values.as_slice()[0].number as i32 {
        0 => return null(),
        1 => core::arch::wasm32::unreachable(),
        2 => return 0x7fff_fff0 as *const Values,
        3 => library.one[0].text = unsafe { jettison_string::from_raw(BIG.as_ptr(), HUGE as u32) },
        4 => loop {
            core::hint::black_box(0);
        },
        6 => {
            for _ in 0..1000 {
                tell("changed", value);
            }
        }
        7 => tell("gone", value),
        8 => publish("gone", value),
        _ => {
            for turn in 0..1000 {
                core::hint::black_box(turn);
            }
            library.one[0].number = library.begun as f64;
        }
    }
    library.answer.values = jettison_array_Screen_Argument::new(&library.one);
    &library.answer
}

/// Another mod's answer, handed on: none where that one is at work.
#[unsafe(export_name = "come_round")]
pub extern "C" fn come_round(_: *const u8, _: &jettison_string) -> *const Values {
    call_user_back(|answer| {
        let library = library();
        library.one = [Screen_Argument { text: jettison_string::new(""), number: answer.values.as_slice()[0].number }];
        library.answer.values = jettison_array_Screen_Argument::new(&library.one);
        &library.answer as *const Values
    })
    .unwrap_or(null())
}
