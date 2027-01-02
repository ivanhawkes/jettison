/* The script suite's module for MIDI, files and the library that goes with them, in C: the same calls
 * as midi.rs. */
#include "jettison_midi.h"
#include "jettison_script.h"

/* As much as the longest message the suite has. */
static uint8_t s_message[300000];
static uint8_t s_packed[64];
static uint8_t s_back[64];

#define ARRAY(bytes) bytes, (uint32_t)sizeof(bytes)

static bool same(const uint8_t *one, uint32_t size, const uint8_t *other, uint32_t other_size)
{
	for (uint32_t index = 0; index < size && size == other_size; ++index)
		if (one[index] != other[index])
			return false;
	return size == other_size;
}

/* The port's number, or -1. */
JETTISON_EXPORT("open") int32_t open_port(int32_t index)
{
	char name[64];
	const int32_t size = jettison_midi_port((uint32_t)index, name, sizeof name);
	return size < 0 ? -2 : jettison_midi_open(name, (uint32_t)size);
}

JETTISON_EXPORT("send") int32_t send(int32_t port, int32_t size)
{
	s_message[0] = 0xf0;
	for (int32_t index = 1; index < size - 1; ++index)
		s_message[index] = 5;
	s_message[size - 1] = 0xf7;
	return (int32_t)jettison_midi_send((uint32_t)port, s_message, (uint32_t)size);
}

JETTISON_EXPORT("ask") int32_t ask(int32_t port)
{
	static const uint8_t question[] = {0xf0, 0x7d, 1, 0xf7};
	static const uint8_t last[] = {0xf0, 0x7d, 2, 0xf0, 0x7d, 3};
	static const uint8_t more[] = {0xf0, 0xff, 4};
	jettison_midi_pace((uint32_t)port, 16, 0.01, 0.05);
	return (int32_t)jettison_midi_ask(
	    (uint32_t)port, ARRAY(question), ARRAY(last), ARRAY(more), 0.5, 2);
}

JETTISON_EXPORT("stop") void stop(int32_t number)
{
	jettison_midi_stop((uint32_t)number);
}

JETTISON_EXPORT("gone") int32_t gone(int32_t number)
{
	return (int32_t)jettison_midi_gone((uint32_t)number);
}

JETTISON_EXPORT("coming") int32_t coming(int32_t port)
{
	return (int32_t)jettison_midi_coming((uint32_t)port);
}

/* What it was last told, as a number of digits. */
static int32_t s_told;

JETTISON_EXPORT("told") int32_t told(void)
{
	return s_told;
}

/* Of nothing outside a handler of one. */
JETTISON_EXPORT("unheard") int32_t unheard(void)
{
	return (int32_t)jettison_midi_read(0, s_message, sizeof s_message);
}

JETTISON_EXPORT("on_port") void on_port(const Midi_Port *event)
{
	s_told = 1000 + (int32_t)event->port * 100 + event->listens * 10 + event->sends;
}

/* The message's bytes added up, read in two parts. */
JETTISON_EXPORT("on_heard") void on_heard(const Midi_Heard *event)
{
	const uint32_t first = jettison_midi_read(0, s_message, 3);
	const uint32_t rest = jettison_midi_read(first, s_message + first, sizeof s_message - first);
	s_told = first + rest == event->size ? 0 : -1;
	for (uint32_t index = 0; index < first + rest; ++index)
		s_told += s_message[index];
}

JETTISON_EXPORT("on_answered") void on_answered(const Midi_Answered *event)
{
	s_told = (int32_t)(event->question * 1000 + event->reply * 100 + event->which * 10 +
	                   jettison_midi_read(0, s_message, sizeof s_message));
}

JETTISON_EXPORT("on_sent") void on_sent(const Midi_Sent *event)
{
	s_told = (int32_t)(event->number * 10 + event->end);
}

/* A file of so many bytes by a name of its own; 1 where it was kept. */
JETTISON_EXPORT("write") int32_t write_file(int32_t name, int32_t size)
{
	char named[] = "patch 0.syx";
	named[6] = (char)('0' + name);
	for (int32_t index = 0; index < size; ++index)
		s_message[index] = (uint8_t)index;
	return jettison_file_write(named, sizeof named - 1, s_message, (uint32_t)size);
}

