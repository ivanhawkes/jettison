//! The script suite's module for MIDI, files and the library that goes with them, in Rust: the same calls as
//! midi.c.
#![no_std]

#[path = "../../../../../assets/bindings/jettison_midi.rs"]
mod midi;
#[path = "jettison_script.rs"]
mod jettison;

use core::cell::UnsafeCell;
use jettison::*;

/// As much as the longest message the suite has.
const MOST: usize = 300_000;

struct State {
    message: UnsafeCell<[u8; MOST]>,
    told: UnsafeCell<i32>,
}

// The host calls one handler at a time.
unsafe impl Sync for State {}

static STATE: State = State { message: UnsafeCell::new([0; MOST]), told: UnsafeCell::new(0) };

#[allow(clippy::mut_from_ref)]
fn message() -> &'static mut [u8; MOST] {
    unsafe { &mut *STATE.message.get() }
}

fn tell(told: i32) {
    unsafe { *STATE.told.get() = told }
}

/// The port's number, or -1.
#[unsafe(export_name = "open")]
pub extern "C" fn open(index: i32) -> i32 {
    let mut name = [0; 64];
    match midi_port(index as u32, &mut name) {
        None => -2,
        Some(name) => midi_open(name).map_or(-1, |port| port as i32),
    }
}

#[unsafe(export_name = "send")]
pub extern "C" fn send(port: i32, size: i32) -> i32 {
    let bytes = &mut message()[..size as usize];
    bytes.fill(5);
    bytes[0] = 0xf0;
    bytes[size as usize - 1] = 0xf7;
    midi_send(port as u32, bytes).unwrap_or(0) as i32
}

#[unsafe(export_name = "ask")]
pub extern "C" fn ask(port: i32) -> i32 {
    let port = port as u32;
    midi_pace(port, 16, 0.01, 0.05);
    let last = [0xf0, 0x7d, 2, 0xf0, 0x7d, 3];
    midi_ask(port, &[0xf0, 0x7d, 1, 0xf7], &last, &[0xf0, 0xff, 4], 0.5, 2).unwrap_or(0) as i32
}

#[unsafe(export_name = "stop")]
pub extern "C" fn stop(number: i32) {
    midi_stop(number as u32);
}

#[unsafe(export_name = "gone")]
pub extern "C" fn gone(number: i32) -> i32 {
    midi_gone(number as u32) as i32
}

#[unsafe(export_name = "coming")]
pub extern "C" fn coming(port: i32) -> i32 {
    midi_coming(port as u32) as i32
}

/// What it was last told, as a number of digits.
#[unsafe(export_name = "told")]
pub extern "C" fn told() -> i32 {
    unsafe { *STATE.told.get() }
}

/// Of nothing outside a handler of one.
#[unsafe(export_name = "unheard")]
pub extern "C" fn unheard() -> i32 {
    midi_read(0, message()).len() as i32
}

#[unsafe(export_name = "on_port")]
pub extern "C" fn on_port(event: &Midi_Port) {
    tell(1000 + event.port as i32 * 100 + event.listens as i32 * 10 + event.sends as i32);
}

/// The message's bytes added up, read in two parts.
#[unsafe(export_name = "on_heard")]
pub extern "C" fn on_heard(event: &Midi_Heard) {
    let (head, tail) = message().split_at_mut(3);
    let first = midi_read(0, head);
    let rest = midi_read(first.len() as u32, tail);
    let whole = first.len() + rest.len() == event.size as usize;
    let sum: i32 = first.iter().chain(rest).map(|byte| *byte as i32).sum();
    tell(if whole { sum } else { sum - 1 });
}

#[unsafe(export_name = "on_answered")]
pub extern "C" fn on_answered(event: &Midi_Answered) {
    let size = midi_read(0, message()).len() as u32;
    tell((event.question * 1000 + event.reply as u32 * 100 + event.which * 10 + size) as i32);
}

#[unsafe(export_name = "on_sent")]
pub extern "C" fn on_sent(event: &Midi_Sent) {
    tell((event.number * 10 + event.end as u32) as i32);
}

