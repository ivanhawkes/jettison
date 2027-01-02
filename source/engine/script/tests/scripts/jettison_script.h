/* The host API for Jettison's scripts, generated from the reflection tables of the game that wrote
 * it (Script::Header): the imports a script may be granted, and the game's types a script sees,
 * laid out as the host copies them in and out of a script's memory. Do not edit it; write it again
 * from the game, which the shell does with its console's "script_bindings <directory>".
 *
 * A script is a wasm32 module, compiled freestanding: clang --target=wasm32 -ffreestanding
 * -nostdlib, linked with wasm-ld --no-entry. Its handlers and inputs are exported by name
 * (JETTISON_EXPORT), and its definition (defs/scripts/<name>.yaml) names them, with what it is
 * granted. A module that imports what it is not granted is refused as it loads. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define JETTISON_IMPORT(name) __attribute__((import_module("jettison"), import_name(name)))
#define JETTISON_EXPORT(name) __attribute__((export_name(name)))

typedef uint32_t jettison_entity;
#define JETTISON_NO_ENTITY ((jettison_entity)0xffffffffu)

/* A string's bytes, not terminated, and their count. An event's strings are the host's copy, valid
 * for the handler's call. */
typedef struct jettison_string
{
	const char *data;
	uint32_t size;
} jettison_string;
#define JETTISON_STRING(literal) ((jettison_string){(literal), sizeof(literal) - 1})

typedef struct jettison_vec2 { float x, y; } jettison_vec2;
typedef struct jettison_vec3 { float x, y, z; } jettison_vec3;
typedef struct jettison_vec4 { float x, y, z, w; } jettison_vec4;
typedef struct jettison_dvec2 { double x, y; } jettison_dvec2;
typedef struct jettison_dvec3 { double x, y, z; } jettison_dvec3;
typedef struct jettison_dvec4 { double x, y, z, w; } jettison_dvec4;
typedef struct jettison_quat { float x, y, z, w; } jettison_quat;
typedef struct jettison_dquat { double x, y, z, w; } jettison_dquat;

enum
{
	JETTISON_DEBUG = 0,
	JETTISON_INFO = 1,
	JETTISON_WARNING = 2,
	JETTISON_ERROR = 3
};

/* Granted by "log": a line in the game's log, under the script's name. */
JETTISON_IMPORT("log") void jettison_log(int32_t severity, const char *text, uint32_t size);

/* For a script that answers inputs, and only while it answers one: the option's input of that name,
 * as the game works it out. A name the game does not know traps. */
JETTISON_IMPORT("input") double jettison_input(const char *name, uint32_t size);

/* Granted by "store": keeps the bytes under the key, for this script alone and in the game's saves,
 * in whatever encoding the script chooses; no bytes take the key away. A store past the script's
 * keys or bytes traps, as does one while it answers an input. */
JETTISON_IMPORT("store")
void jettison_store(const char *key, uint32_t key_size, const void *data, uint32_t size);
/* Granted by "store": copies what is kept under the key into the buffer, as much as fits, and returns
 * how many bytes are kept, or -1 for none. */
JETTISON_IMPORT("load")
int32_t jettison_load(const char *key, uint32_t key_size, void *buffer, uint32_t capacity);

/* Granted by "settings", for a handler: the same as jettison_store and jettison_load, but kept for the
 * player, apart from every save, and shared by this mod's scripts alone. */
JETTISON_IMPORT("setting_store")
void jettison_setting_store(const char *key, uint32_t key_size, const void *data, uint32_t size);
JETTISON_IMPORT("setting_load")
int32_t jettison_setting_load(const char *key, uint32_t key_size, void *buffer, uint32_t capacity);

/* Granted by "time", for a handler: presentation's seconds since the run began, the same all through a
 * frame, and the step the newest snapshot is after. */
