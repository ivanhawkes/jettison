#pragma once

#include <jettison/platform/Cpu.h>

namespace Jettison::Platform
{
// The start-up guard's check: whether the features meet the baseline, and when they do not, the
// message naming what is missing written to the descriptor with write(2). In the guard's translation
// unit, compiled for the plain x86-64 baseline, so the guard runs it before any static initialiser and
// the tests check what the guard runs.
bool MeetsCpuBaseline(const CpuFeatures &features, int descriptor);
} // namespace Jettison::Platform
