//! The script suite's module for finding things in Rust: the same calls as find.c.
#![no_std]

#[path = "jettison_script.rs"]
mod jettison;

use jettison::*;

/// How many there are, by arrays of so many, or -1 for two out of order.
#[unsafe(export_name = "count")]
pub extern "C" fn count(capacity: i32) -> i32 {
    let mut buffer = [JETTISON_NO_ENTITY; 300];
    let mut total = 0;
    let mut last = JETTISON_NO_ENTITY;
    loop {
        let found = find_Test_Hold(last, &mut buffer[..capacity as usize]);
        if found.is_empty() {
            return total;
        }
        for entity in found {
            if last != JETTISON_NO_ENTITY && *entity <= last {
                return -1;
            }
            last = *entity;
        }
        total += found.len() as i32;
    }
}

/// How many one answer holds, asked for 300.
#[unsafe(export_name = "most")]
pub extern "C" fn most() -> i32 {
    find_Test_Hold(JETTISON_NO_ENTITY, &mut [JETTISON_NO_ENTITY; 300]).len() as i32
}

/// The first after the entity given, or -1.
#[unsafe(export_name = "after")]
pub extern "C" fn after(entity: i32) -> i32 {
    find_Test_Hold(entity as u32, &mut [JETTISON_NO_ENTITY; 1]).first().map_or(-1, |found| *found as i32)
}

#[unsafe(export_name = "wild")]
pub extern "C" fn wild() {
    unsafe { jettison_find_Test_Hold(JETTISON_NO_ENTITY, 0x7fff_fff0 as *mut u32, 1) };
}

#[unsafe(export_name = "too_many")]
pub extern "C" fn too_many() {
    let mut buffer = [JETTISON_NO_ENTITY; 1];
    unsafe { jettison_find_Test_Hold(JETTISON_NO_ENTITY, buffer.as_mut_ptr(), 0x4000_0001) };
}

#[unsafe(export_name = "finds")]
pub extern "C" fn finds() -> f64 {
    most() as f64
}
