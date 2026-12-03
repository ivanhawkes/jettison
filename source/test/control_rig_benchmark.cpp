#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include <jettison/animation/ControlRig.h>
#include <jettison/jobs/WorkerPool.h>

// The control rig benchmark (docs/characters.md, "RigLogic in the engine"; J81): the CPU time a
// MetaHuman's rig takes a frame under RigLogic, for one head on one thread and for many on the worker
// pool, a frame's controls set and evaluated (ControlRigState) as the scene's update drives each one.
// It reads a cooked rig, <name>.head.rig, from outside the repository, as no MetaHuman is committed:
//
//   control_rig_benchmark <rig> [heads]

namespace
{
using namespace Jettison;
using Clock = std::chrono::steady_clock;

constexpr std::size_t kDefaultHeads = 32;
constexpr int kFrames = 600;

// The controls each head moves a frame, as a talking face's few, each a slow wave of its own phase.
constexpr const char *kControls[] = {
    "CTRL_expressions.jawOpen", "CTRL_expressions.browRaiseInL", "CTRL_expressions.mouthCornerUpL",
    "CTRL_expressions.eyeBlinkL"};
constexpr float kWaveStep = 0.1f;

// Characters a worker takes at a time, as the scene's update hands rigs out (kRigsAChunk).
constexpr std::size_t kHeadsAChunk = 1;


std::vector<std::byte> ReadFile(const char *path)
{
	std::ifstream file{path, std::ios::binary};
	if (!file)
		throw std::runtime_error{std::string{"cannot read "} + path};
	std::vector<char> bytes{std::istreambuf_iterator<char>{file}, {}};
	std::vector<std::byte> result(bytes.size());
	std::memcpy(result.data(), bytes.data(), bytes.size());
	return result;
}


void Drive(
    Animation::ControlRigState &state, const std::vector<std::size_t> &controls, int frame,
    std::size_t head)
{
	state.ResetControls();
	for (std::size_t index = 0; index < controls.size(); ++index)
		state.SetControl(
		    controls[index],
		    0.5f +
		        (0.5f *
		         std::sin((static_cast<float>(frame) * kWaveStep) + static_cast<float>(head + index))));
	state.Evaluate();
}


// The milliseconds a frame takes the heads, over kFrames frames, on the pool or on the caller.
double Run(
    std::vector<Animation::ControlRigState> &states, const std::vector<std::size_t> &controls,
    Jobs::WorkerPool *pPool)
{
	const auto start = Clock::now();
	for (int frame = 0; frame < kFrames; ++frame)
	{
		const auto body = [&](std::size_t begin, std::size_t end)
		{
			for (std::size_t head = begin; head < end; ++head)
				Drive(states[head], controls, frame, head);
		};
		if (pPool != nullptr)
			pPool->ParallelFor(states.size(), kHeadsAChunk, body);
		else
			body(0, states.size());
	}
	return std::chrono::duration<double, std::milli>(Clock::now() - start).count() / kFrames;
}


// Each head's joints, shapes and maps as bits, to hold the pool's run to the caller's.
std::vector<float> Outputs(const std::vector<Animation::ControlRigState> &states)
{
	std::vector<float> values;
	for (const Animation::ControlRigState &state : states)
	{
		for (const Animation::DrivenJoint &joint : state.Joints())
			values.insert(
			    values.end(), {joint.translation.x, joint.translation.y, joint.translation.z,
			                   joint.rotation.x, joint.rotation.y, joint.rotation.z, joint.rotation.w});
		values.insert(values.end(), state.ShapeWeights().begin(), state.ShapeWeights().end());
		values.insert(values.end(), state.MapWeights().begin(), state.MapWeights().end());
	}
	return values;
}
} // namespace


int main(int argc, char **argv)
{
	if (argc < 2 || argc > 3)
	{
		std::fprintf(stderr, "usage: control_rig_benchmark <rig> [heads]\n");
		return EXIT_FAILURE;
	}
	try
	{
		const auto pRig = Animation::ControlRig::Read(ReadFile(argv[1]), argv[1]);
		const std::size_t heads = argc == 3 ? std::stoul(argv[2]) : kDefaultHeads;
		std::vector<std::size_t> controls;
		for (const char *name : kControls)
			if (const auto control = pRig->FindControl(name))
				controls.push_back(*control);
		std::printf(
		    "%s: %zu controls (%zu moved), %zu joints, %zu shapes, %zu maps\n", argv[1],
		    pRig->Controls().size(), controls.size(), pRig->Joints().size(), pRig->Shapes().size(),
		    pRig->Maps().size());

		std::vector<Animation::ControlRigState> one;
		one.emplace_back(pRig);
		std::printf("one head, one thread: %.4f ms a frame\n", Run(one, controls, nullptr));

		std::vector<Animation::ControlRigState> alone;
		std::vector<Animation::ControlRigState> shared;
		for (std::size_t head = 0; head < heads; ++head)
		{
			alone.emplace_back(pRig);
			shared.emplace_back(pRig);
		}
		Jobs::WorkerPool pool;
		const double aloneMs = Run(alone, controls, nullptr);
		const double sharedMs = Run(shared, controls, &pool);
		std::printf(
		    "%zu heads, one thread: %.4f ms a frame, %.4f ms a head\n", heads, aloneMs,
		    aloneMs / static_cast<double>(heads));
		std::printf(
		    "%zu heads, the caller and %zu workers: %.4f ms a frame, %.4f ms a head\n", heads,
		    pool.Threads(), sharedMs, sharedMs / static_cast<double>(heads));
		const std::vector<float> a = Outputs(alone);
		const std::vector<float> b = Outputs(shared);
		const bool same =
		    a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
		std::printf(
		    "the workers' results %s the caller's\n", same ? "are the same bits as" : "DIFFER from");
		return same ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	catch (const std::exception &error)
	{
		std::fprintf(stderr, "control_rig_benchmark: %s\n", error.what());
		return EXIT_FAILURE;
	}
}
