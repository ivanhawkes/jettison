//! The script suite's module for keys of the mod's own, in Rust: the same as actions.c.
#![no_std]

#[path = "jettison_script.rs"]
mod jettison;

use core::sync::atomic::{AtomicI32, Ordering::Relaxed};
use jettison::*;

static PRESSED: AtomicI32 = AtomicI32::new(0);
static SIZE: AtomicI32 = AtomicI32::new(0);
static VALUE: AtomicI32 = AtomicI32::new(0);

#[unsafe(export_name = "on_action")]
pub extern "C" fn on_action(event: &Action_Pressed) {
    PRESSED.fetch_add(1, Relaxed);
    SIZE.store(event.name.as_str().len() as i32, Relaxed);
    VALUE.store(event.arguments.as_slice().first().map_or(-1, |first| first.number as i32), Relaxed);
}

#[unsafe(export_name = "pressed")]
pub extern "C" fn pressed() -> i32 {
    PRESSED.load(Relaxed)
}

#[unsafe(export_name = "size")]
pub extern "C" fn size() -> i32 {
    SIZE.load(Relaxed)
}

#[unsafe(export_name = "value")]
pub extern "C" fn value() -> i32 {
    VALUE.load(Relaxed)
}
