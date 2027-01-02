//! What makers of instruments do to put data into MIDI's system exclusive messages, whose bytes have 7 bits
//! each: both ways, with no import and no grant. Written beside jettison_script.rs (Script::MidiRustModule).
//! Each gives the part of `to` it wrote, and traps where that has no room for it.
#![allow(dead_code)]

/// Each byte as two, its high four bits first, as Roland and Kurzweil have it: 4F is 04 0F.
pub fn to_nibbles<'a>(data: &[u8], to: &'a mut [u8]) -> &'a [u8] {
    for (index, byte) in data.iter().enumerate() {
        to[2 * index] = byte >> 4;
        to[2 * index + 1] = byte & 0x0f;
    }
    &to[..2 * data.len()]
}

/// A last one alone is left out.
pub fn from_nibbles<'a>(nibbles: &[u8], to: &'a mut [u8]) -> &'a [u8] {
    for (index, pair) in nibbles.chunks_exact(2).enumerate() {
        to[index] = pair[0] << 4 | pair[1] & 0x0f;
    }
    &to[..nibbles.len() / 2]
}

/// Where the high bit of the first of seven bytes is, in the byte of high bits that goes before them.
#[derive(Clone, Copy, PartialEq)]
pub enum Order {
    /// And the seventh's in bit 6, as Korg and Sequential have it.
    FirstInBit0,
    /// And the seventh's in bit 0, as Elektron and MIDI's own file dump have it.
    FirstInBit6,
}

fn high_bit(order: Order, place: usize) -> usize {
    if order == Order::FirstInBit0 { place } else { 6 - place }
}

/// Each seven bytes as eight, their high bits first in a byte of their own, and as many more for a last
/// group of fewer.
pub fn pack<'a>(data: &[u8], to: &'a mut [u8], order: Order) -> &'a [u8] {
    let mut written = 0;
    for group in data.chunks(7) {
        let mut high = 0;
        for (place, byte) in group.iter().enumerate() {
            high |= (byte >> 7) << high_bit(order, place);
            to[written + 1 + place] = byte & 0x7f;
        }
        to[written] = high;
        written += 1 + group.len();
    }
    &to[..written]
}

pub fn unpack<'a>(packed: &[u8], to: &'a mut [u8], order: Order) -> &'a [u8] {
    let mut written = 0;
    for group in packed.chunks(8) {
        for (place, byte) in group[1..].iter().enumerate() {
            to[written] = (group[0] >> high_bit(order, place) & 1) << 7 | byte & 0x7f;
            written += 1;
        }
    }
    &to[..written]
}

/// The data as one run of bits, seven to a byte from the left and the last filled out with zeros, as
/// Kurzweil's other way has it: 4F D8 01 29 is 27 76 00 12 48.
pub fn to_bits<'a>(data: &[u8], to: &'a mut [u8]) -> &'a [u8] {
    let (mut written, mut held, mut bits) = (0, 0u32, 0);
    for byte in data {
        held = held << 8 | *byte as u32;
        bits += 8;
        while bits >= 7 {
            bits -= 7;
            to[written] = (held >> bits & 0x7f) as u8;
            written += 1;
        }
    }
    if bits > 0 {
        to[written] = (held << (7 - bits) & 0x7f) as u8;
        written += 1;
    }
    &to[..written]
}

/// The whole bytes there are.
pub fn from_bits<'a>(stream: &[u8], to: &'a mut [u8]) -> &'a [u8] {
    let (mut written, mut held, mut bits) = (0, 0u32, 0);
    for byte in stream {
        held = held << 7 | (byte & 0x7f) as u32;
        bits += 7;
        if bits >= 8 {
            bits -= 8;
            to[written] = (held >> bits) as u8;
            written += 1;
        }
    }
    &to[..written]
}

/// The checksum that is the sum's low 7 bits, as Kurzweil has it; over the bytes as they are sent.
pub fn sum(bytes: &[u8]) -> u8 {
    bytes.iter().fold(0u8, |sum, byte| sum.wrapping_add(*byte)) & 0x7f
}

/// Roland's, and Yamaha's: what makes the sum's low 7 bits none. Roland's is over the address and the data.
pub fn checksum(bytes: &[u8]) -> u8 {
    0u8.wrapping_sub(sum(bytes)) & 0x7f
}

/// As text, "F0 41 F7": with room for three letters a byte.
pub fn to_hex<'a>(bytes: &[u8], to: &'a mut [u8]) -> &'a str {
    const DIGITS: &[u8; 16] = b"0123456789ABCDEF";
    let mut written = 0;
    for byte in bytes {
        if written > 0 {
            to[written] = b' ';
            written += 1;
        }
        to[written] = DIGITS[(byte >> 4) as usize];
        to[written + 1] = DIGITS[(byte & 0x0f) as usize];
        written += 2;
    }
    core::str::from_utf8(&to[..written]).unwrap_or("")
}

/// The bytes of a text of two letters each, of either case, with spaces between or none; none for a text that
/// is not that or is more than there is room for.
pub fn from_hex<'a>(text: &str, to: &'a mut [u8]) -> Option<&'a [u8]> {
    let mut written = 0;
    let mut letters = text.bytes();
    while let Some(first) = letters.next() {
        if first == b' ' {
            continue;
        }
        let high = (first as char).to_digit(16)?;
        let low = (letters.next()? as char).to_digit(16)?;
        *to.get_mut(written)? = (high << 4 | low) as u8;
        written += 1;
    }
    Some(&to[..written])
}
