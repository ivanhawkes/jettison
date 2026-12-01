#include <jettison/sim/Stepper.h>

#include <jettison/sim/SimWorld.h>

#include <utility>

namespace Jettison::Sim
{
Stepper::Stepper(SimWorld &world, int maxStepsPerFrame)
    : m_world{world}, m_accumulator{world.FixedStep(), maxStepsPerFrame}
{
	Resync();
}


int Stepper::Advance(double realSeconds)
{
	const int steps = Accumulate(realSeconds);
	RunSteps(steps);
	Publish();
	return steps;
}


int Stepper::Accumulate(double realSeconds)
{
	m_steps = m_accumulator.Accumulate(m_world.Clock().ScaledDelta(realSeconds));
	m_nextAlpha = m_accumulator.Alpha();
	return m_steps;
}


void Stepper::RunSteps(int steps)
{
	for (int step = 0; step < steps; ++step)
	{
		// The state before the last step is what the frame interpolates from. With one step it is
		// the state the last frame ended on, which Current already holds.
		if (step == steps - 1 && steps > 1)
			Capture(m_world, m_nextPrevious);
		m_world.Step();
	}
	if (steps > 0)
		Capture(m_world, m_nextCurrent);
}


void Stepper::Publish()
{
	m_alpha = m_nextAlpha;
	if (m_steps == 0)
		return;
	// Swapped round rather than moved, so the snapshots let go of are captured into next with the
	// memory they hold.
	if (m_steps == 1)
		std::swap(m_previous, m_current);
	else
		std::swap(m_previous, m_nextPrevious);
	std::swap(m_current, m_nextCurrent);
	m_steps = 0;
}


void Stepper::Resync()
{
	Capture(m_world, m_current);
	m_previous = m_current;
}
} // namespace Jettison::Sim
