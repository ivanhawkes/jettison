#pragma once

#include <jettison/sim/Snapshot.h>
#include <jettison/time/FixedStep.h>

#include <functional>

namespace Jettison::Sim
{
class SimWorld;

// Runs a world at the display's pace, as the frame's simulation phase (docs/architecture.md,
// "Frame and tick structure"): a frame's real seconds, scaled by the world's clock, become zero or
// more fixed steps through the accumulator, and the snapshots either side of the last step are
// kept for the sync phase to interpolate between, Alpha() of the way. Presentation therefore
// shows the world one step behind, which is what lets it move smoothly at any display rate.
//
// Only the last two states are interpolated between, so a frame of many steps, under time
// compression, captures twice rather than once a step.
class Stepper
{
  public:
	// Captures the world as both snapshots. The world outlives the stepper. A step runs step in place
	// of SimWorld::Step where it is given, such as Sim::Predictor::Step for a world that steps only
	// through its predictor; it steps the world given, once.
	explicit Stepper(SimWorld &world, std::function<void()> step = {});

	// Runs the steps the frame's real seconds make, and returns how many: Accumulate, RunSteps and
	// Publish in turn. An exception from a step propagates with the world part-way through it
	// (SimWorld::Step), and the snapshots are then whatever they were left as until a Resync.
	int Advance(double realSeconds);

	// Advance in three parts, so the steps can run on another thread while presentation reads the
	// snapshots published before them: the steps the frame's real seconds make, counted on the
	// thread that owns the world's clock; those steps run, writing only the world and the snapshots
	// not yet published, on any one thread; then, back on the first, the new snapshots and the alpha
	// they were counted at made Previous, Current and Alpha. Nothing but RunSteps may touch the world
	// between the first and the last.
	int Accumulate(double realSeconds);

	void RunSteps(int steps);

	void Publish();

	// Captures the world as both snapshots again: after a load, or anything else that changes the
	// world outside a step, so presentation does not interpolate across the change.
	void Resync();

	const Snapshot &Previous() const
	{
		return m_previous;
	}

	const Snapshot &Current() const
	{
		return m_current;
	}

	// How far from Previous to Current presentation is, in [0, 1), as it was when they were counted.
	double Alpha() const
	{
		return m_alpha;
	}

	const Time::FixedStepAccumulator &Accumulator() const
	{
		return m_accumulator;
	}

  private:
	SimWorld &m_world;
	std::function<void()> m_step;
	Time::FixedStepAccumulator m_accumulator;
	Snapshot m_previous;
	Snapshot m_current;
	double m_alpha{0.0};

	// What the steps run last made, until it is published: the state before the last step, which
	// with one step is Current as it stands and is not captured again, and the state after it.
	int m_steps{0};
	double m_nextAlpha{0.0};
	Snapshot m_nextPrevious;
	Snapshot m_nextCurrent;
};
} // namespace Jettison::Sim
