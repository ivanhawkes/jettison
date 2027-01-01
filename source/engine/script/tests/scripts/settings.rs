//! The script suite's module for what a mod keeps for the player, in Rust: the same calls as settings.c.
#![no_std]

#[path = "jettison_script.rs"]
mod jettison;

use jettison::*;

static BYTES: [u8; 4096] = [0; 4096];

#[unsafe(export_name = "keep")]
pub extern "C" fn keep(value: i32) {
    setting_store("colour", &value.to_le_bytes());
}

/// The value kept, or -1 for none.
#[unsafe(export_name = "kept")]
pub extern "C" fn kept() -> i32 {
    let mut bytes = [0u8; 4];
    if setting_load("colour", &mut bytes) == Some(4) { i32::from_le_bytes(bytes) } else { -1 }
}

#[unsafe(export_name = "drop")]
pub extern "C" fn drop() {
    setting_store("colour", &[]);
}

/// So many keys, each of size bytes.
#[unsafe(export_name = "hoard")]
pub extern "C" fn hoard(keys: i32, size: i32) {
    for index in 0..keys {
        let key = [b'k', b'0' + index as u8];
        setting_store(core::str::from_utf8(&key).unwrap_or(""), &BYTES[..size as usize]);
    }
}

#[unsafe(export_name = "unnamed")]
pub extern "C" fn unnamed() {
    setting_store("", &[1]);
}

#[unsafe(export_name = "keeps")]
pub extern "C" fn keeps() -> f64 {
    keep(1);
    1.0
}

#[unsafe(export_name = "reads")]
pub extern "C" fn reads() -> f64 {
    kept() as f64
}
