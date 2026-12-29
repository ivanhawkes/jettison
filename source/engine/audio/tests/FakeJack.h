#pragma once

#include <dlfcn.h>

#include <algorithm>
#include <cstdint>
#include <list>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// A JACK server for the suite, in a library of JACK's name (FakeJack.cpp): the engine loads that by its
// name, and once this has been loaded by its path the name is this one's, so the machine's own is never
// met. It has one client, and no thread: a cycle is run by the test.
struct FakeJack
{
	static constexpr unsigned long kInput = 0x1;
	static constexpr unsigned long kOutput = 0x2;
	static constexpr unsigned long kPhysical = 0x4;

	struct Port
	{
		std::string name;
		unsigned long flags{0};

		// In frames, of a card's.
		std::uint32_t latency{0};

		// What a cycle takes from a card's output or leaves in its input, and what the client reads and
		// fills.
		std::vector<float> samples{};
		std::set<std::string> joined{};
	};

	// The machine's, loaded in place of any other. Throws if another JACK is there already.
	static FakeJack &Load(const char *pPath)
	{
		void *pLibrary = dlopen(pPath, RTLD_NOW | RTLD_LOCAL);
		if (pLibrary == nullptr || dlopen("libjack.so.0", RTLD_NOW | RTLD_NOLOAD) != pLibrary)
			throw std::runtime_error("the suite's own JACK is not the one that would be met");
		return *static_cast<FakeJack *>(dlsym(pLibrary, "TheFakeJack"));
	}


	Port *Find(std::string_view name)
	{
		const auto found = std::ranges::find(ports, name, &Port::name);
		return found != ports.end() ? &*found : nullptr;
	}


	// One cycle, beginning at a time in microseconds of the steady clock.
	void Cycle(std::uint32_t frames, std::uint64_t at)
	{
		const std::scoped_lock lock{running};
		began = at;
		block = frames;
		{
			const std::scoped_lock held{changing};
			for (Port &port : ports)
				port.samples.resize(frames);
			for (Port &port : ports)
				if ((port.flags & (kInput | kPhysical)) == kInput)
					Gather(port);
		}
		if (pProcess != nullptr && active)
			pProcess(frames, pProcessData);
		const std::scoped_lock held{changing};
		for (Port &port : ports)
			if ((port.flags & (kInput | kPhysical)) == (kInput | kPhysical))
				Gather(port);
		frame += frames;
	}


	void Gather(Port &into)
	{
		std::ranges::fill(into.samples, 0.0f);
		for (const std::string &name : into.joined)
			if (const Port *pFrom = Find(name))
				std::ranges::transform(
				    into.samples, pFrom->samples, into.samples.begin(),
				    [](float a, float b) { return a + b; });
	}

	// No server answers.
	bool refuses{false};
	std::uint32_t rate{48000};
	std::list<Port> ports;

	// The client's.
	bool open{false};
	bool active{false};
	int (*pProcess)(std::uint32_t, void *){nullptr};
	void *pProcessData{nullptr};
	void (*pShutdown)(void *){nullptr};
	void *pShutdownData{nullptr};

	// A cycle runs, and the list of ports or what is joined is read or changed.
	std::mutex running;
	std::mutex changing;
	std::uint32_t frame{0};
	std::uint32_t block{0};
	std::uint64_t began{0};
};
