#pragma once

#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/Plugin.h>
#include <RmlUi/Core/RenderInterface.h>
#include <RmlUi/Core/SystemInterface.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <jettison/render/Overlay.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/ui/StringTable.h>
#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

#include "Reach.h"

// What RmlUi is given to reach the engine: files through the VFS, time and messages through the
// engine's clock and log, and drawing into a Render::Overlay.
namespace Jettison::Ui::Detail
{
// Every file RmlUi opens (documents, stylesheets, templates, fonts, images) is read whole through the
// VFS when it is opened, so a mod's mount over the base shadows any of them. While a mod's documents
// are at work (SetReach) it opens that mod's documents and stylesheets alone.
class FileInterface final : public Rml::FileInterface
{
  public:
	explicit FileInterface(const Vfs::FileSystem &files) : m_files{files}
	{
	}

	Rml::FileHandle Open(const Rml::String &path) override;

	void Close(Rml::FileHandle file) override;

	size_t Read(void *buffer, size_t size, Rml::FileHandle file) override;

	bool Seek(Rml::FileHandle file, long offset, int origin) override;

	size_t Tell(Rml::FileHandle file) override;

	size_t Length(Rml::FileHandle file) override;

	// The paths whose file has changed, been added or gone, or been shadowed by another mount's since
	// RmlUi last opened them, each taken as seen, so it is reported once a change: what
	// UiSystem::ReloadChanged reads documents again on, as the resource manager reloads a file.
	std::vector<std::string> TakeChanged();

	// The paths RmlUi was given no file for since the last call, missing or refused: what a document
	// loaded between the two lacks, which RmlUi only logs of a stylesheet or a template.
	std::set<std::string> TakeMissing()
	{
		return std::exchange(m_missing, {});
	}

	// Whose files are opened from now on: a mod's, which stays known for TakeChanged, or null for the
	// engine's and the game's. Gives what it was.
	const Reach *SetReach(const Reach *pReach);

  private:
	struct OpenFile
	{
		std::vector<std::byte> bytes;
		std::size_t offset{0};
	};

	// The file's bytes as RmlUi is to have them, or none, logged, for one it cannot.
	std::optional<std::vector<std::byte>> Contents(const std::string &path);

	// The same of a mod's, by its key.
	std::optional<std::vector<std::byte>> ContentsOf(const Reach &reach, const std::string &key);

	// The info of the file a path or a mod's key names now, for telling that it has changed.
	std::optional<Vfs::FileInfo> Stamp(const std::string &path) const;

	OpenFile *Find(Rml::FileHandle file);

	void Note(const std::string &path);

	const Vfs::FileSystem &m_files;
	std::map<Rml::FileHandle, std::unique_ptr<OpenFile>> m_open;

	// What each path RmlUi has opened named when it was opened, nothing for a path no mount had, and
	// a stylesheet's patch beside it. Only the topmost file of a path is compared, as the resource
	// manager compares it, so a patch edited under another mount's patch of the same stylesheet is
	// seen once something above it changes.
	std::map<std::string, std::optional<Vfs::FileInfo>, std::less<>> m_opened;
	std::set<std::string> m_missing;
	const Reach *m_pReach{nullptr};
	std::set<const Reach *> m_reaches;
	Rml::FileHandle m_next{1};
};

// The UI's clock is the presentation time the frame gives it, its messages are the log's, and a
// document's text is translated by the string table as RmlUi reads it.
class SystemInterface final : public Rml::SystemInterface
{
  public:
	double GetElapsedTime() override
	{
		return m_time;
	}

	bool LogMessage(Rml::Log::Type type, const Rml::String &message) override;

	// What RmlUi logs is put there from now on, and is neither logged nor a problem, until it is given
	// what this returns: where it went before, null for the log.
	std::vector<std::string> *KeepLog(std::vector<std::string> *pKept)
	{
		return std::exchange(m_pKept, pKept);
	}

	void CountProblem()
	{
		++m_problems;
	}

	// A text field's Ctrl+C and Ctrl+V: the clipboard the UI was given, or RmlUi's own with none.
	void SetClipboardText(const Rml::String &text) override;

	void GetClipboardText(Rml::String &text) override;

	void SetClipboard(Clipboard clipboard)
	{
		m_clipboard = std::move(clipboard);
	}

	// A path a document or a stylesheet writes, as the file it means: a mod's as the mod's own.
	void JoinPath(Rml::String &joined, const Rml::String &document, const Rml::String &path) override;

	// Whose documents are at work, as FileInterface::SetReach.
	Reach *SetReach(Reach *pReach)
	{
		return std::exchange(m_pReach, pReach);
	}

	Reach *ActiveReach() const
	{
		return m_pReach;
	}

