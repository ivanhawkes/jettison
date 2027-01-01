/* What the mod larder offers other mods' scripts, generated from its definitions
 * (Script::LibraryHeader) beside jettison_script.h, by the same game. Each function is granted by
 * the capability over it, and is for a handler. What it gives back is the handler's until it
 * returns. A mod that is off, that was stopped, that traps or that is at work already gives
 * none. */
#pragma once

#include "jettison_script.h"

/* "call:larder/add": 1 once it is done, and 0 where it could not be. */
JETTISON_IMPORT("call:larder/add")
int32_t jettison_call_larder_add(const Script_Values *value);

/* "call:larder/all": it takes nothing, so give it null. */
JETTISON_IMPORT("call:larder/all")
const Script_Values *jettison_call_larder_all(const void *none);

/* "larder/changed", an event of the mod's own: void handler(const Script_Values *event) */

/* The shapes of each, which the host checks as it loads what was built against them. */
__asm__(".section .custom_section.jettison_layouts,\"\",@\n"
        "\t.ascii \"call:larder/add 6b2b10aea9ae46d3\\n\"\n"
        "\t.ascii \"call:larder/all e19840e4dde764a3\\n\"\n"
        "\t.ascii \"hear:larder/changed 6b2b10aea9ae46d3\\n\"\n"
        "\t.text\n");
