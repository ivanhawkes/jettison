#include "RmlInterfaces.h"

#include <RmlUi/Core/DecorationTypes.h>
#include <RmlUi/Core/Dictionary.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/Log.h>
#include <RmlUi/Core/StringUtilities.h>

#include <glm/gtc/type_ptr.hpp>
#include <glm/mat3x3.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jettison/core/Bytes.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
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

// Makes markup of a value as a document runs, and where RmlUi keeps the markup a data-for repeats.
constexpr const char *kMarkupAttribute = "data-rml";
constexpr const char *kRepeatedAttribute = "rmlui-inner-rml";

// RmlUi's templates are one table by name for every context, so one of a mod's would take the place of
// the game's of that name, in the game's documents.
constexpr std::string_view kTemplateTag = "template";

// An attribute RmlUi reads as a data binding's expression (data-if, data-attr-id), never as text.
constexpr std::string_view kDataAttributePrefix = "data-";

// RmlUi draws no character below the space, so none of them needs a face.
constexpr char32_t kFirstDrawnCharacter = U' ';

// What RmlUi is given for an image that failed, which draws nothing: not 0, which RmlUi takes as a
// failure for good and logs a second time, and never a texture of the interface's, which count up
// from 1.
constexpr Rml::TextureHandle kFailedTexture = std::numeric_limits<Rml::TextureHandle>::max();

// What an image's source begins with where it is a screen and not a file.
constexpr std::string_view kScreenSource = "screen:";


// The stylesheet as the mounts layer it (Vfs::FileSystem::ReadPatched): the topmost whole file,
// then each patch over it in mount order.
std::optional<std::vector<std::byte>> ReadStylesheet(
    const Vfs::FileSystem &files, const std::string &path)
{
	std::optional<Vfs::PatchedFile> found = files.ReadPatched(path);
	if (!found)
		return std::nullopt;
	std::vector<std::vector<std::byte>> texts;
	for (Vfs::PatchedLayer &layer : found->layers)
		texts.push_back(std::move(layer.bytes));
	return JoinStylesheets(texts);
}