/* Its size, or -1, or -2 where its bytes from the third on are not as they were written. */
JETTISON_EXPORT("read") int32_t read_file(int32_t name)
{
	char named[] = "patch 0.syx";
	named[6] = (char)('0' + name);
	const int32_t size = jettison_file_read(named, sizeof named - 1, 2, s_message, sizeof s_message);
	for (int32_t index = 2; index < size; ++index)
		if (s_message[index - 2] != (uint8_t)index)
			return -2;
	return size;
}

/* How many there are, each by the name that write gives. */
JETTISON_EXPORT("files") int32_t files(void)
{
	char name[64];
	int32_t count = 0;
	while (jettison_file_name((uint32_t)count, name, sizeof name) == 11 && name[6] >= '0')
		++count;
	return count;
}

JETTISON_EXPORT("escape") void escape(void)
{
	jettison_file_write("../settings.yaml", 16, s_message, 1);
}

/* The number of the first of the library's that is wrong, or 0. */
JETTISON_EXPORT("library") int32_t library(void)
{
	static const uint8_t data[] = {0x4f, 0xd8, 0x01, 0x29};
	static const uint8_t nibbles[] = {0x04, 0x0f, 0x0d, 0x08, 0x00, 0x01, 0x02, 0x09};
	static const uint8_t bits[] = {0x27, 0x76, 0x00, 0x12, 0x48};
	static const uint8_t three[] = {0x80, 0x01, 0xff};
	static const uint8_t low[] = {0x05, 0x00, 0x01, 0x7f};
	static const uint8_t high[] = {0x50, 0x00, 0x01, 0x7f};
	static const uint8_t roland[] = {0x40, 0x00, 0x7f, 0x00};
	if (!same(s_packed, midi_to_nibbles(ARRAY(data), s_packed), ARRAY(nibbles)))
		return 1;
	if (!same(s_back, midi_from_nibbles(ARRAY(nibbles), s_back), ARRAY(data)))
		return 2;
	if (!same(s_packed, midi_to_bits(ARRAY(data), s_packed), ARRAY(bits)))
		return 3;
	if (!same(s_back, midi_from_bits(ARRAY(bits), s_back), ARRAY(data)))
		return 4;
	if (!same(s_packed, midi_pack(ARRAY(three), s_packed, MIDI_FIRST_IN_BIT_0), ARRAY(low)))
		return 5;
	if (!same(s_packed, midi_pack(ARRAY(three), s_packed, MIDI_FIRST_IN_BIT_6), ARRAY(high)))
		return 6;
	uint8_t every[33];
	for (uint32_t size = 0; size <= sizeof every; ++size)
	{
		for (uint32_t index = 0; index < size; ++index)
			every[index] = (uint8_t)(index * 37 + size);
		for (midi_order order = MIDI_FIRST_IN_BIT_0; order <= MIDI_FIRST_IN_BIT_6; ++order)
		{
			const uint32_t packed = midi_pack(every, size, s_packed, order);
			if (packed != size + (size + 6) / 7 ||
			    !same(s_back, midi_unpack(s_packed, packed, s_back, order), every, size))
				return 7;
		}
		if (!same(
		        s_back, midi_from_bits(s_packed, midi_to_bits(every, size, s_packed), s_back), every,
		        size))
			return 8;
	}
	if (midi_sum(ARRAY(nibbles)) != 0x34 || midi_checksum(ARRAY(roland)) != 0x41)
		return 9;
	if (midi_checksum(s_packed, 0) != 0)
		return 10;
	char text[16];
	if (!same(
	        (const uint8_t *)text, midi_to_hex(ARRAY(data), text), (const uint8_t *)"4F D8 01 29", 11))
		return 11;
	if (!same(s_back, (uint32_t)midi_from_hex("4f d80129 ", 10, s_back, 4), ARRAY(data)))
		return 12;
	if (midi_from_hex("4F D", 4, s_back, 64) != -1 || midi_from_hex("4F 0x", 5, s_back, 64) != -1 ||
	    midi_from_hex("4FD8", 4, s_back, 1) != -1 || midi_from_hex("", 0, s_back, 0) != 0)
		return 13;
	return 0;
}
