#include "RmlInterfaces.h"

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/Log.h>
#include <RmlUi/Core/StringUtilities.h>

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/core/Bytes.h>
#include <jettison/core/Log.h>
#include <jettison/render/Texture.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/vfs/FileSystem.h>

#include "UiLog.h"

namespace Jettison::Ui::Detail
{
namespace
{
// A stylesheet a mod's `<name>.patch.rcss` is appended to, so its rules come after the text below
// them and win by the cascade; a mod that wants none of the base's replaces the whole file instead.
constexpr std::string_view kStylesheetExtension = ".rcss";

// A document or template, which RmlUi parses as XML.
constexpr std::string_view kDocumentExtension = ".rml";

// The largest document, template or stylesheet RmlUi is given. The engine's largest is base.rcss,
// 4.9 KiB, and Manifest's 2.8 KiB (2026-11-28): this is hundreds of screens' worth, and keeps a mod's
// file from being read whole however large.
constexpr std::size_t kMaxDocumentBytes = Core::kMebibyte;

// The deepest elements nest in a document. RmlUi builds, lays out and destroys its element tree by
// recursion, so the depth is a bound on its stack; the engine's and Manifest's screens nest under
// ten deep, at most 8 (2026-11-28).
constexpr std::size_t kMaxDocumentDepth = 256;

// A line between the texts, so a patch is not glued to a last line the file left unterminated.
constexpr std::byte kStylesheetSeparator{'\n'};

// An attribute RmlUi reads as a data binding's expression (data-if, data-attr-id), never as text.
constexpr std::string_view kDataAttributePrefix = "data-";

// RmlUi draws no character below the space, so none of them needs a face.
constexpr char32_t kFirstDrawnCharacter = U' ';

// What RmlUi is given for an image still decoding, or one that failed: not 0, which RmlUi takes as a
// failure for good and logs a second time, and never an overlay's identifier, which counts up from 1.
constexpr Rml::TextureHandle kPendingTexture = std::numeric_limits<Rml::TextureHandle>::max();


// The stylesheet as the mounts layer it (Vfs::FileSystem::ReadPatched): the topmost whole file,
// then each patch over it in mount order.
std::optional<std::vector<std::byte>> ReadStylesheet(
    const Vfs::FileSystem &files, const std::string &path)
{
	std::optional<Vfs::PatchedFile> found = files.ReadPatched(path);
	if (!found)
		return std::nullopt;
	std::vector<std::byte> text;
	for (Vfs::PatchedLayer &layer : found->layers)
	{
		if (!text.empty())
			text.push_back(kStylesheetSeparator);
		text.insert(text.end(), layer.bytes.begin(), layer.bytes.end());
	}
	return text;
}


// The image's top level, alpha premultiplied, as RmlUi draws it; a file holds it straight. Throws
// std::runtime_error naming the file for one stb_image cannot read.
Render::OverlayTexture DecodeForOverlay(std::span<const std::byte> bytes, std::string_view source)
{
	const Render::TextureData decoded = Render::DecodeImage(bytes, true, source);
	const Render::TextureLevel &top = decoded.levels.front();
	Render::OverlayTexture texture{top.width, top.height, {}};
	texture.texels.assign(
	    decoded.bytes.begin() + static_cast<std::ptrdiff_t>(top.offset),
	    decoded.bytes.begin() + static_cast<std::ptrdiff_t>(top.offset + top.size));
	for (std::size_t texel = 0; texel + 3 < texture.texels.size(); texel += 4)
	{
		const auto alpha = static_cast<unsigned>(texture.texels[texel + 3]);
		for (std::size_t channel = 0; channel < 3; ++channel)
			texture.texels[texel + channel] = static_cast<std::byte>(
			    (static_cast<unsigned>(texture.texels[texel + channel]) * alpha + 127) / 255);
	}
	return texture;
}


// How deep the document's elements nest at most, read as RmlUi's XML parser reads tags: an element
// opens at "<" and a letter and closes at "</" or at the "/>" ending its tag, a quoted attribute's
// value holding neither, and comments and declarations ("<!", "<?") hold no element. An element left
// open counts as nesting what follows, so the depth is never less than RmlUi's.
std::size_t DocumentDepth(std::string_view text)
{
	std::size_t depth = 0;
	std::size_t deepest = 0;
	std::size_t at = 0;
	const auto skipPast = [&](std::string_view end)
	{
		const std::size_t found = text.find(end, at);
		at = found == std::string_view::npos ? text.size() : found + end.size();
	};
	while ((at = text.find('<', at)) != std::string_view::npos)
	{
		++at;
		if (text.substr(at).starts_with("!--"))
			skipPast("-->");
		else if (at < text.size() && (text[at] == '!' || text[at] == '?'))
			skipPast(">");
		else if (at < text.size() && text[at] == '/')
		{
			depth -= depth > 0 ? 1 : 0;
			skipPast(">");
		}
		else if (at < text.size() && std::isalpha(static_cast<unsigned char>(text[at])) != 0)
		{
			deepest = std::max(deepest, ++depth);
			char quote = 0;
			char last = 0;
			for (; at < text.size() && (quote != 0 || text[at] != '>'); ++at)
			{
				if (quote == 0 && (text[at] == '"' || text[at] == '\''))
					quote = text[at];
				else if (text[at] == quote)
					quote = 0;
				last = text[at];
			}
			if (last == '/')
				--depth;
		}
	}
	return deepest;
}


// The checks of a document, template or stylesheet made before RmlUi parses it: its size, and a
// document's depth. Logs the problem, naming the file, and returns false for one that breaks them.
bool CheckDocument(std::span<const std::byte> bytes, const std::string &path)
{
	std::string problem;
	if (bytes.size() > kMaxDocumentBytes)
		problem = std::format(
		    "it is {} bytes, more than the {} a document may be", bytes.size(), kMaxDocumentBytes);
	else if (path.ends_with(kDocumentExtension))
	{
		const std::size_t depth = DocumentDepth(Core::AsText(bytes));
		if (depth > kMaxDocumentDepth)
			problem = std::format(
			    "its elements nest {} deep, past the {} a document may", depth, kMaxDocumentDepth);
	}
	if (problem.empty())
		return true;
	Core::Log(Core::Severity::Error, kUi, "'{}' is refused: {}", path, problem);
	return false;
}

static_assert(sizeof(Rml::Vertex) == sizeof(Render::OverlayVertex));
static_assert(offsetof(Rml::Vertex, colour) == offsetof(Render::OverlayVertex, color));
static_assert(offsetof(Rml::Vertex, tex_coord) == offsetof(Render::OverlayVertex, uv));
} // namespace


Rml::FileHandle FileInterface::Open(const Rml::String &path)
{
	try
	{
		// RmlUi asks for a path a document wrote, which may not be one the VFS accepts; that is a file
		// it does not have, not a reason to stop.
		if (!Vfs::FileSystem::IsValidPath(path))
			return 0;
		Note(path);
		if (path.ends_with(kStylesheetExtension))
			Note(Vfs::FileSystem::PatchPath(path));
		auto bytes =
		    path.ends_with(kStylesheetExtension) ? ReadStylesheet(m_files, path) : m_files.Read(path);
		if (!bytes)
			return 0;
		if ((path.ends_with(kDocumentExtension) || path.ends_with(kStylesheetExtension)) &&
		    !CheckDocument(*bytes, path))
			return 0;
		const Rml::FileHandle handle = m_next++;
		m_open.emplace(handle, std::make_unique<OpenFile>(OpenFile{std::move(*bytes), 0}));
		return handle;
	}
	catch (const std::exception &error)
	{
		Core::Log(Core::Severity::Error, kUi, "Could not read '{}': {}", path, error.what());
		return 0;
	}
}


std::vector<std::string> FileInterface::TakeChanged()
{
	std::vector<std::string> changed;
	for (auto &[path, info] : m_opened)
	{
		std::optional<Vfs::FileInfo> now = m_files.Find(path);
		if (now == info)
			continue;
		info = now;
		changed.push_back(path);
	}
	return changed;
}


void FileInterface::Note(const std::string &path)
{
	m_opened.insert_or_assign(path, m_files.Find(path));
}


void FileInterface::Close(Rml::FileHandle file)
{
	m_open.erase(file);
}


FileInterface::OpenFile *FileInterface::Find(Rml::FileHandle file)
{
	const auto found = m_open.find(file);
	return found != m_open.end() ? found->second.get() : nullptr;
}


size_t FileInterface::Read(void *buffer, size_t size, Rml::FileHandle file)
{
	OpenFile *open = Find(file);
	if (!open)
		return 0;
	const std::size_t count = std::min(size, open->bytes.size() - open->offset);
	if (count > 0)
		std::memcpy(buffer, open->bytes.data() + open->offset, count);
	open->offset += count;
	return count;
}


bool FileInterface::Seek(Rml::FileHandle file, long offset, int origin)
{
	OpenFile *open = Find(file);
	if (!open)
		return false;
	long base = 0;
	if (origin == SEEK_CUR)
		base = static_cast<long>(open->offset);
	else if (origin == SEEK_END)
		base = static_cast<long>(open->bytes.size());
	const long target = base + offset;
	if (target < 0 || target > static_cast<long>(open->bytes.size()))
		return false;
	open->offset = static_cast<std::size_t>(target);
	return true;
}


size_t FileInterface::Tell(Rml::FileHandle file)
{
	const OpenFile *open = Find(file);
	return open ? open->offset : 0;
}


size_t FileInterface::Length(Rml::FileHandle file)
{
	const OpenFile *open = Find(file);
	return open ? open->bytes.size() : 0;
}


bool SystemInterface::LogMessage(Rml::Log::Type type, const Rml::String &message)
{
	Core::Severity severity = Core::Severity::Info;
	switch (type)
	{
		case Rml::Log::LT_ALWAYS:
		case Rml::Log::LT_ERROR:
		case Rml::Log::LT_ASSERT: severity = Core::Severity::Error; break;
		case Rml::Log::LT_WARNING: severity = Core::Severity::Warning; break;
		case Rml::Log::LT_INFO: severity = Core::Severity::Info; break;
		case Rml::Log::LT_DEBUG: severity = Core::Severity::Debug; break;
		default: severity = Core::Severity::Info; break;
	}
	if (severity >= Core::Severity::Warning && type != Rml::Log::LT_ALWAYS)
		++m_problems;
	Core::Log(severity, kUi, "{}", message);

	// True carries on: a failed RmlUi assertion is reported, not a trap into a debugger.
	return true;
}


void SystemInterface::SetClipboardText(const Rml::String &text)
{
	if (m_clipboard.write)
		m_clipboard.write(text);
	else
		Rml::SystemInterface::SetClipboardText(text);
}


void SystemInterface::GetClipboardText(Rml::String &text)
{
	if (m_clipboard.read)
		text = m_clipboard.read();
	else
		Rml::SystemInterface::GetClipboardText(text);
}


int SystemInterface::TranslateString(Rml::String &translated, const Rml::String &input)
{
	// Most of a document's text has no key, and is the same text back.
	int replaced = 0;
	translated = input.find("[[") == Rml::String::npos ? input : m_strings.Translate(input, replaced);
	CheckCovered(translated);
	return replaced;
}


void AttributeTranslator::OnElementCreate(Rml::Element *element)
{
	Rml::ElementAttributes translated;
	for (const auto &[name, value] : element->GetAttributes())
	{
		if (name.starts_with(kDataAttributePrefix) || value.GetType() != Rml::Variant::STRING)
			continue;
		const auto &text = value.GetReference<Rml::String>();
		if (text.find("[[") == Rml::String::npos)
			continue;
		Rml::String result;
		if (m_system.TranslateString(result, text) > 0)
			translated.emplace(name, std::move(result));
	}
	if (!translated.empty())
		element->SetAttributes(translated);
}


void SystemInterface::CheckCovered(const Rml::String &text)
{
	// With no face loaded RmlUi draws no text at all: a test's run, not a script missing its font.
	if (m_covered.empty())
		return;
	for (Rml::StringIteratorU8 it{text}; it; ++it)
	{
		const auto character = static_cast<char32_t>(*it);
		if (character < kFirstDrawnCharacter || m_covered.contains(character) ||
		    !m_uncovered.insert(character).second)
			continue;
		++m_problems;
		Core::Log(
		    Core::Severity::Warning, kUi,
		    "No font loaded has U+{:04X} '{}', which the '{}' text draws as a box: a game ships a face "
		    "for it under fonts/",
		    static_cast<std::uint32_t>(character), Rml::StringUtilities::ToUTF8(*it),
		    m_strings.Language());
	}
}


Rml::CompiledGeometryHandle RenderInterface::CompileGeometry(
    Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices)
{
	Geometry geometry;
	geometry.vertices.resize(vertices.size());
	std::memcpy(geometry.vertices.data(), vertices.data(), vertices.size() * sizeof(Rml::Vertex));
	geometry.indices.reserve(indices.size());
	for (const int index : indices)
		geometry.indices.push_back(static_cast<std::uint32_t>(index));
	const Rml::CompiledGeometryHandle handle = m_nextGeometry++;
	m_geometry.emplace(handle, std::move(geometry));
	return handle;
}


void RenderInterface::RenderGeometry(
    Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle texture)
{
	const auto found = m_geometry.find(geometry);
	if (found == m_geometry.end() || texture == kPendingTexture)
		return;
	m_overlay.Draw(
	    found->second.vertices, found->second.indices, {translation.x, translation.y},
	    static_cast<Render::OverlayTextureId>(texture));
}


void RenderInterface::ReleaseGeometry(Rml::CompiledGeometryHandle geometry)
{
	m_geometry.erase(geometry);
}


void RegisterImageLoader(Resource::ResourceManager &resources)
{
	resources.RegisterLoader(
	    Resource::Loader<DecodedImage>{
	        [](std::span<const std::byte> bytes, std::string_view path)
	        { return std::make_unique<DecodedImage>(DecodeForOverlay(bytes, path)); },
	        {},
	        {}});
}


RenderInterface::~RenderInterface()
{
	for (const auto &[source, image] : m_images)
		if (!image.failed)
			m_pResources->Release(image.handle);
}


Rml::TextureHandle RenderInterface::LoadTexture(Rml::Vector2i &dimensions, const Rml::String &source)
{
	try
	{
		if (!Vfs::FileSystem::IsValidPath(source))
			throw std::runtime_error("it is not a path in the asset tree");

		// RmlUi asks again once TakeArrived has named it: the texture is the overlay's from here on.
		if (const auto found = m_images.find(source); found != m_images.end())
		{
			const ImageLoad image = found->second;
			if (image.failed || m_pResources->StatusOf(image.handle) != Resource::Status::Ready)
				return kPendingTexture;
			const Rml::TextureHandle texture =
			    Add(dimensions, m_pResources->TryGet(image.handle)->texture);
			m_pResources->Release(image.handle);
			m_images.erase(found);
			return texture;
		}
		if (m_pResources && !m_drawing)
		{
			m_images.emplace(source, ImageLoad{m_pResources->Load<DecodedImage>(source)});
			return kPendingTexture;
		}
		const auto bytes = m_files.Read(source);
		if (!bytes)
			throw std::runtime_error("there is no such file");
		return Add(dimensions, DecodeForOverlay(*bytes, source));
	}
	catch (const std::exception &error)
	{
		Rml::Log::Message(
		    Rml::Log::LT_WARNING, "Image '%s' not loaded: %s", source.c_str(), error.what());
		return kPendingTexture;
	}
}


Rml::TextureHandle RenderInterface::Add(Rml::Vector2i &dimensions, Render::OverlayTexture texture)
{
	dimensions = {static_cast<int>(texture.width), static_cast<int>(texture.height)};
	return static_cast<Rml::TextureHandle>(m_overlay.AddTexture(std::move(texture)));
}


std::vector<std::string> RenderInterface::TakeArrived()
{
	std::vector<std::string> arrived;
	for (auto &[source, image] : m_images)
	{
		if (image.failed)
			continue;
		const Resource::Status status = m_pResources->StatusOf(image.handle);
		if (status == Resource::Status::Ready)
			arrived.push_back(source);
		else if (status == Resource::Status::Failed)
		{
			Rml::Log::Message(
			    Rml::Log::LT_WARNING, "Image '%s' not loaded: %s", source.c_str(),
			    std::string{m_pResources->ErrorOf(image.handle)}.c_str());
			m_pResources->Release(image.handle);
			image.failed = true;
		}
	}
	return arrived;
}


void RenderInterface::DropUnclaimed()
{
	std::erase_if(
	    m_images,
	    [this](const auto &entry)
	    {
		    const ImageLoad &image = entry.second;
		    if (image.failed || m_pResources->StatusOf(image.handle) != Resource::Status::Ready)
			    return false;
		    m_pResources->Release(image.handle);
		    return true;
	    });
}


Rml::TextureHandle RenderInterface::GenerateTexture(
    Rml::Span<const Rml::byte> source, Rml::Vector2i dimensions)
{
	Render::OverlayTexture texture{
	    static_cast<std::uint32_t>(dimensions.x), static_cast<std::uint32_t>(dimensions.y),
	    std::vector<std::byte>(source.size())};
	std::memcpy(texture.texels.data(), source.data(), source.size());
	return static_cast<Rml::TextureHandle>(m_overlay.AddTexture(std::move(texture)));
}


void RenderInterface::ReleaseTexture(Rml::TextureHandle texture)
{
	m_overlay.RemoveTexture(static_cast<Render::OverlayTextureId>(texture));
}


void RenderInterface::EnableScissorRegion(bool enable)
{
	m_scissorEnabled = enable;
	ApplyScissor();
}


void RenderInterface::SetScissorRegion(Rml::Rectanglei region)
{
	m_scissor = {region.Left(), region.Top(), region.Width(), region.Height()};
	ApplyScissor();
}


void RenderInterface::ApplyScissor()
{
	m_overlay.SetScissor(m_scissorEnabled ? std::optional{m_scissor} : std::nullopt);
}


void RenderInterface::SetTransform(const Rml::Matrix4f *transform)
{
	// Column-major, as GLM is (RMLUI_MATRIX_ROW_MAJOR is off).
	m_overlay.SetTransform(transform ? std::optional{glm::make_mat4(transform->data())} : std::nullopt);
}


void RenderInterface::EnableClipMask(bool enable)
{
	m_overlay.EnableClipMask(enable);
}


void RenderInterface::RenderToClipMask(
    Rml::ClipMaskOperation operation, Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation)
{
	const auto found = m_geometry.find(geometry);
	if (found == m_geometry.end())
		return;
	Render::OverlayMask mask = Render::OverlayMask::Set;
	switch (operation)
	{
		case Rml::ClipMaskOperation::Set: mask = Render::OverlayMask::Set; break;
		case Rml::ClipMaskOperation::SetInverse: mask = Render::OverlayMask::SetInverse; break;
		case Rml::ClipMaskOperation::Intersect: mask = Render::OverlayMask::Intersect; break;
	}
	m_overlay.DrawClipMask(
	    mask, found->second.vertices, found->second.indices, {translation.x, translation.y});
}
} // namespace Jettison::Ui::Detail