JETTISON_IMPORT("time_seconds") double jettison_time_seconds(void);
JETTISON_IMPORT("time_step") uint64_t jettison_time_step(void);
/* Granted by "time", for a handler: starts a timer of that name, or starts it again, heard as Time.Due once
 * that many seconds have gone, 0.1 at the least, and again each time they have if it repeats. One past
 * the timers a script may have traps. */
JETTISON_IMPORT("timer_start")
void jettison_timer_start(const char *name, uint32_t size, double seconds, int32_t repeats);
JETTISON_IMPORT("timer_stop") void jettison_timer_stop(const char *name, uint32_t size);

/* Granted by "ui", for a handler: a screen of this script's own mod, a document in the mod's own files,
 * read for what the script sets by a data model of the script's name. A refusal traps.
 *
 * Opens a document over the game, for an empty place, or in the place the game gives by that name. 1
 * once it is open, and 0 where it is not and the script should go on: there are no screens (a server),
 * the player has just put the mod's away, too many are open, or the place is not given or is taken. */
JETTISON_IMPORT("ui_open")
int32_t jettison_ui_open(const char *document, uint32_t size, const char *place, uint32_t place_size);
JETTISON_IMPORT("ui_close") void jettison_ui_close(const char *document, uint32_t size);
/* Sets what the documents show under a name: "title", or "bids.who" for the row of the list "bids",
 * counted from 0. The row is passed over for a name in no list. */
JETTISON_IMPORT("ui_text")
void jettison_ui_text(
    const char *name, uint32_t size, uint32_t row, const char *text, uint32_t text_size);
JETTISON_IMPORT("ui_number")
void jettison_ui_number(const char *name, uint32_t size, uint32_t row, double number);
JETTISON_IMPORT("ui_flag")
void jettison_ui_flag(const char *name, uint32_t size, uint32_t row, int32_t flag);
/* How many rows a list has: those past it go, and those it gains are empty. */
JETTISON_IMPORT("ui_rows") void jettison_ui_rows(const char *list, uint32_t size, uint32_t count);

/* Granted by "midi", for a handler of a script under ui/scripts alone: the instruments the player has, by
 * the ports the game offers. Where there is no MIDI, or the player keeps it from the mod, there are no
 * ports and nothing opens or is sent, and the script goes on. A refusal traps.
 *
 * The name of a port there is now, by its place from 0, as much as fits: its size, or -1 past the last. */
JETTISON_IMPORT("midi_port")
int32_t jettison_midi_port(uint32_t index, char *buffer, uint32_t capacity);
/* Listens and sends to the port of that name from now on, each time it is plugged in: one the player has
 * chosen, and no other. The number to call it by, or -1. Midi.Port says at once, and each time that
 * changes, whether it is there. */
JETTISON_IMPORT("midi_open") int32_t jettison_midi_open(const char *name, uint32_t size);
/* How fast the port is sent system exclusive messages: so many bytes at a time, 1024 at the most, so many
 * seconds from one such piece to the next, and from one message's end to the next one's beginning. Unasked
 * it is what a cable carries, 28 bytes each 0.00896, and 0 between messages. */
JETTISON_IMPORT("midi_pace")
void jettison_midi_pace(uint32_t port, uint32_t piece, double every, double between);
/* Sends a whole message, a note or a system exclusive one of any length, in its turn and in no time of
 * the script's. Its number, of which Midi.Sent says when it has gone; or 0 where too many wait. */
JETTISON_IMPORT("midi_send")
uint32_t jettison_midi_send(uint32_t port, const uint8_t *message, uint32_t size);
/* Sends one that is answered, once whatever was asked before at the port has been, by whichever mod.
 * What answers it is told by how it begins: each from its F0, one after the other, with FF for any data
 * byte. One of the last ones ends the question; after one of the more ones others come. It is given up
 * once nothing has come for so many seconds, since it was sent or since the last answer; and asked so
 * many times in all while nothing has come at all. Its number, which Midi.Answered has; or 0. */
