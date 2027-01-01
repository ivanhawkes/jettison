//! The script suite's mod that calls on its library, and offers it something in turn, in Rust: the same as
//! caller.c but for giving nothing where something is due, which safe code cannot.
#![no_std]

#[path = "jettison_script.rs"]
mod jettison;
#[path = "tally.rs"]
mod tally;

use core::cell::UnsafeCell;
use jettison::*;
use tally::*;

struct Kept(UnsafeCell<([Screen_Argument<'static>; 1], Script_Values<'static>)>);

// The host calls one function at a time, on one thread.
unsafe impl Sync for Kept {}

static ANSWER: Kept = Kept(UnsafeCell::new((
    [Screen_Argument { text: jettison_string::new(""), number: 0.0 }],
    Script_Values { values: jettison_array_Screen_Argument::new(&[]) },
)));

static MUCH: [u8; 40000] = [b'a'; 40000];

fn with_number<R>(number: f64, f: impl FnOnce(&Script_Values) -> R) -> R {
    let one = [Screen_Argument { text: jettison_string::new(""), number }];
    f(&Script_Values { values: jettison_array_Screen_Argument::new(&one) })
}

fn ping(ship: i32, count: i64) -> Test_Ping<'static> {
    Test_Ping {
        ship: ship as u32,
        count,
        value: 0.0,
        text: jettison_string::new(""),
        numbers: jettison_array_int32_t::new(&[]),
        inner: Test_Inner { mood: Test_Mood_Calm, weight: 0 },
        r#where: jettison_dvec3 { x: 0.0, y: 0.0, z: 0.0 },
        flag: false,
    }
}

/// What is offered to the library.
#[unsafe(export_name = "back")]
pub extern "C" fn back(_: *const u8, caller: &jettison_string) -> *const Script_Values<'static> {
    let (one, answer) = unsafe { &mut *ANSWER.0.get() };
    one[0].number = caller.as_bytes().len() as f64;
    answer.values = jettison_array_Screen_Argument::new(one);
    answer
}

#[unsafe(export_name = "add")]
pub extern "C" fn add(amount: i32) -> i32 {
    with_number(amount as f64, call_tally_add) as i32
}

/// How many entries there are, their sum, and the length of the name the last was added by: -1 for no answer.
#[unsafe(export_name = "count")]
pub extern "C" fn count() -> i32 {
    call_tally_all(|all| all.values.as_slice().len() as i32).unwrap_or(-1)
}

#[unsafe(export_name = "sum")]
pub extern "C" fn sum() -> i32 {
    call_tally_all(|all| all.values.as_slice().iter().map(|each| each.number).sum::<f64>() as i32).unwrap_or(0)
}

#[unsafe(export_name = "last")]
pub extern "C" fn last() -> i32 {
    call_tally_all(|all| all.values.as_slice().last().map(|each| each.text.as_bytes().len() as i32))
        .flatten()
        .unwrap_or(-1)
}

#[unsafe(export_name = "bid")]
pub extern "C" fn bid(ship: i32, amount: i32) -> i32 {
    call_tally_bid(&ping(ship, amount as i64)) as i32
}

#[unsafe(export_name = "hold")]
pub extern "C" fn hold(ship: i32) -> i32 {
    call_tally_hold(&ping(ship, 0), |held| held.cargo as i32 + held.owner.as_bytes().len() as i32).unwrap_or(-1)
}

#[unsafe(export_name = "odd")]
pub extern "C" fn odd(which: i32) -> i32 {
    with_number(which as f64, |value| call_tally_odd(value, |answer| answer.values.as_slice()[0].number as i32))
        .unwrap_or(-1)
}

/// So many calls that each take the library a while.
#[unsafe(export_name = "many")]
pub extern "C" fn many(times: i32) -> i32 {
    for _ in 0..times {
        odd(5);
    }
    times
}

#[unsafe(export_name = "around")]
pub extern "C" fn around() -> i32 {
    call_tally_round(|answer| answer.values.as_slice()[0].number as i32).unwrap_or(-1)
}

#[unsafe(export_name = "asks")]
pub extern "C" fn asks() -> f64 {
    count() as f64
}

struct Heard(UnsafeCell<(i32, i32, i32)>);

// The host calls one function at a time, on one thread.
unsafe impl Sync for Heard {}

static HEARD: Heard = Heard(UnsafeCell::new((0, 0, 0)));

/// What the library tells, each answered by adding as many times as it was told to.
#[unsafe(export_name = "on_changed")]
pub extern "C" fn on_changed(event: &Script_Values) {
    let (count, last, echo) = unsafe { &mut *HEARD.0.get() };
    *count += 1;
    *last = event.values.as_slice()[0].number as i32;
    if *echo > 0 {
        *echo -= 1;
        add(*last + 1);
    }
}

#[unsafe(export_name = "echo")]
pub extern "C" fn echo(times: i32) -> i32 {
    unsafe { (*HEARD.0.get()).2 = times };
    times
}

/// How many it heard, in hundreds, and the last's number.
#[unsafe(export_name = "heard")]
pub extern "C" fn heard() -> i32 {
    let (count, last, _) = unsafe { *HEARD.0.get() };
    count * 100 + last
}

/// The same by the library's second version, of so many at the most.
#[unsafe(export_name = "some")]
pub extern "C" fn some(most: i32) -> i32 {
    with_number(most as f64, |value| call_tally_all_2(value, |all| all.values.as_slice().len() as i32)).unwrap_or(-1)
}

static READY: core::sync::atomic::AtomicI32 = core::sync::atomic::AtomicI32::new(0);

/// How often it was told that the library is there, in hundreds, and how many entries it then had.
#[unsafe(export_name = "on_ready")]
pub extern "C" fn on_ready(event: &Mod_Ready) {
    let times = ready() / 100 + if event.r#mod.as_bytes() == b"tally" { 1 } else { 100 };
    READY.store(times * 100 + count(), core::sync::atomic::Ordering::Relaxed);
}

#[unsafe(export_name = "ready")]
pub extern "C" fn ready() -> i32 {
    READY.load(core::sync::atomic::Ordering::Relaxed)
}

/// More than a mod may hand another.
#[unsafe(export_name = "much")]
pub extern "C" fn much() -> i32 {
    let text = unsafe { jettison_string::from_raw(MUCH.as_ptr(), MUCH.len() as u32) };
    let one = [Screen_Argument { text, number: 0.0 }];
    call_tally_add(&Script_Values { values: jettison_array_Screen_Argument::new(&one) }) as i32
}
