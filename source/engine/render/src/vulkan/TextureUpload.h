#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>

#include <jettison/render/ColourGrade.h>
#include <jettison/render/Texture.h>

#include "vulkan/DeviceContext.h"
#include "vulkan/Owned.h"

namespace Jettison::Render
{
VkFormat ToVkFormat(TextureFormat format);

// A decoded texture made a device-local image with every level it has, and its view, through a
// staging buffer and a submission waited on, so it is ready to sample when this returns. Throws
// std::runtime_error naming the texture for one the device does not sample (BC7 without block
// compression) or one with no texels, and leaves image and view empty when it throws. Materials
// and the overlay's textures both come here.
void UploadTexture(
    DeviceContext &deviceContext, const TextureData &data, const std::string &name, Image &image,
    Owned<VkImageView> &view);

// A colour grade's table made a device-local 3D image of half floats, an entry a texel, and its view,
// and the staging buffer returned holding its entries. Nothing is submitted: the image holds the table
// once a command buffer with RecordGradeCopy has run, and the buffer is kept until then. Leaves image
// and view empty when it throws.
Buffer StageGrade(
    DeviceContext &deviceContext, const ColourLut &lut, const std::string &name, Image &image,
    Owned<VkImageView> &view);

// The staged entries of a table of size entries a side copied into its image, which moves from
// undefined to sampled by the fragment stage, ordered before every later read on the queue.
void RecordGradeCopy(
    VkCommandBuffer commandBuffer, const Buffer &staging, VkImage image, std::uint32_t size);
} // namespace Jettison::Render
