/* What the mod user offers other mods' scripts, generated from its definitions
 * (Script::LibraryHeader) beside jettison_script.h, by the same game. Each function is granted by
 * the capability over it, and is for a handler. What it gives back is the handler's until it
 * returns. A mod that is off, that was stopped, that traps or that is at work already gives
 * none. */
#pragma once

#include "jettison_script.h"

/* "call:user/back": it takes nothing, so give it null. */
JETTISON_IMPORT("call:user/back")
const Script_Values *jettison_call_user_back(const void *none);

/* The shapes of each, which the host checks as it loads what was built against them. */
__asm__(".section .custom_section.jettison_layouts,\"\",@\n"
        "\t.ascii \"call:user/back e19840e4dde764a3\\n\"\n"
        "\t.text\n");