// The image's top level, alpha premultiplied, as RmlUi draws it; a file holds it straight. Throws
// std::runtime_error naming the file for one stb_image cannot read.
Render::OverlayTexture DecodeForOverlay(std::span<const std::byte> bytes, std::string_view source)
{
	Render::TextureData decoded = Render::DecodeImageTopLevel(bytes, true, source);
	Render::OverlayTexture texture{decoded.width, decoded.height, std::move(decoded.bytes)};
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


// Whether the text has a template's tag as RmlUi would find it (XMLParseTools::FindTag): the word in
// any case, with spaces or a slash between it and the bracket.
bool HoldsTemplate(std::string_view text)
{
	const std::string lower = Core::ToLowerAscii(text);
	for (std::size_t at = lower.find(kTemplateTag); at != std::string::npos;
	     at = lower.find(kTemplateTag, at + 1))
	{
		const std::size_t before =
		    at == 0 ? std::string::npos : lower.find_last_not_of(" \t\r\n/", at - 1);
		if (before != std::string::npos && lower[before] == '<')
			return true;
	}
	return false;
}


// The Filter Effects spec's luminance weights (its saturate and hue-rotate), Rec. 709's rounded,
// which its grayscale also uses unrounded: one set serves all three here.
constexpr glm::vec3 kLuminance{0.213f, 0.715f, 0.072f};

// The Filter Effects spec's sepia tone, a row an output channel.
constexpr std::array<glm::vec3, 3> kSepia{
    glm::vec3{0.393f, 0.769f, 0.189f}, glm::vec3{0.349f, 0.686f, 0.168f},
    glm::vec3{0.272f, 0.534f, 0.131f}};

// The Filter Effects spec's hue-rotate: the matrix the sine of the angle scales, a row an output
// channel; the cosine scales the identity less the luminance.
constexpr std::array<glm::vec3, 3> kHueRotateSine{
    glm::vec3{-0.213f, -0.715f, 0.928f}, glm::vec3{0.143f, 0.140f, -0.283f},
    glm::vec3{-0.787f, 0.715f, 0.072f}};


// GLM's matrices are by column.
glm::mat3 FromRows(const std::array<glm::vec3, 3> &rows)
{
	return glm::transpose(glm::mat3{rows[0], rows[1], rows[2]});
}


// Every row the luminance weights: the colour's luminance in each channel.
glm::mat3 LuminanceMatrix()
{
	return FromRows({kLuminance, kLuminance, kLuminance});
}


// A colour matrix that adds offset, scaled by the alpha, to each colour channel.
glm::mat4 ColourMatrix(const glm::mat3 &colour, float offset = 0.0f)
{
	glm::mat4 matrix{colour};
	matrix[3] = {offset, offset, offset, 1.0f};
	return matrix;
}


// The colour matrix of a filter function by its name and amount, none for another name.
std::optional<glm::mat4> FilterMatrix(const Rml::String &name, float amount)
{
	const glm::mat3 identity{1.0f};
	if (name == "brightness")
		return ColourMatrix(identity * amount);
	if (name == "contrast")
		return ColourMatrix(identity * amount, 0.5f - 0.5f * amount);
	if (name == "invert")
	{
		const float inverted = std::clamp(amount, 0.0f, 1.0f);
		return ColourMatrix(identity * (1.0f - 2.0f * inverted), inverted);
	}
	if (name == "saturate")
		return ColourMatrix(LuminanceMatrix() + amount * (identity - LuminanceMatrix()));
	if (name == "grayscale")
		return ColourMatrix(LuminanceMatrix() + (1.0f - amount) * (identity - LuminanceMatrix()));
	if (name == "sepia")
		return ColourMatrix((1.0f - amount) * identity + amount * FromRows(kSepia));
	if (name == "hue-rotate")
		return ColourMatrix(
		    LuminanceMatrix() + std::cos(amount) * (identity - LuminanceMatrix()) +
		    std::sin(amount) * FromRows(kHueRotateSine));
	return std::nullopt;
}


std::array<std::uint8_t, 4> ToBytes(Rml::ColourbPremultiplied colour)
{
	return {colour.red, colour.green, colour.blue, colour.alpha};
}


static_assert(sizeof(Rml::Vertex) == sizeof(Render::OverlayVertex));
static_assert(offsetof(Rml::Vertex, colour) == offsetof(Render::OverlayVertex, color));
static_assert(offsetof(Rml::Vertex, tex_coord) == offsetof(Render::OverlayVertex, uv));
} // namespace


Rml::FileHandle FileInterface::Open(const Rml::String &path)
{
	std::optional<std::vector<std::byte>> bytes = Contents(path);
	if (!bytes)
	{
		m_missing.insert(path);
		return 0;
	}
	const Rml::FileHandle handle = m_next++;
	m_open.emplace(handle, std::make_unique<OpenFile>(OpenFile{std::move(*bytes), 0}));
	return handle;
}


const Reach *FileInterface::SetReach(const Reach *pReach)
{
	if (pReach != nullptr)
		m_reaches.insert(pReach);
	return std::exchange(m_pReach, pReach);
}


std::optional<Vfs::FileInfo> FileInterface::Stamp(const std::string &path) const
{
	for (const Reach *pReach : m_reaches)
		if (const std::optional<std::string_view> own = pReach->PathOf(path))
		{
			try
			{
				return pReach->Find(*own);
			}
			catch (const std::exception &)
			{
				// As Vfs::FileSystem::Stamp: a path that cannot be looked up is a change, and the read
				// that follows says why.
				return std::nullopt;
			}
		}
	return m_files.Stamp(path);
}


std::optional<std::vector<std::byte>> FileInterface::ContentsOf(
    const Reach &reach, const std::string &key)
{
	const auto refuse = [&](std::string_view why)
	{
		Core::Log(
		    Core::Severity::Error, kUi, "'{}' is refused to the mod '{}': {}", key, reach.Name(), why);
		return std::nullopt;
	};
	const std::optional<std::string_view> path = reach.PathOf(key);
	if (!path)
		return refuse("it is not one of its files");
	const bool sheet = path->ends_with(kStylesheetExtension);
	if (!sheet && !path->ends_with(kDocumentExtension))
		return refuse("a mod's document reads documents and stylesheets alone");
	Note(key);
	if (sheet)
		Note(reach.Key(Vfs::FileSystem::PatchPath(*path)));
	auto bytes = sheet ? reach.ReadStylesheet(*path) : reach.Read(*path);
	if (!bytes || !CheckDocument(*bytes, key))
		return std::nullopt;
	if (!Core::IsUtf8(Core::AsText(*bytes)))
		return refuse("it is not UTF-8");
	if (HoldsTemplate(Core::AsText(*bytes)))
		return refuse("it has a template, and every document shares those by name");
	return bytes;
}


