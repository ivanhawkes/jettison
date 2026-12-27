#pragma once

#include <jettison/math/Flicker.h>

namespace Jettison::Scene
{
// Registers Math::Flicker with the reflection tables, for the scene's files and the sequences': a kind
// alone (flicker: flame), or its fields. Once, whoever asks first.
void RegisterFlicker();

// Whether a file's is one there can be.
bool IsFlicker(const Math::Flicker &flicker);
} // namespace Jettison::Scene
