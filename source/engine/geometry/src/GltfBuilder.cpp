#include <jettison/geometry/GltfBuilder.h>

#include <fastgltf/core.hpp>

#include <algorithm>
#include <format>
#include <limits>
#include <stdexcept>
#include <utility>

#include "Extras.h"
#include <jettison/core/Text.h>
#include <jettison/math/Integer.h>

namespace Jettison::Geometry
{
namespace
{
// A word: glTF aligns an accessor to its component's size, and 4 bytes is the largest there is.
constexpr std::size_t kAlignment = 4;

// The binary chunk, which holds every view's stored bytes, compressed or not.
constexpr std::size_t kBinBuffer = 0;

// The fallback buffer that compressed views decode into.
constexpr std::size_t kFallbackBuffer = 1;
} // namespace


GltfBuilder::GltfBuilder(fastgltf::Asset &asset) : m_asset{asset}
{
}


std::size_t GltfBuilder::AddView(
    std::span<const std::byte> bytes, std::optional<std::size_t> stride,
    std::optional<fastgltf::BufferTarget> target)
{
	m_bin.resize(Math::AlignUp(m_bin.size(), kAlignment));
	fastgltf::BufferView view{};
	view.bufferIndex = kBinBuffer;
	view.byteOffset = m_bin.size();
	view.byteLength = bytes.size();
	if (stride)
		view.byteStride = *stride;
	if (target)
		view.target = *target;
	m_bin.insert(m_bin.end(), bytes.begin(), bytes.end());
	m_asset.bufferViews.push_back(std::move(view));
	return m_asset.bufferViews.size() - 1;
}


std::size_t GltfBuilder::AddCompressedView(
    std::span<const unsigned char> encoded, std::size_t count, std::size_t stride,
    fastgltf::MeshoptCompressionMode mode, fastgltf::BufferTarget target)
{
	m_bin.resize(Math::AlignUp(m_bin.size(), kAlignment));
	m_fallbackLength = Math::AlignUp(m_fallbackLength, kAlignment);
	fastgltf::BufferView view{};
	view.bufferIndex = kFallbackBuffer;
	view.byteOffset = m_fallbackLength;
	view.byteLength = count * stride;
	if (mode == fastgltf::MeshoptCompressionMode::Attributes)
		view.byteStride = stride;
	view.target = target;
	view.meshoptCompression = fastgltf::CompressedBufferView{
	    kBinBuffer, m_bin.size(), encoded.size(), count, mode, fastgltf::MeshoptCompressionFilter::None,
	    stride};
	const std::span<const std::byte> bytes = std::as_bytes(encoded);
	m_bin.insert(m_bin.end(), bytes.begin(), bytes.end());
	m_fallbackLength += view.byteLength;
	m_asset.bufferViews.push_back(std::move(view));
	return m_asset.bufferViews.size() - 1;
}


std::size_t GltfBuilder::AddAccessor(
    std::size_t view, std::size_t count, fastgltf::AccessorType type,
    fastgltf::ComponentType componentType, bool normalized)
{
	fastgltf::Accessor accessor{};
	accessor.bufferViewIndex = view;
	accessor.count = count;
	accessor.type = type;
	accessor.componentType = componentType;
	accessor.normalized = normalized;
	m_asset.accessors.push_back(std::move(accessor));
	return m_asset.accessors.size() - 1;
}


void GltfBuilder::Finish()
{
	m_bin.resize(Math::AlignUp(m_bin.size(), kAlignment));
	fastgltf::Buffer bin{};
	bin.byteLength = m_bin.size();
	bin.data = fastgltf::sources::Vector{std::move(m_bin)};
	m_asset.buffers.push_back(std::move(bin));
	if (m_fallbackLength == 0)
		return;
	fastgltf::Buffer fallback{};
	fallback.byteLength = m_fallbackLength;
	fallback.data = fastgltf::sources::Fallback{};
	m_asset.buffers.push_back(std::move(fallback));
}


void SetBounds(fastgltf::Accessor &accessor, std::span<const float> low, std::span<const float> high)
{
	auto min = fastgltf::AccessorBoundsArray::ForType<double>(low.size());
	auto max = fastgltf::AccessorBoundsArray::ForType<double>(high.size());
	for (std::size_t component = 0; component < low.size(); ++component)
		min.data<double>()[component] = double{low[component]};
	for (std::size_t component = 0; component < high.size(); ++component)
		max.data<double>()[component] = double{high[component]};
	accessor.min = std::move(min);
	accessor.max = std::move(max);
}


void SetBoundsOf(fastgltf::Accessor &accessor, std::span<const float> values, std::uint32_t components)
{
	std::vector<float> low(components, std::numeric_limits<float>::infinity());
	std::vector<float> high(components, -std::numeric_limits<float>::infinity());
	for (std::size_t index = 0; index < values.size(); ++index)
	{
		const std::size_t component = index % components;
		low[component] = std::min(low[component], values[index]);
		high[component] = std::max(high[component], values[index]);
	}
	SetBounds(accessor, low, high);
}


std::string MeshExtras(
    std::span<const std::string> targetNames, std::span<const WrinkleRegion> regions,
    std::string_view cooked, std::span<const PoseDriver> drivers, const GarmentMark *pGarment)
{
	std::string json{cooked};
	if (!targetNames.empty())
	{
		json += std::format("{}\"{}\":[", json.empty() ? "" : ",", kTargetNamesName);
		for (std::size_t index = 0; index < targetNames.size(); ++index)
			json += std::format("{}{}", index == 0 ? "" : ",", Core::JsonQuote(targetNames[index]));
		json += "]";
	}
	if (!regions.empty())
	{
		json += std::format("{}\"{}\":[", json.empty() ? "" : ",", kWrinkleRegionsName);
		for (std::size_t index = 0; index < regions.size(); ++index)
		{
			json += std::format(
			    "{}{{\"{}\":{},\"{}\":{{", index == 0 ? "" : ",", kRegionName,
			    Core::JsonQuote(regions[index].name), kDriversName);
			for (std::size_t driver = 0; driver < regions[index].drivers.size(); ++driver)
				json += std::format(
				    "{}{}:{}", driver == 0 ? "" : ",",
				    Core::JsonQuote(regions[index].drivers[driver].shape),
				    regions[index].drivers[driver].gain);
			json += "}}";
		}
		json += "]";
	}
	if (!drivers.empty())
	{
		json += std::format("{}\"{}\":[", json.empty() ? "" : ",", kPoseDriversName);
		for (std::size_t index = 0; index < drivers.size(); ++index)
		{
			const PoseDriver &driver = drivers[index];
			json += std::format(
			    "{}{{\"{}\":{},\"{}\":\"{}\",\"{}\":[", index == 0 ? "" : ",", kJointName,
			    Core::JsonQuote(driver.joint), kMeasureName,
			    driver.measure == PoseMeasure::Swing ? kSwingMeasure : kTwistMeasure, kPosesName);
			for (std::size_t pose = 0; pose < driver.poses.size(); ++pose)
			{
				const auto &[rotation, shapes] = driver.poses[pose];
				json += std::format(
				    "{}{{\"{}\":[{},{},{},{}],\"{}\":{{", pose == 0 ? "" : ",", kRotationName,
				    rotation.x, rotation.y, rotation.z, rotation.w, kShapesName);
				for (std::size_t shape = 0; shape < shapes.size(); ++shape)
					json += std::format(
					    "{}{}:{}", shape == 0 ? "" : ",", Core::JsonQuote(shapes[shape].shape),
					    shapes[shape].weight);
				json += "}}";
			}
			json += "]}";
		}
		json += "]";
	}
	if (pGarment != nullptr && !pGarment->follows.empty())
		json += std::format(
		    "{}\"{}\":{{\"{}\":{}}}", json.empty() ? "" : ",", kGarmentName, kFollowsName,
		    Core::JsonQuote(pGarment->follows));
	else if (pGarment != nullptr)
		json += std::format(
		    "{}\"{}\":{{\"{}\":{},\"{}\":{}}}", json.empty() ? "" : ",", kGarmentName, kClothName,
		    Core::JsonQuote(pGarment->cloth), kReachName, pGarment->reach);
	return json.empty() ? json : "{" + json + "}";
}


std::vector<std::byte> WriteModel(std::span<const ModelPart> parts, std::string_view name)
{
	fastgltf::Asset asset;
	GltfBuilder builder{asset};
	fastgltf::Mesh mesh{};
	mesh.name = name;
	for (const ModelPart &part : parts)
	{
		const std::size_t position =
		    builder.Add(part.positions, fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float);
		SetBoundsOf(
		    asset.accessors[position], {&part.positions.front().x, part.positions.size() * 3}, 3);
		const std::size_t normal =
		    builder.Add(part.normals, fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float);
		fastgltf::Primitive primitive{};
		primitive.type = fastgltf::PrimitiveType::Triangles;
		primitive.attributes.push_back({"POSITION", position});
		primitive.attributes.push_back({"NORMAL", normal});
		if (!part.uvs.empty())
			primitive.attributes.push_back(
			    {"TEXCOORD_0",
			     builder.Add(part.uvs, fastgltf::AccessorType::Vec2, fastgltf::ComponentType::Float)});
		if (!part.colors.empty())
			primitive.attributes.push_back(
			    {"COLOR_0",
			     builder.Add(
			         part.colors, fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float)});
		primitive.indicesAccessor = builder.Add(
		    part.triangles, fastgltf::AccessorType::Scalar, fastgltf::ComponentType::UnsignedInt);
		primitive.materialIndex = asset.materials.size();
		fastgltf::Material material{};
		material.name = part.material;
		asset.materials.push_back(std::move(material));
		mesh.primitives.push_back(std::move(primitive));
	}
	asset.meshes.push_back(std::move(mesh));
	fastgltf::Node node{};
	node.name = name;
	node.meshIndex = 0;
	asset.nodes.push_back(std::move(node));
	asset.scenes.push_back({{std::size_t{0}}, std::string{name}});
	asset.defaultScene = 0;
	builder.Finish();
	fastgltf::Exporter exporter;
	auto written = exporter.writeGltfBinary(asset);
	if (written.error() != fastgltf::Error::None)
		throw std::runtime_error(
		    std::format(
		        "Model {}: fastgltf could not write it ({})", name,
		        fastgltf::getErrorMessage(written.error())));
	return std::move(written.get().output);
}
} // namespace Jettison::Geometry