std::optional<std::vector<std::byte>> FileInterface::Contents(const std::string &path)
{
	try
	{
		if (m_pReach != nullptr)
			return ContentsOf(*m_pReach, path);

		// RmlUi asks for a path a document wrote, which may not be one the VFS accepts; that is a file
		// it does not have, not a reason to stop.
		if (!Vfs::FileSystem::IsValidPath(path))
			return std::nullopt;
		Note(path);
		if (path.ends_with(kStylesheetExtension))
			Note(Vfs::FileSystem::PatchPath(path));
		auto bytes =
		    path.ends_with(kStylesheetExtension) ? ReadStylesheet(m_files, path) : m_files.Read(path);
		if (bytes && (path.ends_with(kDocumentExtension) || path.ends_with(kStylesheetExtension)) &&
		    !CheckDocument(*bytes, path))
			return std::nullopt;
		return bytes;
	}
	catch (const std::exception &error)
	{
		Core::Log(Core::Severity::Error, kUi, "Could not read '{}': {}", path, error.what());
		return std::nullopt;
	}
}


std::vector<std::string> FileInterface::TakeChanged()
{
	std::vector<std::string> changed;
	for (auto &[path, info] : m_opened)
	{
		std::optional<Vfs::FileInfo> now = Stamp(path);
		if (now == info)
			continue;
		info = now;
		changed.push_back(path);
	}
	return changed;
}


