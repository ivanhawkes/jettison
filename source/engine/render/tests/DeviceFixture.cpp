#include "DeviceFixture.h"

#include <cstdint>
#include <exception>
#include <utility>

namespace Jettison::Render
{
namespace
{
// Part of lavapipe's device name ("llvmpipe (LLVM 21.1.8, 256 bits)"), which DeviceContext matches.
constexpr const char *kPreferredDevice = "llvmpipe";
} // namespace


TestDevice::TestDevice()
{
	// Lavapipe first, then whatever the loader and the device choice give; the second try's error is
	// the one reported, since it is the device any driver would have been made with.
	for (const char *requested : {kPreferredDevice, ""})
	{
		window = std::make_shared<Window>();
		context = std::make_shared<DeviceContext>(window);
		context->SetRequestedDevice(requested);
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
