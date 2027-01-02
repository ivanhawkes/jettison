/* What makers of instruments do to put data into MIDI's system exclusive messages, whose bytes have 7
 * bits each: both ways, with no import and no grant. Written beside jettison_script.h
 * (Script::MidiHeader). What is written to is the caller's and is apart from what is read, with room
 * for what each says. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Each byte as two, its high four bits first, as Roland and Kurzweil have it: 4F is 04 0F. Returns how
 * many were written, twice as many. */
static inline uint32_t midi_to_nibbles(const uint8_t *data, uint32_t size, uint8_t *to)
{
	for (uint32_t index = 0; index < size; ++index)
	{
		to[2 * index] = (uint8_t)(data[index] >> 4);
		to[2 * index + 1] = (uint8_t)(data[index] & 0x0f);
	}
	return 2 * size;
}

/* Returns how many were written, half as many: a last one alone is left out. */
static inline uint32_t midi_from_nibbles(const uint8_t *nibbles, uint32_t size, uint8_t *to)
{
	for (uint32_t index = 0; index < size / 2; ++index)
		to[index] = (uint8_t)(nibbles[2 * index] << 4 | (nibbles[2 * index + 1] & 0x0f));
	return size / 2;
}

/* Where the high bit of the first of seven bytes is, in the byte of high bits that goes before them:
 * bit 0, and the seventh's bit 6, as Korg and Sequential have it; or the other way round, as Elektron
 * and MIDI's own file dump do. */
typedef enum midi_order
{
	MIDI_FIRST_IN_BIT_0,
	MIDI_FIRST_IN_BIT_6
} midi_order;

static inline uint32_t midi_high_bit(midi_order order, uint32_t place)
{
	return order == MIDI_FIRST_IN_BIT_0 ? place : 6 - place;
}

/* Each seven bytes as eight, their high bits first in a byte of their own, and as many more for a last
 * group of fewer. Returns how many were written: a seventh more, rounded up. */
static inline uint32_t midi_pack(const uint8_t *data, uint32_t size, uint8_t *to, midi_order order)
{
	uint32_t written = 0;
	for (uint32_t group = 0; group < size; group += 7)
	{
		uint8_t *high = &to[written++];
		*high = 0;
		for (uint32_t place = 0; place < 7 && group + place < size; ++place)
		{
			*high |= (uint8_t)(data[group + place] >> 7 << midi_high_bit(order, place));
			to[written++] = (uint8_t)(data[group + place] & 0x7f);
		}
	}
	return written;
}

/* Returns how many were written, never more than were read. */
static inline uint32_t midi_unpack(const uint8_t *packed, uint32_t size, uint8_t *to, midi_order order)
{
	uint32_t written = 0;
	for (uint32_t group = 0; group < size; group += 8)
		for (uint32_t place = 0; place < 7 && group + 1 + place < size; ++place)
		{
			const uint32_t high = (uint32_t)packed[group] >> midi_high_bit(order, place) & 1;
			to[written++] = (uint8_t)(high << 7 | (packed[group + 1 + place] & 0x7f));
		}
	return written;
}

/* The data as one run of bits, seven to a byte from the left and the last filled out with zeros, as
 * Kurzweil's other way has it: 4F D8 01 29 is 27 76 00 12 48. Returns how many were written: eight for
 * each seven, rounded up. */
static inline uint32_t midi_to_bits(const uint8_t *data, uint32_t size, uint8_t *to)
{
	uint32_t written = 0;
	uint32_t held = 0;
	uint32_t bits = 0;
	for (uint32_t index = 0; index < size; ++index)
	{
		held = held << 8 | data[index];
		for (bits += 8; bits >= 7; bits -= 7)
			to[written++] = (uint8_t)(held >> (bits - 7) & 0x7f);
	}
	if (bits > 0)
		to[written++] = (uint8_t)(held << (7 - bits) & 0x7f);
	return written;
}

/* Returns how many whole bytes were written. */
static inline uint32_t midi_from_bits(const uint8_t *stream, uint32_t size, uint8_t *to)
{
	uint32_t written = 0;
	uint32_t held = 0;
	uint32_t bits = 0;
	for (uint32_t index = 0; index < size; ++index)
	{
		held = held << 7 | (stream[index] & 0x7f);
		bits += 7;
		if (bits >= 8)
		{
			bits -= 8;
			to[written++] = (uint8_t)(held >> bits);
		}
	}
	return written;
}

/* The checksum that is the sum's low 7 bits, as Kurzweil has it; over the bytes as they are sent. */
static inline uint8_t midi_sum(const uint8_t *bytes, uint32_t size)
{
	uint32_t sum = 0;
	for (uint32_t index = 0; index < size; ++index)
		sum += bytes[index];
	return (uint8_t)(sum & 0x7f);
}

/* Roland's, and Yamaha's: what makes the sum's low 7 bits none. Roland's is over the address and the
 * data. */
static inline uint8_t midi_checksum(const uint8_t *bytes, uint32_t size)
{
	return (uint8_t)(0x80 - midi_sum(bytes, size) & 0x7f);
}

/* As text, "F0 41 F7": with room for three letters a byte. Returns how many were written. */
static inline uint32_t midi_to_hex(const uint8_t *bytes, uint32_t size, char *to)
{
	uint32_t written = 0;
	for (uint32_t index = 0; index < size; ++index)
	{
		if (index > 0)
			to[written++] = ' ';
		to[written++] = "0123456789ABCDEF"[bytes[index] >> 4];
		to[written++] = "0123456789ABCDEF"[bytes[index] & 0x0f];
	}
	return written;
}

/* The bytes of a text of two letters each, of either case, with spaces between or none: how many, or -1
 * for a text that is not that or more than the room there is. */
static inline int32_t midi_from_hex(const char *text, uint32_t size, uint8_t *to, uint32_t capacity)
{
	uint32_t written = 0;
	for (uint32_t index = 0; index < size;)
	{
		if (text[index] == ' ')
		{
			++index;
			continue;
		}
		uint32_t byte = 0;
		for (const uint32_t end = index + 2; index < end; ++index)
		{
			const char c = index < size ? text[index] : ' ';
			if (c >= '0' && c <= '9')
				byte = byte << 4 | (uint32_t)(c - '0');
			else if ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))
				byte = byte << 4 | (uint32_t)((c & 0x0f) + 9);
			else
				return -1;
		}
		if (written == capacity)
			return -1;
		to[written++] = (uint8_t)byte;
	}
	return (int32_t)written;
}