void FileInterface::Note(const std::string &path)
{
	m_opened.insert_or_assign(path, Stamp(path));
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
	if (m_pKept != nullptr)
	{
		m_pKept->push_back(message);
		return true;
	}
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


void SystemInterface::JoinPath(
    Rml::String &joined, const Rml::String &document, const Rml::String &path)
{
	if (m_pReach != nullptr)
		joined = m_pReach->Join(document, path);
	else
		Rml::SystemInterface::JoinPath(joined, document, path);
}


void AttributeTranslator::OnElementCreate(Rml::Element *element)
{
	if (Reach *pReach = m_system.ActiveReach())
	{
		pReach->CountElement();
		if (element->HasAttribute(kMarkupAttribute))
		{
			element->RemoveAttribute(kMarkupAttribute);
			Core::Log(
			    Core::Severity::Error, kUi, "{} is refused to the mod '{}': text is shown as it is",
			    kMarkupAttribute, pReach->Name());
		}
		if (DocumentDepth(element->GetAttribute<Rml::String>(kRepeatedAttribute, {})) >
		    kMaxDocumentDepth)
			element->SetAttribute(kRepeatedAttribute, Rml::String{});
	}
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
	if (found == m_geometry.end())
		return;
	Render::OverlayTextureId drawn = Render::kNoOverlayTexture;
	if (texture != 0)
	{
		const auto named = m_textures.find(texture);
		if (named == m_textures.end() || named->second == Render::kNoOverlayTexture)
			return;
		drawn = named->second;
	}
	m_overlay.Draw(
	    found->second.vertices, found->second.indices, {translation.x, translation.y}, drawn);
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


namespace
{
// An image's size from the head of its file, which the frame waits for, or from all of it when the
// head does not hold it, as a photo's may not behind its thumbnail. Throws std::runtime_error for no
// file and for no image.
Rml::Vector2i SizeOf(const Vfs::FileSystem &files, const std::string &source)
{
	constexpr std::uint64_t kHeadBytes = 65536;
	const auto size = [&source](std::span<const std::byte> bytes)
	{
		const auto [width, height] = Render::ImageSize(bytes, source);
		return Rml::Vector2i{static_cast<int>(width), static_cast<int>(height)};
	};
	const auto sizeOfWhole = [&]
	{
		const auto bytes = files.Read(source);
		if (!bytes)
			throw std::runtime_error("there is no such file");
		return size(*bytes);
	};
	const std::optional<Vfs::FileInfo> info = files.Find(source);
	if (!info || info->compressed || info->size <= kHeadBytes)
		return sizeOfWhole();
	const auto head = files.ReadRangeOf(*info, source, 0, kHeadBytes);
	if (!head)
		return sizeOfWhole();
	try
	{
		return size(*head);
	}
	catch (const std::runtime_error &)
	{
		return sizeOfWhole();
	}
}
} // namespace


Rml::TextureHandle RenderInterface::LoadNow(
    Rml::Vector2i &dimensions, const std::optional<std::vector<std::byte>> &bytes,
    const std::string &source)
{
	if (!bytes)
		throw std::runtime_error("there is no such file");
	Render::OverlayTexture texture = DecodeForOverlay(*bytes, source);
	dimensions = {static_cast<int>(texture.width), static_cast<int>(texture.height)};
	return Add(std::move(texture));
}


Rml::TextureHandle RenderInterface::LoadTexture(Rml::Vector2i &dimensions, const Rml::String &source)
{
	if (m_pReach == nullptr && source.starts_with(kScreenSource))
	{
		const std::string name = source.substr(kScreenSource.size());
		const NamedScreen &named = m_screens[name];
		dimensions = named.size;
		const Rml::TextureHandle texture = m_nextTexture++;
		m_textures.emplace(
		    texture, named.screen.IsNull() ? Render::kNoOverlayTexture
		                                   : m_overlay.AddTexture({.screen = named.screen}));
		m_screenTextures.emplace(texture, name);
		return texture;
	}
	try
	{
		std::string path = source;
		if (m_pReach != nullptr)
		{
			const std::optional<std::string_view> own = m_pReach->PathOf(source);
			if (!own)
				throw std::runtime_error(
				    std::format("it is not one of the files of the mod '{}'", m_pReach->Name()));
			path = *own;

			// The resource manager reads what is topmost of all the mounts, which may be another's.
			const std::optional<Vfs::FileInfo> found = m_pReach->Find(path);
			const std::optional<Vfs::FileInfo> topmost = m_files.Find(path);
			if (!found || !topmost || found->mount != topmost->mount)
				return LoadNow(dimensions, m_pReach->Read(path), source);
		}
		if (!Vfs::FileSystem::IsValidPath(path))
			throw std::runtime_error("it is not a path in the asset tree");
		if (!m_pResources)
			return LoadNow(dimensions, m_files.Read(path), source);

		dimensions = SizeOf(m_files, path);
		const Rml::TextureHandle texture = m_nextTexture++;
		m_textures.emplace(texture, Render::kNoOverlayTexture);
		m_images.emplace(texture, ImageLoad{{*m_pResources, path}, source, dimensions});
		return texture;
	}
	catch (const std::exception &error)
	{
		Rml::Log::Message(
		    Rml::Log::LT_WARNING, "Image '%s' not loaded: %s", source.c_str(), error.what());
		return kFailedTexture;
	}
}


void RenderInterface::NameScreen(
    const std::string &name, Scene::ScreenHandle screen, Rml::Vector2i size)
{
	NamedScreen &named = m_screens[name];
	const bool resized = named.size != size;
	named = {screen, size};
	for (const auto &[texture, shown] : m_screenTextures)
		if (shown == name)
		{
			Render::OverlayTextureId &drawn = m_textures.at(texture);
			m_overlay.RemoveTexture(drawn);
			drawn =
			    screen.IsNull() ? Render::kNoOverlayTexture : m_overlay.AddTexture({.screen = screen});
			if (resized)
				m_outdated.push_back(std::string{kScreenSource} + name);
		}
}


Rml::TextureHandle RenderInterface::Add(Render::OverlayTexture texture)
{
	const Rml::TextureHandle handle = m_nextTexture++;
	m_textures.emplace(handle, m_overlay.AddTexture(std::move(texture)));
	return handle;
}


bool RenderInterface::TakeArrived()
{
	const std::size_t arrived = std::erase_if(
	    m_images,
	    [this](const auto &entry)
	    {
		    const auto &[texture, image] = entry;
		    const Resource::Status status = m_pResources->StatusOf(image.handle.Handle());
		    if (status == Resource::Status::Ready)
		    {
			    const Render::OverlayTexture &decoded =
			        m_pResources->TryGet(image.handle.Handle())->texture;
			    if (image.dimensions ==
			        Rml::Vector2i{static_cast<int>(decoded.width), static_cast<int>(decoded.height)})
				    m_textures[texture] = m_overlay.AddTexture(decoded);
			    else
				    m_outdated.push_back(image.source);
		    }
		    else if (status == Resource::Status::Failed)
			    Rml::Log::Message(
			        Rml::Log::LT_WARNING, "Image '%s' not loaded: %s", image.source.c_str(),
			        std::string{m_pResources->ErrorOf(image.handle.Handle())}.c_str());
		    else
			    return false;
		    return true;
	    });
	return arrived != 0;
}


Rml::TextureHandle RenderInterface::GenerateTexture(
    Rml::Span<const Rml::byte> source, Rml::Vector2i dimensions)
{
	Render::OverlayTexture texture{
	    static_cast<std::uint32_t>(dimensions.x), static_cast<std::uint32_t>(dimensions.y),
	    std::vector<std::byte>(source.size())};
	std::memcpy(texture.texels.data(), source.data(), source.size());
	return Add(std::move(texture));
}


void RenderInterface::ReleaseTexture(Rml::TextureHandle texture)
{
	if (const auto found = m_textures.find(texture); found != m_textures.end())
	{
		m_overlay.RemoveTexture(found->second);
		m_textures.erase(found);
	}
	m_images.erase(texture);
	m_screenTextures.erase(texture);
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

Rml::LayerHandle RenderInterface::PushLayer()
{
	if (m_refusedLayers == 0)
		if (const std::optional<std::uint32_t> layer = m_overlay.PushLayer())
			return *layer;
	++m_refusedLayers;
	if (!std::exchange(m_refusalLogged, true))
		Rml::Log::Message(
		    Rml::Log::LT_ERROR, "A layer past the %u the UI holds at once is drawn in the one under it",
		    Render::kMaxOverlayLayers);
	return m_overlay.TopLayer();
}


void RenderInterface::PopLayer()
{
	if (m_refusedLayers > 0)
		--m_refusedLayers;
	else
		m_overlay.PopLayer();
}


void RenderInterface::CompositeLayers(
    Rml::LayerHandle source, Rml::LayerHandle destination, Rml::BlendMode blendMode,
    Rml::Span<const Rml::CompiledFilterHandle> filters)
{
	std::vector<Render::OverlayFilter> compiled;
	compiled.reserve(filters.size());
	for (const Rml::CompiledFilterHandle filter : filters)
		if (const auto found = m_filters.find(filter); found != m_filters.end())
			compiled.push_back(found->second);
	m_overlay.CompositeLayers(
	    static_cast<std::uint32_t>(source), static_cast<std::uint32_t>(destination),
	    blendMode == Rml::BlendMode::Replace, compiled);
}


Rml::TextureHandle RenderInterface::SaveLayerAsTexture()
{
	if (!m_scissorEnabled || m_scissor.width <= 0 || m_scissor.height <= 0)
	{
		Rml::Log::Message(
		    Rml::Log::LT_WARNING, "A layer saved as a texture with no scissor is not kept");
		return 0;
	}
	const Rml::TextureHandle handle = m_nextTexture++;
	m_textures.emplace(handle, m_overlay.SaveLayerAsTexture());
	return handle;
}


Rml::CompiledFilterHandle RenderInterface::SaveLayerAsMaskImage()
{
	m_overlay.SaveLayerAsMask();
	const Rml::CompiledFilterHandle handle = m_nextFilter++;
	m_filters.emplace(handle, Render::OverlayFilter{.kind = Render::OverlayFilterKind::MaskImage});
	return handle;
}


Rml::CompiledFilterHandle RenderInterface::CompileFilter(
    const Rml::String &name, const Rml::Dictionary &parameters)
{
	Render::OverlayFilter filter;
	if (name == "opacity")
		filter = {
		    .kind = Render::OverlayFilterKind::Opacity, .amount = Rml::Get(parameters, "value", 1.0f)};
	else if (name == "blur")
		filter = {
		    .kind = Render::OverlayFilterKind::Blur, .amount = Rml::Get(parameters, "sigma", 1.0f)};
	else if (name == "drop-shadow")
	{
		const auto offset = Rml::Get(parameters, "offset", Rml::Vector2f{0.0f});
		filter = {
		    .kind = Render::OverlayFilterKind::DropShadow,
		    .amount = Rml::Get(parameters, "sigma", 0.0f),
		    .offset = {offset.x, offset.y},
		    .color = ToBytes(Rml::Get(parameters, "color", Rml::Colourb{}).ToPremultiplied())};
	}
	else if (
	    const std::optional<glm::mat4> matrix = FilterMatrix(name, Rml::Get(parameters, "value", 1.0f)))
		filter = {.kind = Render::OverlayFilterKind::ColourMatrix, .matrix = *matrix};
	else
	{
		Rml::Log::Message(
		    Rml::Log::LT_WARNING, "The filter '%s' is not one the UI draws", name.c_str());
		return 0;
	}
	const Rml::CompiledFilterHandle handle = m_nextFilter++;
	m_filters.emplace(handle, filter);
	return handle;
}


void RenderInterface::ReleaseFilter(Rml::CompiledFilterHandle filter)
{
	m_filters.erase(filter);
}


Rml::CompiledShaderHandle RenderInterface::CompileShader(
    const Rml::String &name, const Rml::Dictionary &parameters)
{
	Render::OverlayGradient gradient;
	gradient.repeating = Rml::Get(parameters, "repeating", false);
	if (name == "linear-gradient")
	{
		const auto start = Rml::Get(parameters, "p0", Rml::Vector2f{0.0f});
		const auto end = Rml::Get(parameters, "p1", Rml::Vector2f{0.0f});
		gradient.shape = Render::OverlayGradientShape::Linear;
		gradient.point = {start.x, start.y};
		gradient.vector = {end.x - start.x, end.y - start.y};
	}
	else if (name == "radial-gradient")
	{
		const auto centre = Rml::Get(parameters, "center", Rml::Vector2f{0.0f});
		const auto radius = Rml::Get(parameters, "radius", Rml::Vector2f{1.0f});
		gradient.shape = Render::OverlayGradientShape::Radial;
		gradient.point = {centre.x, centre.y};
		gradient.vector = 1.0f / glm::vec2{radius.x, radius.y};
	}
	else if (name == "conic-gradient")
	{
		const auto centre = Rml::Get(parameters, "center", Rml::Vector2f{0.0f});
		gradient.shape = Render::OverlayGradientShape::Conic;
		gradient.point = {centre.x, centre.y};
		gradient.vector = {Rml::Get(parameters, "angle", 0.0f), 0.0f};
	}
	else
	{
		// A decorator's shader("value") arrives as "shader", named by its value.
		const Rml::String shown = name == "shader" ? Rml::Get(parameters, "value", name) : name;
		Rml::Log::Message(
		    Rml::Log::LT_WARNING, "The shader '%s' is not one the UI draws", shown.c_str());
		return 0;
	}
	if (const auto stops = parameters.find("color_stop_list");
	    stops != parameters.end() && stops->second.GetType() == Rml::Variant::COLORSTOPLIST)
		for (const Rml::ColorStop &stop : stops->second.GetReference<Rml::ColorStopList>())
			gradient.stops.push_back({stop.position.number, ToBytes(stop.color)});
	if (gradient.stops.empty())
		return 0;
	const Rml::CompiledShaderHandle handle = m_nextShader++;
	m_gradients.emplace(handle, std::move(gradient));
	return handle;
}


void RenderInterface::RenderShader(
    Rml::CompiledShaderHandle shader, Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
    Rml::TextureHandle /*texture*/)
{
	const auto gradient = m_gradients.find(shader);
	const auto found = m_geometry.find(geometry);
	if (gradient == m_gradients.end() || found == m_geometry.end())
		return;
	m_overlay.DrawGradient(
	    found->second.vertices, found->second.indices, {translation.x, translation.y},
	    gradient->second);
}


void RenderInterface::ReleaseShader(Rml::CompiledShaderHandle shader)
{
	m_gradients.erase(shader);
}
} // namespace Jettison::Ui::Detail
