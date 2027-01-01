/* What the mod tally offers other mods' scripts, generated from its definitions
 * (Script::LibraryHeader) beside jettison_script.h, by the same game. Each function is granted by
 * the capability over it, and is for a handler. What it gives back is the handler's until it
 * returns. A mod that is off, that was stopped, that traps or that is at work already gives
 * none. */
#pragma once

#include "jettison_script.h"

/* "call:tally/add": 1 once it is done, and 0 where it could not be. */
JETTISON_IMPORT("call:tally/add")
int32_t jettison_call_tally_add(const Script_Values *value);

/* "call:tally/all": it takes nothing, so give it null. */
JETTISON_IMPORT("call:tally/all")
const Script_Values *jettison_call_tally_all(const void *none);

/* "call:tally/bid": 1 once it is done, and 0 where it could not be. */
JETTISON_IMPORT("call:tally/bid")
int32_t jettison_call_tally_bid(const Test_Ping *value);

/* "call:tally/hold" */
JETTISON_IMPORT("call:tally/hold")
const Test_Hold *jettison_call_tally_hold(const Test_Ping *value);

/* "call:tally/odd" */
JETTISON_IMPORT("call:tally/odd")
const Script_Values *jettison_call_tally_odd(const Script_Values *value);

/* "call:tally/round": it takes nothing, so give it null. */
JETTISON_IMPORT("call:tally/round")
const Script_Values *jettison_call_tally_round(const void *none);

/* "call:tally/all@2" */
JETTISON_IMPORT("call:tally/all@2")
const Script_Values *jettison_call_tally_all_2(const Script_Values *value);

/* "tally/changed", an event of the mod's own: void handler(const Script_Values *event) */

/* The shapes of each, which the host checks as it loads what was built against them. */
__asm__(".section .custom_section.jettison_layouts,\"\",@\n"
        "\t.ascii \"call:tally/add 6b2b10aea9ae46d3\\n\"\n"
        "\t.ascii \"call:tally/all e19840e4dde764a3\\n\"\n"
        "\t.ascii \"call:tally/bid 2aad7986784d94d2\\n\"\n"
        "\t.ascii \"call:tally/hold b7a96b4923024723\\n\"\n"
        "\t.ascii \"call:tally/odd f3ed8c7f3c9adc39\\n\"\n"
        "\t.ascii \"call:tally/round e19840e4dde764a3\\n\"\n"
        "\t.ascii \"call:tally/all@2 f3ed8c7f3c9adc39\\n\"\n"
        "\t.ascii \"hear:tally/changed 6b2b10aea9ae46d3\\n\"\n"
        "\t.text\n");