fn named(name: i32, buffer: &mut [u8; 11]) -> &str {
    *buffer = *b"patch 0.syx";
    buffer[6] = b'0' + name as u8;
    core::str::from_utf8(buffer).unwrap_or("")
}

/// A file of so many bytes by a name of its own; 1 where it was kept.
#[unsafe(export_name = "write")]
pub extern "C" fn write(name: i32, size: i32) -> i32 {
    let bytes = &mut message()[..size as usize];
    for (index, byte) in bytes.iter_mut().enumerate() {
        *byte = index as u8;
    }
    file_write(named(name, &mut [0; 11]), bytes) as i32
}

/// Its size, or -1, or -2 where its bytes from the third on are not as they were written.
#[unsafe(export_name = "read")]
pub extern "C" fn read(name: i32) -> i32 {
    let bytes = message();
    let Some(size) = file_read(named(name, &mut [0; 11]), 2, bytes) else { return -1 };
    let right = (2..size).all(|index| bytes[index - 2] == index as u8);
    if right { size as i32 } else { -2 }
}

/// How many there are, each by the name that write gives.
#[unsafe(export_name = "files")]
pub extern "C" fn files() -> i32 {
    let mut name = [0; 64];
    let mut count = 0;
    while file_name(count, &mut name).is_some_and(|name| name.len() == 11) {
        count += 1;
    }
    count as i32
}

#[unsafe(export_name = "escape")]
pub extern "C" fn escape() {
    file_write("../settings.yaml", &[1]);
}

/// The number of the first of the library's that is wrong, or 0.
#[unsafe(export_name = "library")]
pub extern "C" fn library() -> i32 {
    use midi::Order::*;
    let (mut to, mut back) = ([0; 64], [0; 64]);
    let data = [0x4f, 0xd8, 0x01, 0x29];
    let nibbles = [0x04, 0x0f, 0x0d, 0x08, 0x00, 0x01, 0x02, 0x09];
    let bits = [0x27, 0x76, 0x00, 0x12, 0x48];
    let three = [0x80, 0x01, 0xff];
    let vectors = [
        midi::to_nibbles(&data, &mut to) == nibbles,
        midi::from_nibbles(&nibbles, &mut to) == data,
        midi::to_bits(&data, &mut to) == bits,
        midi::from_bits(&bits, &mut to) == data,
        midi::pack(&three, &mut to, FirstInBit0) == [0x05, 0x00, 0x01, 0x7f],
        midi::pack(&three, &mut to, FirstInBit6) == [0x50, 0x00, 0x01, 0x7f],
    ];
    if let Some(wrong) = vectors.iter().position(|right| !right) {
        return wrong as i32 + 1;
    }
    let mut every = [0; 33];
    for size in 0..=every.len() {
        for (index, byte) in every.iter_mut().enumerate() {
            *byte = (index * 37 + size) as u8;
        }
        let every = &every[..size];
        for order in [FirstInBit0, FirstInBit6] {
            let packed = midi::pack(every, &mut to, order);
            if packed.len() != size + size.div_ceil(7) || midi::unpack(packed, &mut back, order) != every {
                return 7;
            }
        }
        if midi::from_bits(midi::to_bits(every, &mut to), &mut back) != every {
            return 8;
        }
    }
    if midi::sum(&nibbles) != 0x34 || midi::checksum(&[0x40, 0x00, 0x7f, 0x00]) != 0x41 {
        return 9;
    }
    if midi::checksum(&[]) != 0 {
        return 10;
    }
    if midi::to_hex(&data, &mut to) != "4F D8 01 29" {
        return 11;
    }
    if midi::from_hex("4f d80129 ", &mut to[..4]) != Some(&data) {
        return 12;
    }
    if midi::from_hex("4F D", &mut to).is_some()
        || midi::from_hex("4F 0x", &mut to).is_some()
        || midi::from_hex("4FD8", &mut to[..1]).is_some()
        || midi::from_hex("", &mut to) != Some(&[])
    {
        return 13;
    }
    0
}
