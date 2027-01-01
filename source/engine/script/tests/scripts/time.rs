//! The script suite's module for time in Rust: the same handlers, calls and inputs as time.c.
#![no_std]

#[path = "jettison_script.rs"]
mod jettison;

use core::sync::atomic::{AtomicI32, Ordering::Relaxed};
use jettison::*;

static BEGUN: AtomicI32 = AtomicI32::new(0);
static TICKS: AtomicI32 = AtomicI32::new(0);
static ONCE: AtomicI32 = AtomicI32::new(0);
static ASKED: AtomicI32 = AtomicI32::new(0);

#[unsafe(export_name = "on_begun")]
pub extern "C" fn on_begun(_: &Script_Ready) {
    BEGUN.fetch_add(1, Relaxed);
    timer_start("tick", 0.5, true);
    timer_start("once", 0.25, false);
}

#[unsafe(export_name = "on_due")]
pub extern "C" fn on_due(event: &Time_Due) {
    match event.name.as_str() {
        "tick" => TICKS.fetch_add(1, Relaxed),
        "once" => ONCE.fetch_add(1, Relaxed),
        "x" => core::arch::wasm32::unreachable(),
        _ => ASKED.fetch_add(1, Relaxed),
    };
}

#[unsafe(export_name = "begun")]
pub extern "C" fn begun() -> i32 {
    BEGUN.load(Relaxed)
}

#[unsafe(export_name = "ticks")]
pub extern "C" fn ticks() -> i32 {
    TICKS.load(Relaxed)
}

#[unsafe(export_name = "once")]
pub extern "C" fn once() -> i32 {
    ONCE.load(Relaxed)
}

#[unsafe(export_name = "asked")]
pub extern "C" fn asked() -> i32 {
    ASKED.load(Relaxed)
}

#[unsafe(export_name = "milliseconds")]
pub extern "C" fn milliseconds() -> i32 {
    (time_seconds() * 1000.0) as i32
}

#[unsafe(export_name = "step")]
pub extern "C" fn step() -> i32 {
    time_step() as i32
}

/// A timer of its own for each of count names, of so many milliseconds.
#[unsafe(export_name = "start")]
pub extern "C" fn start(count: i32, milliseconds: i32) {
    for index in 0..count {
        let name = [b'a', b'0' + index as u8];
        timer_start(core::str::from_utf8(&name).unwrap_or(""), milliseconds as f64 / 1000.0, true);
    }
}

#[unsafe(export_name = "stop")]
pub extern "C" fn stop() {
    timer_stop("tick");
}

#[unsafe(export_name = "start_trap")]
pub extern "C" fn start_trap() {
    timer_start("x", 0.5, true);
}

#[unsafe(export_name = "start_nan")]
pub extern "C" fn start_nan() {
    timer_start("a", f64::NAN, true);
}

#[unsafe(export_name = "start_unnamed")]
pub extern "C" fn start_unnamed() {
    timer_start("", 0.5, true);
}

#[unsafe(export_name = "clock")]
pub extern "C" fn clock() -> f64 {
    time_seconds()
}

#[unsafe(export_name = "counts")]
pub extern "C" fn counts() -> f64 {
    time_step() as f64
}

#[unsafe(export_name = "starts")]
pub extern "C" fn starts() -> f64 {
    timer_start("a", 0.5, true);
    1.0
}

#[unsafe(export_name = "stops")]
pub extern "C" fn stops() -> f64 {
    timer_stop("tick");
    1.0
}