JETTISON_IMPORT("midi_ask")
uint32_t jettison_midi_ask(
    uint32_t port, const uint8_t *message, uint32_t size, const uint8_t *last, uint32_t last_size,
    const uint8_t *more, uint32_t more_size, double seconds, uint32_t tries);
/* Stops what is sent or asked by that number. An instrument half way through one is told its end. */
JETTISON_IMPORT("midi_stop") void jettison_midi_stop(uint32_t number);
/* While the script hears Midi.Heard or Midi.Answered: copies the message's bytes from a place on, as many
 * as fit, and returns how many that was. */
JETTISON_IMPORT("midi_read")
uint32_t jettison_midi_read(uint32_t from, uint8_t *buffer, uint32_t capacity);
/* How many bytes of what is sent have gone; and have come at a port of a message that has not ended. */
JETTISON_IMPORT("midi_gone") uint32_t jettison_midi_gone(uint32_t number);
JETTISON_IMPORT("midi_coming") uint32_t jettison_midi_coming(uint32_t port);

/* Granted by "files", for a handler of a script under ui/scripts alone: files in a folder of the mod's own
 * among the player's, by a name of letters, digits, spaces and -_.() of 64 at the most; any other traps.
 *
 * Writes one whole, in place of one of that name. 1, or 0 where the mod has all it may have. */
JETTISON_IMPORT("file_write")
int32_t jettison_file_write(const char *name, uint32_t name_size, const void *data, uint32_t size);
/* Copies a file's bytes from a place on, as many as fit: the file's size, or -1 for none of that name. */
JETTISON_IMPORT("file_read")
int32_t jettison_file_read(
    const char *name, uint32_t name_size, uint32_t from, void *buffer, uint32_t capacity);
/* The name of one of the mod's files, by its place from 0, as much as fits: its size, or -1 past the
 * last. */
JETTISON_IMPORT("file_name")
int32_t jettison_file_name(uint32_t index, char *buffer, uint32_t capacity);

/* For a handler of a script whose definition lists what it tells: an event of its own by its name, of the
 * type listed, to each script that hears it, after every other event of the frame. Its value is copied. */
JETTISON_IMPORT("tell") void jettison_tell(const char *name, uint32_t size, const void *value);
/* The same for what its definition publishes: what every mod's documents show from now on by its name. */
JETTISON_IMPORT("publish") void jettison_publish(const char *name, uint32_t size, const void *value);

/* Screen.Argument */
typedef struct Screen_Argument
{
	jettison_string text;
	double number;
} Screen_Argument;
_Static_assert(sizeof(Screen_Argument) == 16, "Screen.Argument is laid out as the host lays it out");
_Static_assert(offsetof(Screen_Argument, text) == 0, "Screen.Argument.text");
_Static_assert(offsetof(Screen_Argument, number) == 8, "Screen.Argument.number");

typedef struct jettison_array_Screen_Argument
{
	const Screen_Argument *data;
	uint32_t size;
} jettison_array_Screen_Argument;

/* Action.Pressed */
typedef struct Action_Pressed
{
	jettison_string name;
	jettison_array_Screen_Argument arguments;
} Action_Pressed;
_Static_assert(sizeof(Action_Pressed) == 16, "Action.Pressed is laid out as the host lays it out");
_Static_assert(offsetof(Action_Pressed, name) == 0, "Action.Pressed.name");
_Static_assert(offsetof(Action_Pressed, arguments) == 8, "Action.Pressed.arguments");

/* Midi.Reply */
typedef uint8_t Midi_Reply;
#define Midi_Reply_More ((Midi_Reply)0u)
#define Midi_Reply_Last ((Midi_Reply)1u)
#define Midi_Reply_Nothing ((Midi_Reply)2u)
#define Midi_Reply_Stopped ((Midi_Reply)3u)
#define Midi_Reply_Lost ((Midi_Reply)4u)

