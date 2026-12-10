#include "DeviceFixture.h"

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <format>
#include <stdexcept>
#include <utility>

namespace Jettison::Render
{
TestDevice::TestDevice(std::initializer_list<const char *> requested)
{
	// The last try's error is the one reported: by default the device any driver would have been made
	// with.
	for (const char *name : requested)
	{
		window = std::make_shared<Window>();
		context = std::make_shared<DeviceContext>(window);
		context->SetRequestedDevice(name);
		try
		{
			window->Init(true);
			context->Init();
			why.clear();
			return;
		}
		catch (const std::exception &error)
		{
			why = error.what();
			context->Destroy();
			window->Destroy();
			window.reset();
			context.reset();
		}
	}

	const char *required = std::getenv(kRequireDevice);
	if (required != nullptr && *required != '\0')
		throw std::runtime_error(
		    std::format("no Vulkan device, and {} asks for one: {}", kRequireDevice, why));
}


void ReleaseModel(DeviceContext &context, Model &model)
{
	Buffer vertices;
	Buffer indices;
	Buffer streams;
	Buffer meshlets;
	std::uint64_t stream = 0;
	model.TakeBuffers(vertices, indices, streams, meshlets, stream);
	for (Buffer *pBuffer : {&vertices, &indices, &streams, &meshlets})
		context.DestroyBuffer(*pBuffer);
}


TestDevice::~TestDevice()
{
	if (!context)
		return;
	context->WaitIdle();
	context->Destroy();
	window->Destroy();
}
} // namespace Jettison::Render