	// Every text RmlUi reads passes here, a data view's included, so a character no face loaded maps
	// is found here too: logged once a character, naming the language, and counted a problem.
	int TranslateString(Rml::String &translated, const Rml::String &input) override;

	// The characters a face loaded maps.
	void Cover(const std::vector<char32_t> &characters)
	{
		m_covered.insert(characters.begin(), characters.end());
	}

	StringTable &Strings()
	{
		return m_strings;
	}

	const StringTable &Strings() const
	{
		return m_strings;
	}

	void SetTime(double seconds)
	{
		m_time = seconds;
	}

	// The clock a game's waits end by (UiSystem::SetGameTime): the presentation's until it is set.
	double GameSeconds() const
	{
		return m_gameTime.value_or(m_time);
	}

	void SetGameTime(double seconds)
	{
		m_gameTime = seconds;
	}

	// RmlUi's warnings and errors, and the string table's.
	std::size_t Problems() const
	{
		return m_problems + m_strings.Problems();
	}

  private:
	void CheckCovered(const Rml::String &text);

	double m_time{0.0};
	std::optional<double> m_gameTime;
	std::size_t m_problems{0};
	std::vector<std::string> *m_pKept{nullptr};
	StringTable m_strings;
	Clipboard m_clipboard;
	Reach *m_pReach{nullptr};
	std::unordered_set<char32_t> m_covered;
	std::unordered_set<char32_t> m_uncovered;
};

// RmlUi hands a document's element text to the system interface, but not its attributes: this hands
// it each attribute holding a [[key]] as the element is made, a placeholder, a title or a value, so
// it reads in the language as element text does. A data-* attribute is an expression, not text, and
// is left as it is.
//
// Every element is made past here, so it is where a mod's are counted (Reach::CountElement) and lose
// what a mod's may not have: data-rml, which makes markup of a value while the game runs, past the
// checks of a document as it is read.
class AttributeTranslator final : public Rml::Plugin
{
  public:
	explicit AttributeTranslator(SystemInterface &system) : m_system{system}
	{
	}

	int GetEventClasses() override
	{
		return EVT_ELEMENT;
	}

	void OnElementCreate(Rml::Element *element) override;

  private:
	SystemInterface &m_system;
};

// A document's image as the I/O worker decodes it, ready for the overlay.
struct DecodedImage
{
	Render::OverlayTexture texture;
};

// The loader of DecodedImage, which reads and decodes an image on the I/O worker. Throws
// std::logic_error if the manager has it already.
void RegisterImageLoader(Resource::ResourceManager &resources);

// RmlUi's drawing, recorded into the overlay: geometry compiled once and kept here, appended to the
// overlay each time it is drawn; textures held by the overlay, which the renderer uploads; clip masks
// drawn into the overlay's stencil (Render::OverlayMask); layers, filters and gradients as the
// overlay's (Render::OverlayOperation, OverlayFilter, OverlayGradient), compiled here once.
class RenderInterface final : public Rml::RenderInterface
{
  public:
	// With no resource manager a document's images are decoded on the main thread as it lays out.
	RenderInterface(
	    Render::Overlay &overlay, const Vfs::FileSystem &files, Resource::ResourceManager *pResources)
	    : m_overlay{overlay}, m_files{files}, m_pResources{pResources}
	{
	}

	RenderInterface(const RenderInterface &) = delete;

	RenderInterface &operator=(const RenderInterface &) = delete;