/* Midi.Answered */
typedef struct Midi_Answered
{
	uint32_t question;
	Midi_Reply reply;
	uint32_t which;
	uint32_t size;
	double seconds;
} Midi_Answered;
_Static_assert(sizeof(Midi_Answered) == 24, "Midi.Answered is laid out as the host lays it out");
_Static_assert(offsetof(Midi_Answered, question) == 0, "Midi.Answered.question");
_Static_assert(offsetof(Midi_Answered, reply) == 4, "Midi.Answered.reply");
_Static_assert(offsetof(Midi_Answered, which) == 8, "Midi.Answered.which");
_Static_assert(offsetof(Midi_Answered, size) == 12, "Midi.Answered.size");
_Static_assert(offsetof(Midi_Answered, seconds) == 16, "Midi.Answered.seconds");

/* Midi.Heard */
typedef struct Midi_Heard
{
	uint32_t port;
	uint32_t size;
	double seconds;
} Midi_Heard;
_Static_assert(sizeof(Midi_Heard) == 16, "Midi.Heard is laid out as the host lays it out");
_Static_assert(offsetof(Midi_Heard, port) == 0, "Midi.Heard.port");
_Static_assert(offsetof(Midi_Heard, size) == 4, "Midi.Heard.size");
_Static_assert(offsetof(Midi_Heard, seconds) == 8, "Midi.Heard.seconds");

/* Midi.Port */
typedef struct Midi_Port
{
	uint32_t port;
	bool listens;
	bool sends;
} Midi_Port;
_Static_assert(sizeof(Midi_Port) == 8, "Midi.Port is laid out as the host lays it out");
_Static_assert(offsetof(Midi_Port, port) == 0, "Midi.Port.port");
_Static_assert(offsetof(Midi_Port, listens) == 4, "Midi.Port.listens");
_Static_assert(offsetof(Midi_Port, sends) == 5, "Midi.Port.sends");

/* Midi.End */
typedef uint8_t Midi_End;
#define Midi_End_Gone ((Midi_End)0u)
#define Midi_End_Stopped ((Midi_End)1u)
#define Midi_End_Lost ((Midi_End)2u)

/* Midi.Sent */
typedef struct Midi_Sent
{
	uint32_t number;
	Midi_End end;
} Midi_Sent;
_Static_assert(sizeof(Midi_Sent) == 8, "Midi.Sent is laid out as the host lays it out");
_Static_assert(offsetof(Midi_Sent, number) == 0, "Midi.Sent.number");
_Static_assert(offsetof(Midi_Sent, end) == 4, "Midi.Sent.end");

/* Mod.Ready */
typedef struct Mod_Ready
{
	jettison_string mod;
} Mod_Ready;
_Static_assert(sizeof(Mod_Ready) == 8, "Mod.Ready is laid out as the host lays it out");
_Static_assert(offsetof(Mod_Ready, mod) == 0, "Mod.Ready.mod");

/* Screen.Closed */
typedef struct Screen_Closed
{
	jettison_string document;
	bool byPlayer;
} Screen_Closed;
_Static_assert(sizeof(Screen_Closed) == 12, "Screen.Closed is laid out as the host lays it out");
_Static_assert(offsetof(Screen_Closed, document) == 0, "Screen.Closed.document");
_Static_assert(offsetof(Screen_Closed, byPlayer) == 8, "Screen.Closed.byPlayer");

/* Screen.Pressed */
typedef struct Screen_Pressed
{
	jettison_string document;
	jettison_string name;
	jettison_array_Screen_Argument arguments;
} Screen_Pressed;
_Static_assert(sizeof(Screen_Pressed) == 24, "Screen.Pressed is laid out as the host lays it out");
_Static_assert(offsetof(Screen_Pressed, document) == 0, "Screen.Pressed.document");
_Static_assert(offsetof(Screen_Pressed, name) == 8, "Screen.Pressed.name");
_Static_assert(offsetof(Screen_Pressed, arguments) == 16, "Screen.Pressed.arguments");

