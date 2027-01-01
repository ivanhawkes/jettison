#pragma once

#include <RmlUi/Core/Context.h>

namespace Jettison::Ui::Detail
{
// Gives the documents of the context the functions that set a value out round a circle: arc, sweep and
// along (docs/hud-mods.md, "Bars, sweeps and arcs"). Before its first data model.
void AddShapes(Rml::Context &context);
} // namespace Jettison::Ui::Detail
