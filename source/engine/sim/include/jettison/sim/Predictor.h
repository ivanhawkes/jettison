#pragma once

#include <entt/entt.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <vector>

namespace Jettison::Sim
{
class SimWorld;

// Prediction by rewind and replay (docs/simulation.md, "Prediction"): a client's world steps on ahead
// of its server's on the client's own commands, so they act at once, and when the server's state for
// a step it has passed arrives, it goes back to that step, takes the server's state, and steps forward
// again on the commands each step had. The server's world stays the truth, and waits for no client.
class Predictor
{
  public:
	// The steps kept to go back to: 400 ms at the 60 Hz step, the 320 ms the most a player is held to
	// between them and the server (Manifest's L81) and 80 ms of jitter. A server's state older than
	// that is taken at the present instead.
	static constexpr std::size_t kWindow = 24;

	// Writes the server's state, whatever of it the client is sent, into the world at its step.
	using Truth = std::function<void(SimWorld &)>;

	// The world outlives the predictor and steps only through it; one loaded since needs a new one.
	explicit Predictor(SimWorld &world);

	// Keeps the world as it stands, the commands queued for the step among it, then runs the step (as
	// SimWorld::Step does, and throws as it does, keeping nothing).
	void Step();

	// Takes the server's state for a step: loads the world kept at that step, has truth write the
	// server's state into it, and runs every step from there to the present again, on the commands
	// each had, keeping each again. Returns the steps run again. For a step older than any kept, or one
	// the world has not run, truth writes into the world as it stands and no step is run: a snap.
	// Like a load, it drops the events not yet taken, and the steps run again raise theirs again, with
	// their steps. The commands queued for the next step stay queued.
	std::size_t Correct(std::uint64_t step, const Truth &truth);

  private:
	struct Kept
	{
		std::uint64_t step{0};
		std::vector<std::byte> save;
		std::vector<entt::meta_any> commands;
	};

	SimWorld &m_world;

	// The last kWindow steps, oldest first, one after another.
	std::deque<Kept> m_kept;
};
} // namespace Jettison::Sim