/* Screen.Ready */
typedef struct Screen_Ready
{
	uint8_t unused_;
} Screen_Ready;
_Static_assert(sizeof(Screen_Ready) == 1, "Screen.Ready is laid out as the host lays it out");

/* Screen.Typed */
typedef struct Screen_Typed
{
	jettison_string name;
	uint32_t row;
	jettison_string text;
	double number;
	bool flag;
} Screen_Typed;
_Static_assert(sizeof(Screen_Typed) == 40, "Screen.Typed is laid out as the host lays it out");
_Static_assert(offsetof(Screen_Typed, name) == 0, "Screen.Typed.name");
_Static_assert(offsetof(Screen_Typed, row) == 8, "Screen.Typed.row");
_Static_assert(offsetof(Screen_Typed, text) == 12, "Screen.Typed.text");
_Static_assert(offsetof(Screen_Typed, number) == 24, "Screen.Typed.number");
_Static_assert(offsetof(Screen_Typed, flag) == 32, "Screen.Typed.flag");

/* Script.Ready */
typedef struct Script_Ready
{
	uint8_t unused_;
} Script_Ready;
_Static_assert(sizeof(Script_Ready) == 1, "Script.Ready is laid out as the host lays it out");

/* Script.Values */
typedef struct Script_Values
{
	jettison_array_Screen_Argument values;
} Script_Values;
_Static_assert(sizeof(Script_Values) == 8, "Script.Values is laid out as the host lays it out");
_Static_assert(offsetof(Script_Values, values) == 0, "Script.Values.values");

/* Test.Hold */
typedef struct Test_Hold
{
	int64_t cargo;
	jettison_string owner;
} Test_Hold;
_Static_assert(sizeof(Test_Hold) == 16, "Test.Hold is laid out as the host lays it out");
_Static_assert(offsetof(Test_Hold, cargo) == 0, "Test.Hold.cargo");
_Static_assert(offsetof(Test_Hold, owner) == 8, "Test.Hold.owner");

typedef struct jettison_array_int32_t
{
	const int32_t *data;
	uint32_t size;
} jettison_array_int32_t;

/* Test.Mood */
typedef uint8_t Test_Mood;
#define Test_Mood_Calm ((Test_Mood)0u)
#define Test_Mood_Cross ((Test_Mood)1u)

/* Test.Inner */
typedef struct Test_Inner
{
	Test_Mood mood;
	int32_t weight;
} Test_Inner;
_Static_assert(sizeof(Test_Inner) == 8, "Test.Inner is laid out as the host lays it out");
_Static_assert(offsetof(Test_Inner, mood) == 0, "Test.Inner.mood");
_Static_assert(offsetof(Test_Inner, weight) == 4, "Test.Inner.weight");

/* Test.Ping */
typedef struct Test_Ping
{
	jettison_entity ship;
	int64_t count;
	double value;
	jettison_string text;
	jettison_array_int32_t numbers;
	Test_Inner inner;
	jettison_dvec3 where;
	bool flag;
	/* hidden (std::optional<int>): not seen by scripts */
} Test_Ping;
_Static_assert(sizeof(Test_Ping) == 80, "Test.Ping is laid out as the host lays it out");
_Static_assert(offsetof(Test_Ping, ship) == 0, "Test.Ping.ship");
_Static_assert(offsetof(Test_Ping, count) == 8, "Test.Ping.count");
_Static_assert(offsetof(Test_Ping, value) == 16, "Test.Ping.value");
_Static_assert(offsetof(Test_Ping, text) == 24, "Test.Ping.text");
_Static_assert(offsetof(Test_Ping, numbers) == 32, "Test.Ping.numbers");
_Static_assert(offsetof(Test_Ping, inner) == 40, "Test.Ping.inner");
_Static_assert(offsetof(Test_Ping, where) == 48, "Test.Ping.where");
_Static_assert(offsetof(Test_Ping, flag) == 72, "Test.Ping.flag");

