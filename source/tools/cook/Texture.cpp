#include "Texture.h"

#include <ktx.h>
#define STB_IMAGE_IMPLEMENTATION
#include <glm/gtc/packing.hpp>
#include <stb_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <jettison/geometry/TextureMap.h>
#include <jettison/jobs/WorkerPool.h>

namespace Jettison::Cook
{
namespace
{
// VkFormat's values (the Vulkan registry), which libktx takes as integers: a CPU tree has no Vulkan
// headers.
constexpr std::uint32_t kR8Unorm = 9;
constexpr std::uint32_t kR8Srgb = 15;
constexpr std::uint32_t kR8G8B8Unorm = 23;
constexpr std::uint32_t kR8G8B8Srgb = 29;
constexpr std::uint32_t kR8G8B8A8Unorm = 37;
constexpr std::uint32_t kR8G8B8A8Srgb = 43;
constexpr std::uint32_t kR16G16B16A16Sfloat = 97;

constexpr int kGreyAlphaChannels = 2;

constexpr int kRgbaChannels = 4;

// How hard stored levels are packed: a tile's weights, mostly one material's, take 10 ms so.
constexpr std::uint32_t kStoredZstdLevel = 9;

// What EncodeLevels takes, which cooks what is made here and a running cook waits for. UASTC's level:
// 2048 texels square take 5 to 7 s of one thread, and up to twice that at the next, for an error no
// less. And how hard that is packed: 19 takes some four times as long for a twentieth less.
constexpr std::uint32_t kQuickQuality = 1;
constexpr std::uint32_t kQuickZstdLevel = 12;

// A 16-bit sample's largest value, and the byte's, for rounding one to the other.
constexpr std::uint32_t kWordLargest = 65535;

constexpr std::uint32_t kByteLargest = 255;

// What KTXwriter, the file's own record of what wrote it, says.
constexpr std::string_view kWriter = "Jettison's cook (jettison_cook)";

// A KTX 2 file's first twelve bytes.
constexpr std::array<unsigned char, 12> kKtx2Identifier{0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32,
                                                        0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};

// What KHR_texture_basisu requires both sides of a model's image to be multiples of.
constexpr std::uint32_t kBasisuSideMultiple = 4;

// A mip level, its samples 8 bits or, for a 16-bit data source, 16.
template <typename Sample> struct Level
{
	std::uint32_t width{};
	std::uint32_t height{};
	std::vector<Sample> pixels;
};


std::uint32_t Format(int channels, ColourSpace colourSpace)
{
	const bool srgb = colourSpace == ColourSpace::Srgb;
	if (channels == 1)
		return srgb ? kR8Srgb : kR8Unorm;
	if (channels == kRgbaChannels)
		return srgb ? kR8G8B8A8Srgb : kR8G8B8A8Unorm;
	return srgb ? kR8G8B8Srgb : kR8G8B8Unorm;
}


// The image's levels, the first as decoded and, while mipmaps are wanted, each below halved from it.
template <typename Sample>
std::vector<Level<Sample>> Levels(
    const Sample *pPixels, int width, int height, int channels, ColourSpace colourSpace, bool mipmaps)
{
	std::vector<Level<Sample>> levels(1);
	levels[0].width = static_cast<std::uint32_t>(width);
	levels[0].height = static_cast<std::uint32_t>(height);
	levels[0].pixels.assign(
	    pPixels, pPixels + (static_cast<std::size_t>(width) * static_cast<std::size_t>(height) *
	                        static_cast<std::size_t>(channels)));
	while (mipmaps && (levels.back().width > 1 || levels.back().height > 1))
	{
		const Level<Sample> &above = levels.back();
		Level<Sample> below{std::max(above.width / 2, 1u), std::max(above.height / 2, 1u), {}};
		below.pixels = Geometry::HalveImage<Sample>(
		    above.pixels, above.width, above.height, channels, colourSpace == ColourSpace::Srgb);
		levels.push_back(std::move(below));
	}
	return levels;
}


// A 16-bit level rounded to the 8 bits UASTC holds.
TextureLevel Narrow(const Level<std::uint16_t> &level)
{
	TextureLevel narrow{level.width, level.height, {}};
	narrow.pixels.reserve(level.pixels.size());
	for (const std::uint16_t value : level.pixels)
		narrow.pixels.push_back(
		    static_cast<std::uint8_t>(((value * kByteLargest) + (kWordLargest / 2)) / kWordLargest));
	return narrow;
}


// Scales the alpha of each level under the first, for as much of it to be at a cutoff or over as of the
// first's (TextureSettings::cutoff).
void KeepCoverage(std::span<TextureLevel> levels, float cutoff)
{
	const auto passes = static_cast<std::uint8_t>(std::ceil(cutoff * static_cast<float>(kByteLargest)));
	double covered = 0.0;
	for (TextureLevel &level : levels)
	{
		std::vector<std::uint8_t> alphas;
		for (std::size_t at = kRgbaChannels - 1; at < level.pixels.size(); at += kRgbaChannels)
			alphas.push_back(level.pixels[at]);
		const auto texels = static_cast<double>(alphas.size());
		if (&level == levels.data())
		{
			covered = static_cast<double>(std::ranges::count_if(
			              alphas, [&](std::uint8_t alpha) { return alpha >= passes; })) /
			          texels;
			continue;
		}

		// The least of as many as are to pass is to be at the cutoff.
		std::ranges::sort(alphas, std::greater{});
		const auto wanted = static_cast<std::size_t>(std::lround(covered * texels));
		if (wanted == 0 || alphas[wanted - 1] == 0)
			continue;
		const float scale = static_cast<float>(passes) / static_cast<float>(alphas[wanted - 1]);
		for (std::size_t at = kRgbaChannels - 1; at < level.pixels.size(); at += kRgbaChannels)
			level.pixels[at] = static_cast<std::uint8_t>(std::min(
			    std::lround(static_cast<float>(level.pixels[at]) * scale), long{kByteLargest}));
	}
}


struct TextureDeleter
{
	void operator()(ktxTexture2 *pTexture) const
	{
		ktxTexture2_Destroy(pTexture);
	}
};


void Check(KTX_error_code result, std::string_view name, std::string_view step)
{
	if (result != KTX_SUCCESS)
		throw std::runtime_error(
		    std::format(
		        "Cannot encode {} as KTX 2: {} failed ({})", name, step, ktxErrorString(result)));
}

using TexturePointer = std::unique_ptr<ktxTexture2, TextureDeleter>;


// The levels as a KTX 2 file of what they hold, not yet encoded.
TexturePointer Make(
    std::span<const TextureLevel> levels, std::uint32_t format, std::string_view name,
    ColourSpace colourSpace)
{
	ktxTextureCreateInfo info{};
	info.vkFormat = format;
	info.baseWidth = levels[0].width;
	info.baseHeight = levels[0].height;
	info.baseDepth = 1;
	info.numDimensions = 2;
	info.numLevels = static_cast<ktx_uint32_t>(levels.size());
	info.numLayers = 1;
	info.numFaces = 1;
	info.isArray = KTX_FALSE;
	info.generateMipmaps = KTX_FALSE;
	ktxTexture2 *pCreated = nullptr;
	Check(ktxTexture2_Create(&info, KTX_TEXTURE_CREATE_ALLOC_STORAGE, &pCreated), name, "creating it");
	TexturePointer pTexture{pCreated};

	// libktx gives every format BT.709; UASTC encoding keeps the primaries set here.
	if (colourSpace == ColourSpace::Linear)
		Check(
		    ktxTexture2_SetPrimaries(pTexture.get(), KHR_DF_PRIMARIES_UNSPECIFIED), name,
		    "unspecifying its primaries");
	for (std::size_t index = 0; index < levels.size(); ++index)
		Check(
		    ktxTexture_SetImageFromMemory(
		        ktxTexture(pTexture.get()), static_cast<ktx_uint32_t>(index), 0, 0,
		        levels[index].pixels.data(), levels[index].pixels.size()),
		    name, "setting a level");
	const std::string writer{kWriter};
	Check(
	    ktxHashList_AddKVPair(
	        &pTexture->kvDataHead, KTX_WRITER_KEY, static_cast<ktx_uint32_t>(writer.size() + 1),
	        writer.c_str()),
	    name, "naming its writer");
	return pTexture;
}


// The file's bytes, its levels packed by zstd.
std::vector<std::byte> Written(ktxTexture2 &texture, std::string_view name, std::uint32_t zstdLevel)
{
	Check(ktxTexture2_DeflateZstd(&texture, zstdLevel), name, "zstd");

	ktx_uint8_t *pBytes = nullptr;
	ktx_size_t size = 0;
	Check(ktxTexture_WriteToMemory(ktxTexture(&texture), &pBytes, &size), name, "writing it");
	const std::unique_ptr<ktx_uint8_t, decltype(&std::free)> pOwned{pBytes, &std::free};
	const auto *pFirst = reinterpret_cast<const std::byte *>(pBytes);
	return {pFirst, pFirst + size};
}

// libktx starts Basis Universal's encoder on its first compression behind a static flag with no lock
// (lib/basis_encode.cpp), so that compression runs alone: a blank image of one block, so the maps that
// follow encode side by side rather than all waiting on the first. One that throws leaves the next call
// to start it.
void StartEncoder()
{
	static std::once_flag started;
	std::call_once(
	    started,
	    []
	    {
		    constexpr std::string_view kName = "the encoder's first image";
		    ktxTextureCreateInfo info{};
		    info.vkFormat = kR8G8B8A8Unorm;
		    info.baseWidth = kBasisuSideMultiple;
		    info.baseHeight = kBasisuSideMultiple;
		    info.baseDepth = 1;
		    info.numDimensions = 2;
		    info.numLevels = 1;
		    info.numLayers = 1;
		    info.numFaces = 1;
		    ktxTexture2 *pCreated = nullptr;
		    Check(
		        ktxTexture2_Create(&info, KTX_TEXTURE_CREATE_ALLOC_STORAGE, &pCreated), kName,
		        "creating it");
		    const std::unique_ptr<ktxTexture2, TextureDeleter> pTexture{pCreated};
		    std::array<
		        std::uint8_t, std::size_t{kBasisuSideMultiple} * kBasisuSideMultiple * kRgbaChannels>
		        pixels{};
		    Check(
		        ktxTexture_SetImageFromMemory(
		            ktxTexture(pTexture.get()), 0, 0, 0, pixels.data(), pixels.size()),
		        kName, "setting its level");
		    ktxBasisParams params{};
		    params.structSize = sizeof params;
		    params.uastc = KTX_TRUE;
		    params.threadCount = 1;
		    Check(ktxTexture2_CompressBasisEx(pTexture.get(), &params), kName, "UASTC encoding");
	    });
}


std::vector<std::byte> Encoded(
    std::span<const TextureLevel> levels, int channels, std::string_view name, ColourSpace colourSpace,
    const TextureSettings &settings, std::uint32_t threads = 1)
{
	const TexturePointer pTexture = Make(levels, Format(channels, colourSpace), name, colourSpace);
	// One thread, and RDO on one too, which libktx documents as what makes the encoding deterministic.
	ktxBasisParams params{};
	params.structSize = sizeof params;
	params.uastc = KTX_TRUE;
	params.threadCount = threads;
	params.uastcFlags = settings.quality;
	params.uastcRDO = settings.rdo ? KTX_TRUE : KTX_FALSE;
	params.uastcRDONoMultithreading = KTX_TRUE;

	StartEncoder();
	Check(ktxTexture2_CompressBasisEx(pTexture.get(), &params), name, "UASTC encoding");
	return Written(*pTexture, name, settings.zstdLevel);
}
} // namespace


std::vector<std::byte> StoreLevels(
    std::span<const TextureLevel> levels, std::string_view name, ColourSpace colourSpace)
{
	const TexturePointer pTexture = Make(levels, Format(kRgbaChannels, colourSpace), name, colourSpace);
	return Written(*pTexture, name, kStoredZstdLevel);
}


std::vector<std::byte> EncodeLevels(
    std::span<const TextureLevel> levels, std::string_view name, ColourSpace colourSpace,
    std::uint32_t threads)
{
	TextureSettings settings;
	settings.quality = kQuickQuality;
	settings.rdo = false;
	settings.zstdLevel = kQuickZstdLevel;
	return Encoded(levels, kRgbaChannels, name, colourSpace, settings, threads);
}


std::vector<std::byte> StoreHalfFloats(
    std::span<const glm::vec4> texels, std::uint32_t side, std::string_view name)
{
	TextureLevel level{side, side, {}};
	level.pixels.reserve(texels.size() * sizeof(std::uint64_t));
	for (const glm::vec4 &texel : texels)
	{
		const std::uint64_t packed = glm::packHalf4x16(texel);
		const auto *pPacked = reinterpret_cast<const std::uint8_t *>(&packed);
		level.pixels.insert(level.pixels.end(), pPacked, pPacked + sizeof packed);
	}
	const TexturePointer pTexture =
	    Make(std::span{&level, 1}, kR16G16B16A16Sfloat, name, ColourSpace::Linear);
	return Written(*pTexture, name, kStoredZstdLevel);
}


std::vector<std::byte> EncodeTexture(
    std::span<const std::byte> image, std::string_view name, ColourSpace colourSpace,
    const TextureSettings &settings)
{
	if (image.size() >= kKtx2Identifier.size() &&
	    std::memcmp(image.data(), kKtx2Identifier.data(), kKtx2Identifier.size()) == 0)
		return {image.begin(), image.end()};

	int width = 0;
	int height = 0;
	int channels = 0;
	const auto *pImage = reinterpret_cast<const stbi_uc *>(image.data());
	const int length = static_cast<int>(image.size());
	if (stbi_info_from_memory(pImage, length, &width, &height, &channels) == 0)
		throw std::runtime_error(std::format("Cannot decode {}: {}", name, stbi_failure_reason()));
	const int wanted = channels == kGreyAlphaChannels ? kRgbaChannels : 0;
	const auto undecoded = [&]
	{ return std::runtime_error(std::format("Cannot decode {}: {}", name, stbi_failure_reason())); };

	// A 16-bit data source (a normal or height map) is mipmapped at 16 bits, each level rounded to 8
	// once: stb_image's 8-bit read truncates, and a level made from truncated bytes passes the loss on
	// to every level below it. Colour is read as 8 bits, its mipmaps averaged in linear light.
	std::vector<TextureLevel> levels;
	if (colourSpace == ColourSpace::Linear && stbi_is_16_bit_from_memory(pImage, length) != 0)
	{
		const std::unique_ptr<stbi_us, decltype(&stbi_image_free)> pPixels{
		    stbi_load_16_from_memory(pImage, length, &width, &height, &channels, wanted),
		    &stbi_image_free};
		if (!pPixels)
			throw undecoded();
		if (wanted != 0)
			channels = wanted;
		for (const Level<std::uint16_t> &level :
		     Levels(pPixels.get(), width, height, channels, colourSpace, settings.mipmaps))
			levels.push_back(Narrow(level));
	}
	else
	{
		const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pPixels{
		    stbi_load_from_memory(pImage, length, &width, &height, &channels, wanted),
		    &stbi_image_free};
		if (!pPixels)
			throw undecoded();
		if (wanted != 0)
			channels = wanted;
		for (Level<std::uint8_t> &level :
		     Levels(pPixels.get(), width, height, channels, colourSpace, settings.mipmaps))
			levels.push_back({level.width, level.height, std::move(level.pixels)});
		if (settings.cutoff > 0.0f && channels == kRgbaChannels)
			KeepCoverage(levels, settings.cutoff);
	}

	return Encoded(levels, channels, name, colourSpace, settings);
}


void CheckModelImage(std::span<const std::byte> ktx2, std::string_view name, ColourSpace colourSpace)
{
	// Its header, descriptor and index only: no level is loaded.
	ktxTexture2 *pRead = nullptr;
	if (ktxTexture2_CreateFromMemory(
	        reinterpret_cast<const ktx_uint8_t *>(ktx2.data()), ktx2.size(),
	        KTX_TEXTURE_CREATE_NO_FLAGS, &pRead) != KTX_SUCCESS)
		throw std::runtime_error(std::format("{}: it is not a KTX 2 file libktx reads", name));
	const std::unique_ptr<ktxTexture2, TextureDeleter> pTexture{pRead};

	// KHR_texture_basisu: UASTC, supercompressed by zstd or not, or ETC1S in BasisLZ.
	const khr_df_model_e model = ktxTexture2_GetColorModel_e(pTexture.get());
	const ktxSupercmpScheme scheme = pTexture->supercompressionScheme;
	const bool uastc = model == KHR_DF_MODEL_UASTC && (scheme == KTX_SS_NONE || scheme == KTX_SS_ZSTD);
	const bool etc1s = model == KHR_DF_MODEL_ETC1S && scheme == KTX_SS_BASIS_LZ;
	if (!uastc && !etc1s)
		throw std::runtime_error(
		    std::format(
		        "{}: KHR_texture_basisu needs an image in a model to be Basis Universal, UASTC or "
		        "ETC1S, and it is not; give the model its source image to encode",
		        name));
	if (colourSpace == ColourSpace::Linear &&
	    ktxTexture2_GetPrimaries_e(pTexture.get()) != KHR_DF_PRIMARIES_UNSPECIFIED)
		throw std::runtime_error(
		    std::format(
		        "{}: KHR_texture_basisu needs a data image in a model to have its colour primaries "
		        "unspecified, and it names them; give the model its source image to encode",
		        name));

	const std::uint32_t width = pTexture->baseWidth;
	const std::uint32_t height = pTexture->baseHeight;
	if (width == 0 || height == 0 || width % kBasisuSideMultiple != 0 ||
	    height % kBasisuSideMultiple != 0)
		throw std::runtime_error(
		    std::format(
		        "{}: it is {} by {}, and KHR_texture_basisu needs an image in a model to have sides "
		        "that are multiples of {}; resize the source",
		        name, width, height, kBasisuSideMultiple));
}


std::vector<TextureLevel> ColourLevels(std::span<const std::byte> ktx2, std::string_view name)
{
	const auto check = [&](KTX_error_code result)
	{
		if (result != KTX_SUCCESS)
			throw std::runtime_error(
			    std::format("Cannot read the texels of {}: {}", name, ktxErrorString(result)));
	};
	ktxTexture2 *pRead = nullptr;
	check(ktxTexture2_CreateFromMemory(
	    reinterpret_cast<const ktx_uint8_t *>(ktx2.data()), ktx2.size(),
	    KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &pRead));
	const std::unique_ptr<ktxTexture2, TextureDeleter> texture{pRead};
	if (ktxTexture2_NeedsTranscoding(texture.get()))
		check(ktxTexture2_TranscodeBasis(texture.get(), KTX_TTF_RGBA32, 0));
	else if (texture->vkFormat != kR8G8B8A8Srgb && texture->vkFormat != kR8G8B8A8Unorm)
		throw std::runtime_error(
		    std::format(
		        "Cannot read the texels of {}: it is neither Basis Universal nor of four bytes a texel",
		        name));
	std::vector<TextureLevel> levels;
	for (std::uint32_t index = 0; index < texture->numLevels; ++index)
	{
		TextureLevel &level = levels.emplace_back();
		level.width = std::max(texture->baseWidth >> index, 1u);
		level.height = std::max(texture->baseHeight >> index, 1u);
		ktx_size_t offset = 0;
		check(ktxTexture2_GetImageOffset(texture.get(), index, 0, 0, &offset));
		const ktx_uint8_t *pTexels = ktxTexture_GetData(ktxTexture(texture.get())) + offset;
		level.pixels.assign(
		    pTexels, pTexels + (std::size_t{level.width} * level.height * kRgbaChannels));
	}
	return levels;
}


std::vector<Geometry::AlphaLevel> AlphaLevels(std::span<const std::byte> ktx2, std::string_view name)
{
	std::vector<Geometry::AlphaLevel> levels;
	for (const TextureLevel &read : ColourLevels(ktx2, name))
	{
		Geometry::AlphaLevel &level = levels.emplace_back();
		level.width = read.width;
		level.height = read.height;
		level.alpha.reserve(read.pixels.size() / kRgbaChannels);
		for (std::size_t alpha = kRgbaChannels - 1; alpha < read.pixels.size(); alpha += kRgbaChannels)
			level.alpha.push_back(read.pixels[alpha]);
	}
	return levels;
}
} // namespace Jettison::Cook