	Rml::CompiledGeometryHandle CompileGeometry(
	    Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override;

	void RenderGeometry(
	    Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
	    Rml::TextureHandle texture) override;

	void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;

	// An image file by its path, PNG, JPEG or anything else stb_image reads. With a resource manager it
	// is decoded on the I/O worker: RmlUi is given its size, read from its header here, so an image,
	// a sprite and a decorator sharing it are laid out once, and a texture that draws nothing until
	// the texels arrive. One that fails is logged once and draws nothing.
	//
	// screen:<name> is the screen of that name (NameScreen), as large as it is then, and draws nothing
	// while there is none.
	//
	// For a mod's documents (SetReach) a source is a key of the mod's, and names no screen.
	Rml::TextureHandle LoadTexture(Rml::Vector2i &dimensions, const Rml::String &source) override;

	// Whose documents draw through this: a mod's, or null for the engine's and the game's.
	void SetReach(const Reach *pReach)
	{
		m_pReach = pReach;
	}

	// What screen:<name> shows from now on, and its size in pixels; null for nothing.
	void NameScreen(const std::string &name, Scene::ScreenHandle screen, Rml::Vector2i size);

	Rml::TextureHandle GenerateTexture(
	    Rml::Span<const Rml::byte> source, Rml::Vector2i dimensions) override;

	void ReleaseTexture(Rml::TextureHandle texture) override;

	void EnableScissorRegion(bool enable) override;

	void SetScissorRegion(Rml::Rectanglei region) override;

	void SetTransform(const Rml::Matrix4f *transform) override;

	void EnableClipMask(bool enable) override;

	void RenderToClipMask(
	    Rml::ClipMaskOperation operation, Rml::CompiledGeometryHandle geometry,
	    Rml::Vector2f translation) override;

	// Past Render::kMaxOverlayLayers a layer is refused, logged once, and its drawing goes on in the
	// top one, which its composite then filters in place.
	Rml::LayerHandle PushLayer() override;

	void CompositeLayers(
	    Rml::LayerHandle source, Rml::LayerHandle destination, Rml::BlendMode blendMode,
	    Rml::Span<const Rml::CompiledFilterHandle> filters) override;

	void PopLayer() override;

	Rml::TextureHandle SaveLayerAsTexture() override;

	Rml::CompiledFilterHandle SaveLayerAsMaskImage() override;

	// CSS's filter functions: opacity, blur, drop-shadow, brightness, contrast, invert, grayscale,
	// sepia, hue-rotate and saturate. Another is logged and compiles to nothing.
	Rml::CompiledFilterHandle CompileFilter(
	    const Rml::String &name, const Rml::Dictionary &parameters) override;

	void ReleaseFilter(Rml::CompiledFilterHandle filter) override;

	// The gradients, linear, radial and conic, each repeating or not. Another shader, such as a
	// decorator's own, is logged and compiles to nothing.
	Rml::CompiledShaderHandle CompileShader(
	    const Rml::String &name, const Rml::Dictionary &parameters) override;

	void RenderShader(
	    Rml::CompiledShaderHandle shader, Rml::CompiledGeometryHandle geometry,
	    Rml::Vector2f translation, Rml::TextureHandle texture) override;

	void ReleaseShader(Rml::CompiledShaderHandle shader) override;

	std::size_t GeometryCount() const
	{
		return m_geometry.size();
	}

	// The images the worker has decoded since the last call, each now drawn under the texture RmlUi
	// has for it. One that failed is logged here, once, and stays blank, and so does one whose file was
	// another size by the time the worker read it (TakeOutdated). Whether there were any.
	bool TakeArrived();

	// The images found to be another size than they were laid out at since the last call. RmlUi keeps
	// a sprite's coordinates with its document's geometry, so the documents are read again.
	std::vector<std::string> TakeOutdated()
	{
		return std::exchange(m_outdated, {});
	}

  private:
	struct Geometry
	{
		std::vector<Render::OverlayVertex> vertices;
		std::vector<std::uint32_t> indices;
	};

	struct ImageLoad
	{
		Resource::Held<DecodedImage> handle;
		std::string source;

		// The size RmlUi was given for it.
		Rml::Vector2i dimensions;
	};

	void ApplyScissor();

	Rml::TextureHandle Add(Render::OverlayTexture texture);

	// The image at once, on the main thread, from a file's bytes.
	Rml::TextureHandle LoadNow(
	    Rml::Vector2i &dimensions, const std::optional<std::vector<std::byte>> &bytes,
	    const std::string &source);

	Render::Overlay &m_overlay;
	const Reach *m_pReach{nullptr};
	const Vfs::FileSystem &m_files;
	Resource::ResourceManager *m_pResources;

	// What each texture RmlUi holds draws: an overlay texture, or none yet for an image still decoding.
	std::unordered_map<Rml::TextureHandle, Render::OverlayTextureId> m_textures;
	Rml::TextureHandle m_nextTexture{1};

	// The images the worker is decoding, by the texture RmlUi has for each.
	std::map<Rml::TextureHandle, ImageLoad> m_images;
	std::vector<std::string> m_outdated;

	// The screens by name, and each texture that shows one, by its name.
	struct NamedScreen
	{
		Scene::ScreenHandle screen;
		Rml::Vector2i size{1, 1};
	};
	std::map<std::string, NamedScreen> m_screens;
	std::map<Rml::TextureHandle, std::string> m_screenTextures;
	std::unordered_map<Rml::CompiledGeometryHandle, Geometry> m_geometry;
	Rml::CompiledGeometryHandle m_nextGeometry{1};
	std::unordered_map<Rml::CompiledFilterHandle, Render::OverlayFilter> m_filters;
	Rml::CompiledFilterHandle m_nextFilter{1};
	std::unordered_map<Rml::CompiledShaderHandle, Render::OverlayGradient> m_gradients;
	Rml::CompiledShaderHandle m_nextShader{1};

	// The layers pushed past the overlay's limit and not yet popped.
	std::uint32_t m_refusedLayers{0};
	bool m_refusalLogged{false};
	bool m_scissorEnabled{false};
	Render::OverlayRect m_scissor;
};
} // namespace Jettison::Ui::Detail