typedef struct jettison_array_Test_Inner
{
	const Test_Inner *data;
	uint32_t size;
} jettison_array_Test_Inner;

/* Sim.ControllerKind */
typedef uint8_t Sim_ControllerKind;
#define Sim_ControllerKind_None ((Sim_ControllerKind)0u)
#define Sim_ControllerKind_Player ((Sim_ControllerKind)1u)
#define Sim_ControllerKind_Ai ((Sim_ControllerKind)2u)

/* Sim.Controller */
typedef struct Sim_Controller
{
	Sim_ControllerKind kind;
	uint32_t slot;
} Sim_Controller;
_Static_assert(sizeof(Sim_Controller) == 8, "Sim.Controller is laid out as the host lays it out");
_Static_assert(offsetof(Sim_Controller, kind) == 0, "Sim.Controller.kind");
_Static_assert(offsetof(Sim_Controller, slot) == 4, "Sim.Controller.slot");

/* Test.Order */
typedef struct Test_Order
{
	Sim_Controller by;
	int32_t amount;
} Test_Order;
_Static_assert(sizeof(Test_Order) == 12, "Test.Order is laid out as the host lays it out");
_Static_assert(offsetof(Test_Order, by) == 0, "Test.Order.by");
_Static_assert(offsetof(Test_Order, amount) == 8, "Test.Order.amount");

typedef struct jettison_array_Test_Order
{
	const Test_Order *data;
	uint32_t size;
} jettison_array_Test_Order;

/* Sim.ReasonValue */
typedef uint8_t Sim_ReasonValue;
#define Sim_ReasonValue_Integer ((Sim_ReasonValue)0u)
#define Sim_ReasonValue_Entity ((Sim_ReasonValue)1u)
#define Sim_ReasonValue_Identifier ((Sim_ReasonValue)2u)

/* Sim.ReasonArgument */
typedef struct Sim_ReasonArgument
{
	Sim_ReasonValue kind;
	int64_t integer;
	jettison_entity entity;
	jettison_string identifier;
	jettison_string definition;
} Sim_ReasonArgument;
_Static_assert(sizeof(Sim_ReasonArgument) == 40, "Sim.ReasonArgument is laid out as the host lays it out");
_Static_assert(offsetof(Sim_ReasonArgument, kind) == 0, "Sim.ReasonArgument.kind");
_Static_assert(offsetof(Sim_ReasonArgument, integer) == 8, "Sim.ReasonArgument.integer");
_Static_assert(offsetof(Sim_ReasonArgument, entity) == 16, "Sim.ReasonArgument.entity");
_Static_assert(offsetof(Sim_ReasonArgument, identifier) == 20, "Sim.ReasonArgument.identifier");
_Static_assert(offsetof(Sim_ReasonArgument, definition) == 28, "Sim.ReasonArgument.definition");

typedef struct jettison_array_Sim_ReasonArgument
{
	const Sim_ReasonArgument *data;
	uint32_t size;
} jettison_array_Sim_ReasonArgument;

/* Sim.Reason */
typedef struct Sim_Reason
{
	jettison_string key;
	jettison_array_Sim_ReasonArgument arguments;
} Sim_Reason;
_Static_assert(sizeof(Sim_Reason) == 16, "Sim.Reason is laid out as the host lays it out");
_Static_assert(offsetof(Sim_Reason, key) == 0, "Sim.Reason.key");
_Static_assert(offsetof(Sim_Reason, arguments) == 8, "Sim.Reason.arguments");

