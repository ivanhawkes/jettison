#include <jettison/render/Screenshot.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cstddef>
#include <system_error>

#include <jettison/core/Log.h>
#include <jettison/geometry/TextureMap.h>
#include <jettison/profile/FrameEvents.h>

#include "RenderLog.h"

namespace Jettison::Render
{
bool WriteScreenshot(const ScreenshotRequest &request, const Screenshot &frame)
{
	const std::filesystem::path &path = request.path;
	const Profile::ScopedEvent event{"screenshots", path.native()};
	const std::size_t pixelCount = std::size_t{frame.width} * frame.height;
	if (pixelCount == 0 || frame.pixels.size() != pixelCount * 4)
	{
		Core::Log(
		    Core::Severity::Error, kRender, "screenshot {}: {} bytes for a frame of {} x {}",
		    path.string(), frame.pixels.size(), frame.width, frame.height);
		return false;
	}
	if (path.has_parent_path())
	{
		std::error_code error;
		std::filesystem::create_directories(path.parent_path(), error);
		if (error)
		{
			Core::Log(
			    Core::Severity::Error, kRender, "screenshot {}: {}", path.string(), error.message());
			return false;
		}
	}

	const bool bgra = frame.order == PixelOrder::Bgra;
	std::vector<std::uint8_t> rgb(pixelCount * 3);
	for (std::size_t pixel = 0; pixel < pixelCount; ++pixel)
	{
		const std::uint8_t *source = &frame.pixels[pixel * 4];
		rgb[pixel * 3 + 0] = source[bgra ? 2 : 0];
		rgb[pixel * 3 + 1] = source[1];
		rgb[pixel * 3 + 2] = source[bgra ? 0 : 2];
	}
	std::uint32_t width = frame.width;
	std::uint32_t height = frame.height;
	if (request.width != 0 && request.width < frame.width)
	{
		width = request.width;
		const std::uint64_t rounded =
		    (std::uint64_t{frame.height} * width + frame.width / 2) / frame.width;
		height = std::max(static_cast<std::uint32_t>(rounded), 1u);
		rgb = Geometry::ShrinkImage(rgb, frame.width, frame.height, width, height);
	}
	const int written = stbi_write_png(
	    path.string().c_str(), static_cast<int>(width), static_cast<int>(height), 3, rgb.data(),
	    static_cast<int>(width * 3));
	if (written == 0)
	{
		Core::Log(Core::Severity::Error, kRender, "screenshot {}: could not be written", path.string());
		return false;
	}
	Core::Log(Core::Severity::Info, kRender, "screenshot {}: {} x {}", path.string(), width, height);
	return true;
}
} // namespace Jettison::Render
