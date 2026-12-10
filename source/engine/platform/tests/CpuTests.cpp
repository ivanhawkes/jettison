#include <jettison/platform/Cpu.h>

#include <doctest/doctest.h>

#include <array>
#include <string>
#include <unistd.h>
#include <utility>

#include "CpuBaseline.h"

using namespace Jettison::Platform;

namespace
{
constexpr CpuFeatures kHaswell{.avx2 = true, .bmi1 = true, .lzcnt = true, .popcnt = true, .f16c = true};


// What the guard's check writes for the features, and whether they pass.
std::pair<bool, std::string> Guard(const CpuFeatures &features)
{
	std::array<int, 2> ends{};
	REQUIRE(pipe(ends.data()) == 0);
	const bool met = MeetsCpuBaseline(features, ends[1]);
	close(ends[1]);
	std::string written;
	std::array<char, 256> buffer{};
	for (ssize_t count = 0; (count = read(ends[0], buffer.data(), buffer.size())) > 0;)
		written.append(buffer.data(), static_cast<std::size_t>(count));
	close(ends[0]);
	return {met, written};
}
} // namespace


// The machines the gate runs on meet the baseline by decision (docs/decisions.md, "Build and
// platform"), so a failure here is a machine the engine does not support, or a detection that has gone
// wrong. This test executable got this far, so the start-up guard agreed.
TEST_CASE("Cpu: this machine meets the baseline")
{
	const CpuFeatures features = DetectCpuFeatures();
	CHECK(features.avx2);
	CHECK(features.bmi1);
	CHECK(features.lzcnt);
	CHECK(features.popcnt);
	CHECK(features.f16c);
	CHECK(Guard(features) == std::pair<bool, std::string>{true, ""});
}


TEST_CASE("Cpu: a machine with every feature meets the baseline, and the guard says nothing")
{
	CHECK(Guard(kHaswell) == std::pair<bool, std::string>{true, ""});
}


TEST_CASE("Cpu: the guard tells a machine below the baseline what it is missing")
{
	CpuFeatures sandyBridge = kHaswell;
	sandyBridge.avx2 = false;
	sandyBridge.bmi1 = false;
	sandyBridge.lzcnt = false;
	sandyBridge.f16c = false;
	const auto [met, written] = Guard(sandyBridge);
	CHECK_FALSE(met);
	CHECK(written.starts_with("Jettison needs an x86-64 CPU with AVX2"));
	CHECK(written.ends_with("This one is missing: AVX2, BMI1, LZCNT, F16C.\n"));
}


TEST_CASE("Cpu: the guard names one missing feature alone")
{
	CpuFeatures noPopcnt = kHaswell;
	noPopcnt.popcnt = false;
	const auto [met, written] = Guard(noPopcnt);
	CHECK_FALSE(met);
	CHECK(written.ends_with("missing: POPCNT.\n"));
}