/* Test.Pong */
typedef struct Test_Pong
{
	jettison_entity ship;
	int64_t total;
	jettison_string text;
	jettison_array_Test_Inner items;
	Sim_Controller sender;
	Test_Order order;
	jettison_array_Test_Order orders;
	Sim_Reason why;
} Test_Pong;
_Static_assert(sizeof(Test_Pong) == 80, "Test.Pong is laid out as the host lays it out");
_Static_assert(offsetof(Test_Pong, ship) == 0, "Test.Pong.ship");
_Static_assert(offsetof(Test_Pong, total) == 8, "Test.Pong.total");
_Static_assert(offsetof(Test_Pong, text) == 16, "Test.Pong.text");
_Static_assert(offsetof(Test_Pong, items) == 24, "Test.Pong.items");
_Static_assert(offsetof(Test_Pong, sender) == 32, "Test.Pong.sender");
_Static_assert(offsetof(Test_Pong, order) == 40, "Test.Pong.order");
_Static_assert(offsetof(Test_Pong, orders) == 52, "Test.Pong.orders");
_Static_assert(offsetof(Test_Pong, why) == 60, "Test.Pong.why");

/* Time.Due */
typedef struct Time_Due
{
	jettison_string name;
} Time_Due;
_Static_assert(sizeof(Time_Due) == 8, "Time.Due is laid out as the host lays it out");
_Static_assert(offsetof(Time_Due, name) == 0, "Time.Due.name");

/* Granted by "send:Test.Pong": the command, into the game's queue, applied at the start of the next
 * step and recorded with the player's. */
JETTISON_IMPORT("send:Test.Pong") void jettison_send_Test_Pong(const Test_Pong *command);

/* Granted by "read:Test.Hold", for a handler: the entity's Test_Hold in the newest snapshot, or null
 * for one that has none there. It is the handler's until it returns. */
JETTISON_IMPORT("read:Test.Hold") const Test_Hold *jettison_read_Test_Hold(jettison_entity entity);

/* Granted by "find:Test.Hold", for a handler: the entities that have one in the newest snapshot, in
 * the order of their identifiers, from the first after the one given, or from the first of all
 * for JETTISON_NO_ENTITY. Puts in the array as many as it holds, 256 at the most, and returns
 * how many: ask again after the last of them until there are none. */
JETTISON_IMPORT("find:Test.Hold")
uint32_t jettison_find_Test_Hold(jettison_entity after, jettison_entity *found, uint32_t capacity);

/* The layout of each type above, which the host checks a module's against as it loads: one
 * built against other bindings is refused for a type it uses whose layout has changed. A custom
 * section, which only assembly makes for wasm32. */
__asm__(".section .custom_section.jettison_layouts,\"\",@\n"
        "\t.ascii \"Action.Pressed 963ee347b93cd994\\n\"\n"
        "\t.ascii \"Midi.Answered 32656151c2f0d2cc\\n\"\n"
        "\t.ascii \"Midi.Heard 19aef3a27038261d\\n\"\n"
        "\t.ascii \"Midi.Port f7a3a8d122ff6036\\n\"\n"
        "\t.ascii \"Midi.Sent 3a77c37e8c009812\\n\"\n"
        "\t.ascii \"Mod.Ready 21576fd56042b0a8\\n\"\n"
        "\t.ascii \"Screen.Closed 99471096f38206fd\\n\"\n"
        "\t.ascii \"Screen.Pressed 45177724424aaee9\\n\"\n"
        "\t.ascii \"Screen.Ready a071eec22e8bf34f\\n\"\n"
        "\t.ascii \"Screen.Typed 73356e698c10f7f3\\n\"\n"
        "\t.ascii \"Script.Ready 124959d335a33e84\\n\"\n"
        "\t.ascii \"Script.Values 821f5a15ddcb8e95\\n\"\n"
        "\t.ascii \"Test.Hold f76533c0b959c634\\n\"\n"
        "\t.ascii \"Test.Ping d872d931b586c16b\\n\"\n"
        "\t.ascii \"Test.Pong 8cbf7cf4ae90bf3b\\n\"\n"
        "\t.ascii \"Time.Due 42855418864b5c6b\\n\"\n"
        "\t.text\n");
