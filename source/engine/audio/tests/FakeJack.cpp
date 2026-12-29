#include "FakeJack.h"

#include <cerrno>
#include <chrono>
#include <cstddef>

namespace
{
FakeJack::Port *Of(void *pPort)
{
	return static_cast<FakeJack::Port *>(pPort);
}
} // namespace

extern "C"
{
	FakeJack TheFakeJack;


	void *jack_client_open(const char * /*name*/, int /*options*/, int *pStatus, ...)
	{
		if (TheFakeJack.refuses)
		{
			*pStatus = 0x11;
			return nullptr;
		}
		TheFakeJack.open = true;
		return &TheFakeJack;
	}


	int jack_client_close(void * /*client*/)
	{
		const std::scoped_lock lock{TheFakeJack.running};
		std::erase_if(
		    TheFakeJack.ports,
		    [](const FakeJack::Port &port) { return (port.flags & FakeJack::kPhysical) == 0; });
		TheFakeJack.pProcess = nullptr;
		TheFakeJack.open = TheFakeJack.active = false;
		return 0;
	}


	int jack_activate(void * /*client*/)
	{
		const std::scoped_lock lock{TheFakeJack.running};
		TheFakeJack.active = true;
		return 0;
	}


	std::uint32_t jack_get_sample_rate(void * /*client*/)
	{
		return TheFakeJack.rate;
	}


	int jack_set_process_callback(
	    void * /*client*/, int (*pProcess)(std::uint32_t, void *), void *pData)
	{
		TheFakeJack.pProcess = pProcess;
		TheFakeJack.pProcessData = pData;
		return 0;
	}


	void jack_on_shutdown(void * /*client*/, void (*pShutdown)(void *), void *pData)
	{
		TheFakeJack.pShutdown = pShutdown;
		TheFakeJack.pShutdownData = pData;
	}


	void *jack_port_register(
	    void * /*client*/, const char *pName, const char * /*type*/, unsigned long flags,
	    unsigned long /*size*/)
	{
		const std::scoped_lock lock{TheFakeJack.changing};
		return &TheFakeJack.ports.emplace_back(
		    FakeJack::Port{.name = std::string{"Jettison:"} + pName, .flags = flags});
	}


	int jack_port_unregister(void * /*client*/, void *pPort)
	{
		const std::scoped_lock lock{TheFakeJack.running, TheFakeJack.changing};
		std::erase_if(
		    TheFakeJack.ports, [pPort](const FakeJack::Port &port) { return &port == pPort; });
		return 0;
	}


	void *jack_port_get_buffer(void *pPort, std::uint32_t frames)
	{
		Of(pPort)->samples.resize(frames);
		return Of(pPort)->samples.data();
	}


	const char *jack_port_name(const void *pPort)
	{
		return static_cast<const FakeJack::Port *>(pPort)->name.c_str();
	}


	void *jack_port_by_name(void * /*client*/, const char *pName)
	{
		const std::scoped_lock lock{TheFakeJack.changing};
		return TheFakeJack.Find(pName);
	}


	const char **jack_get_ports(
	    void * /*client*/, const char * /*names*/, const char * /*types*/, unsigned long flags)
	{
		const std::scoped_lock lock{TheFakeJack.changing};
		std::vector<const char *> names;
		for (const FakeJack::Port &port : TheFakeJack.ports)
			if ((port.flags & flags) == flags)
				names.push_back(port.name.c_str());
		if (names.empty())
			return nullptr;
		names.push_back(nullptr);
		auto **ppNames = new const char *[names.size()];
		std::ranges::copy(names, ppNames);
		return ppNames;
	}


	void jack_free(void *pNames)
	{
		delete[] static_cast<const char **>(pNames);
	}


	int jack_connect(void * /*client*/, const char *pFrom, const char *pTo)
	{
		const std::scoped_lock lock{TheFakeJack.changing};
		FakeJack::Port *pInto = TheFakeJack.Find(pTo);
		if (pInto == nullptr || TheFakeJack.Find(pFrom) == nullptr)
			return EINVAL;
		return pInto->joined.insert(pFrom).second ? 0 : EEXIST;
	}


	void jack_port_get_latency_range(void *pPort, int /*mode*/, std::uint32_t *pRange)
	{
		pRange[0] = pRange[1] = Of(pPort)->latency;
	}


	std::uint64_t jack_get_time()
	{
		return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
		                                      std::chrono::steady_clock::now().time_since_epoch())
		                                      .count());
	}


	int jack_get_cycle_times(
	    const void * /*client*/, std::uint32_t *pFrame, std::uint64_t *pBegan, std::uint64_t *pNext,
	    float *pPeriod)
	{
		*pFrame = TheFakeJack.frame;
		*pBegan = TheFakeJack.began;
		*pPeriod = static_cast<float>(TheFakeJack.block) * 1e6f / static_cast<float>(TheFakeJack.rate);
		*pNext = TheFakeJack.began + static_cast<std::uint64_t>(*pPeriod);
		return 0;
	}
}
