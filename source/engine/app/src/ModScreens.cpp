#include "ModScreens.h"

#include <algorithm>
#include <format>
#include <stdexcept>
#include <utility>

#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/host/Package.h>
#include <jettison/input/Actions.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/script/ScriptHost.h>
#include <jettison/serialise/Archive.h>
#include <jettison/sim/Events.h>
#include <jettison/vfs/FileSystem.h>

#include "HudPanels.h"

namespace Jettison::App
{
namespace
{
constexpr Core::Category kModScreens{"mods"};
constexpr std::string_view kDocumentExtension = ".rml";
constexpr std::string_view kSignDocument = "ui/window-waits.rml";


Script::ScreenArgument ToArgument(const Ui::PressedValue &value)
{
	return {value.text, value.number};
}
} // namespace


std::vector<Script::ScreenArgument> PressedValues(std::span<const std::string> values)
{
	if (values.size() > Ui::kMaxPressedValues)
		throw std::invalid_argument{
		    std::format("a press has {} values at most", Ui::kMaxPressedValues)};
	std::vector<Script::ScreenArgument> arguments;
	for (const std::string &value : values)
		arguments.push_back({value, Core::ParseNumber<double>(value).value_or(0.0)});
	return arguments;
}


ModScreens::ModScreens(
    Ui::UiSystem &ui, const Vfs::FileSystem &files, Script::ScriptHost &scripts, HudPanels &panels)
    : m_ui{ui}, m_files{files}, m_scripts{scripts}, m_panels{panels},
      m_signModel{ui.CreateDataModel("window_waits")}
{
	m_signModel.Bind("left", &m_signAt.left);
	m_signModel.Bind("top", &m_signAt.top);
	m_scripts.ShowOn(this);
}


ModScreens::~ModScreens()
{
	m_scripts.ShowOn(nullptr);
}


void ModScreens::GivePlace(std::string_view name, Scene::ScreenHandle screen)
{
	if (name == kPanelPlace)
		throw std::invalid_argument{std::format("the place '{}' is the HUD's panels'", name)};
	m_places.insert_or_assign(std::string{name}, screen);

	// What was on the screen before is gone with it, or is the game's to keep.
	for (Defined &panel : m_defined)
		if (panel.definition.place == name && !m_ui.IsOpen(panel.handle))
		{
			panel.handle = {};
			panel.refused.clear();
		}
	OpenDefined();
}


std::optional<std::string_view> ModScreens::HolderOf(
    std::string_view place, std::string_view mount) const
{
	for (const auto &[script, owner] : m_owners)
		for (const Shown &shown : owner.shown)
			if (shown.place == place && owner.mount != mount && m_ui.IsOpen(shown.handle))
				return ModName(owner.mount);
	for (const Defined &panel : m_defined)
		if (panel.definition.place == place && panel.mount != mount && m_ui.IsOpen(panel.handle))
			return ModName(panel.mount);
	return std::nullopt;
}


void RegisterPanelTypes()
{
	static const bool registered = []
	{
		using Reflect::Attribute;
		Reflect::RegisterType<PanelDefinition>("App.PanelDefinition")
		    .Field<&PanelDefinition::document>("document", Attribute::Saved | Attribute::File)
		    .Field<&PanelDefinition::place>("place", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


ModScreens::Defined ModScreens::ReadPanel(std::size_t mount, const std::string &path) const
{
	Defined panel;
	panel.mount = m_files.Mounts()[mount].name;
	panel.path = path;
	try
	{
		panel.info = m_files.FindInMount(mount, path).value_or(Vfs::FileInfo{});
		const std::vector<std::byte> bytes =
		    m_files.ReadInMount(mount, path).value_or(std::vector<std::byte>{});
		panel.definition = Serialise::YamlArchive::Read<PanelDefinition>(
		    {reinterpret_cast<const char *>(bytes.data()), bytes.size()}, {kPanelVersion});
	}
	catch (const std::exception &error)
	{
		panel.refused = error.what();
	}
	return panel;
}


void ModScreens::ReadPanels()
{
	std::vector<Defined> before = std::exchange(m_defined, {});
	const std::vector<Vfs::Mount> &mounts = m_files.Mounts();
	for (std::size_t mount = 0; mount < mounts.size(); ++mount)
	{
		if (mounts[mount].hidden || !mounts[mount].name.starts_with(Host::kModMountPrefix))
			continue;
		std::vector<std::string> paths = m_files.EnumerateInMount(mount, kPanelDirectory);
		std::erase_if(paths, [](const std::string &path) { return !path.ends_with(".yaml"); });
		if (paths.size() > kMaxDefinedPanels)
			paths.resize(kMaxDefinedPanels);
		for (const std::string &path : paths)
		{
			const auto same = std::ranges::find_if(
			    before, [&](const Defined &each)
			    { return each.mount == mounts[mount].name && each.path == path; });
			if (same == before.end() || m_files.FindInMount(mount, path) != same->info)
			{
				m_defined.push_back(ReadPanel(mount, path));
				if (!m_defined.back().refused.empty())
					TellRefused(m_defined.back());
				continue;
			}

			// Its document mended, it is tried again: refused, or closed by the UI for what it made.
			const std::string &document = same->definition.document;
			if (!m_ui.IsOpen(same->handle) && same->document &&
			    m_files.FindInMount(mount, document).value_or(Vfs::FileInfo{}) != same->document)
			{
				same->handle = {};
				same->refused.clear();
			}
			m_defined.push_back(std::move(*same));
			before.erase(same);
		}
	}
	for (const Defined &gone : before)
		m_ui.Close(gone.handle);
	OpenDefined();
}


void ModScreens::TellRefused(const Defined &panel)
{
	Core::Log(
	    Core::Severity::Warning, kModScreens, "The mod '{}' has no panel by '{}': {}",
	    ModName(panel.mount), panel.path, panel.refused);
}


void ModScreens::OpenDefined()
{
	for (Defined &panel : m_defined)
	{
		const std::string &place = panel.definition.place;
		const auto given = m_places.find(place);
		const bool waits = !place.empty() && (given == m_places.end() || given->second.IsNull());
		if (!panel.handle.IsNull() || !panel.refused.empty() || waits)
			continue;
		try
		{
			OpenPanel(panel);
		}
		catch (const std::exception &error)
		{
			panel.refused = error.what();
			TellRefused(panel);
		}
	}
}


void ModScreens::OpenPanel(Defined &panel)
{
	const auto &[document, place] = panel.definition;
	const Mod &mod = ModOf(panel.mount);
	if (Vfs::FileSystem::IsValidPath(document))
		panel.document = m_files.FindInMount(mod.mount, document).value_or(Vfs::FileInfo{});
	CheckOwn(mod, document);
	if (place.empty())
	{
		panel.handle = m_ui.OpenPanel(mod.handle, document);
		m_panels.Add(panel.handle, mod.name);
		return;
	}
	if (const std::optional<std::string_view> holder = HolderOf(place, panel.mount))
		throw std::invalid_argument{std::format("'{}' has the place '{}'", *holder, place)};
	constexpr bool kTakesKeyboard = true;
	panel.handle =
	    m_ui.OpenDocument(mod.handle, document, !kTakesKeyboard, m_places.find(place)->second);
}


ModScreens::Mod &ModScreens::ModOf(std::string_view mount)
{
	if (const auto found = m_mods.find(mount); found != m_mods.end())
		return found->second;
	const std::vector<Vfs::Mount> &mounts = m_files.Mounts();
	const auto own = std::ranges::find(mounts, mount, &Vfs::Mount::name);
	if (own == mounts.end())
		throw std::invalid_argument{std::format("the shell has no mount '{}'", mount)};

	// The engine's and the game's, and neither another mod's nor the player's own, which can be
	// written.
	Mod mod;
	mod.name = ModName(mount);
	mod.mount = static_cast<std::size_t>(own - mounts.begin());
	Ui::ModFiles files{.name = mod.name, .mount = mod.mount, .beneath = {}};
	for (std::size_t index = 0; index < mounts.size(); ++index)
		if (!mounts[index].name.starts_with(Host::kModMountPrefix) && !mounts[index].writable)
			files.beneath.push_back(index);
	mod.handle = m_ui.AddMod(std::move(files));
	return m_mods.emplace(std::string{mount}, std::move(mod)).first->second;
}


ModScreens::Owner &ModScreens::OwnerOf(const Script::ScreenOwner &owner)
{
	const auto found = m_owners.find(owner.script);
	if (found != m_owners.end() && found->second.mount == owner.mount)
		return found->second;
	const Mod &mod = ModOf(owner.mount);
	Ui::ValueModel &values = m_ui.Values(mod.handle, owner.script);
	const Script::HostLimits &limits = m_scripts.Limits();
	values.SetLimits({.names = limits.values, .rows = limits.rows, .textBytes = limits.textBytes});
	values.Hear(
	    [this, script = std::string{owner.script}](Ui::PressedEvent event)
	    {
		    Script::ScreenPressed pressed{std::move(event.document), std::move(event.name), {}};
		    std::ranges::transform(event.arguments, std::back_inserter(pressed.arguments), ToArgument);
		    Wait(script, std::move(pressed), event.byPlayer);
	    },
	    [this, script = std::string{owner.script}](Ui::TypedEvent event)
	    {
		    constexpr bool kAsked = true;
		    Wait(
		        script,
		        Script::ScreenTyped{
		            std::move(event.name), event.row, std::move(event.text), event.number, event.flag},
		        kAsked);
	    });
	Owner made{.mount = std::string{owner.mount}, .pValues = &values, .shown = {}, .told = {}};
	return m_owners.insert_or_assign(std::string{owner.script}, std::move(made)).first->second;
}


void ModScreens::CheckOwn(const Mod &mod, std::string_view document) const
{
	if (!Vfs::FileSystem::IsValidPath(document) || !document.ends_with(kDocumentExtension))
		throw std::invalid_argument{std::format("'{}' is not the path of a document", document)};
	if (m_files.FindInMount(mod.mount, document))
		return;
	const std::optional<Vfs::FileInfo> found = m_files.Find(document);
	throw std::invalid_argument{std::format(
	    "'{}' is not a document of the mod '{}': {}", document, mod.name,
	    found ? std::format("it is of '{}'", ModName(m_files.Mounts()[found->mount].name))
	          : "there is no such file")};
}


void ModScreens::LetKeyboard(std::set<std::string, std::less<>> mounts)
{
	m_keyboard = std::move(mounts);
}


bool ModScreens::TakesKeyboard(std::string_view mount) const
{
	return m_asked || m_keyboard.contains(mount);
}


bool ModScreens::Open(
    const Script::ScreenOwner &owner, std::string_view document, std::string_view place)
{
	Owner &by = OwnerOf(owner);
	const Mod &mod = ModOf(owner.mount);
	CheckOwn(mod, document);
	const bool keyboard = TakesKeyboard(owner.mount);
	if (const auto open = std::ranges::find(by.shown, document, &Shown::path);
	    open != by.shown.end() && m_ui.IsOpen(open->handle))
	{
		if (keyboard && open->place.empty())
			m_ui.TakeKeyboard(open->handle);
		return true;
	}

	const auto without = [&](std::string why)
	{
		if (by.told.insert(why).second)
			Core::Log(
			    Core::Severity::Warning, kModScreens, "Script '{}' does not open '{}': {}",
			    owner.script, document, why);
		return false;
	};
	if (by.shown.size() >= m_scripts.Limits().documents)
		return without(std::format("it has {} open, the most it may", by.shown.size()));
	if (place == kPanelPlace)
	{
		const Ui::DocumentHandle panel = m_ui.OpenPanel(mod.handle, document);
		by.shown.push_back({std::string{document}, std::string{place}, panel});
		m_panels.Add(panel, mod.name);
		return true;
	}
	Scene::ScreenHandle screen;
	if (place.empty())
	{
		if (!m_asked && m_seconds < mod.closedUntil)
			return without("the player has just closed one of its mod's");
	}
	else
	{
		const auto given = m_places.find(place);
		if (given == m_places.end() || given->second.IsNull())
			return without(std::format("the game gives no place '{}'", place));
		if (const std::optional<std::string_view> holder = HolderOf(place, owner.mount))
			return without(std::format("'{}' has the place '{}'", *holder, place));
		screen = given->second;
	}
	by.shown.push_back(
	    {std::string{document}, std::string{place},
	     m_ui.OpenDocument(mod.handle, document, keyboard, screen)});
	return true;
}


void ModScreens::Close(const Script::ScreenOwner &owner, std::string_view document)
{
	Owner &by = OwnerOf(owner);
	const auto open = std::ranges::find(by.shown, document, &Shown::path);
	if (open == by.shown.end())
		return;
	m_ui.Close(open->handle);
	by.shown.erase(open);
}


void ModScreens::SetText(
    const Script::ScreenOwner &owner, std::string_view name, std::uint32_t row, std::string_view text)
{
	OwnerOf(owner).pValues->SetText(name, row, text);
}


void ModScreens::SetNumber(
    const Script::ScreenOwner &owner, std::string_view name, std::uint32_t row, double number)
{
	OwnerOf(owner).pValues->SetNumber(name, row, number);
}


void ModScreens::SetFlag(
    const Script::ScreenOwner &owner, std::string_view name, std::uint32_t row, bool flag)
{
	OwnerOf(owner).pValues->SetFlag(name, row, flag);
}


void ModScreens::SetRows(const Script::ScreenOwner &owner, std::string_view list, std::uint32_t count)
{
	OwnerOf(owner).pValues->SetRows(list, count);
}


std::string SharedName(std::string_view mod, std::string_view value)
{
	return Input::ModSegment(std::format("{}_{}", mod, value));
}


void ModScreens::Publish(
    const Script::ScreenOwner &owner, std::string_view name, const entt::meta_any &value)
{
	const std::string shared = SharedName(ModName(owner.mount), name);
	if (const auto other = m_shared.find(shared);
	    other != m_shared.end() && other->second != owner.script)
		throw std::invalid_argument{
		    std::format("'{}' is what the script '{}' publishes", shared, other->second)};
	m_ui.Share(shared, value);
	m_shared.insert_or_assign(shared, std::string{owner.script});
}


void ModScreens::Forget(std::string_view script)
{
	std::erase_if(
	    m_shared,
	    [&](const auto &each)
	    {
		    if (each.second != script)
			    return false;
		    m_ui.Unshare(each.first);
		    return true;
	    });

	// What waited for the instance that is gone is not the next one's.
	std::erase_if(m_waiting, [&](const Waiting &each) { return each.script == script; });
	const auto found = m_owners.find(script);
	if (found == m_owners.end())
		return;
	for (const Shown &shown : std::exchange(found->second.shown, {}))
		m_ui.Close(shown.handle);
	found->second.pValues->Clear();
	found->second.told.clear();
}


void ModScreens::Wait(std::string_view script, entt::meta_any event, bool asked)
{
	if (m_waiting.size() < kMaxWaitingEvents)
		m_waiting.push_back({std::string{script}, std::move(event), asked});
}


void ModScreens::Tell(const Waiting &waiting)
{
	const bool before = std::exchange(m_asked, waiting.asked);
	m_scripts.Tell(waiting.script, waiting.event.as_ref());
	m_asked = before;
}


void ModScreens::Dispatch(const Sim::SimEvent &event, bool asked)
{
	const bool before = std::exchange(m_asked, asked);
	m_scripts.Dispatch(event);
	m_asked = before;
}


void ModScreens::Deliver(double presentationSeconds)
{
	m_seconds = presentationSeconds;
	m_scripts.Advance(presentationSeconds);
	m_scripts.TellReady();

	// Gone with the screen it was on, or closed by the UI.
	constexpr bool kByPlayer = true;
	constexpr bool kAsked = true;
	for (auto &[script, owner] : m_owners)
		std::erase_if(
		    owner.shown,
		    [&](const Shown &shown)
		    {
			    if (m_ui.IsOpen(shown.handle))
				    return false;
			    Wait(script, Script::ScreenClosed{shown.path, !kByPlayer}, !kAsked);
			    return true;
		    });

	// What a script does as it hears one may make another wait, for the next frame.
	for (const Waiting &waiting : std::exchange(m_waiting, {}))
		Tell(waiting);
	ShowSign();
}


void ModScreens::ShowSign()
{
	const std::vector<Ui::DocumentHandle> documents = m_ui.ModDocuments();
	const std::optional<Ui::FrameBox> window =
	    documents.empty() || m_ui.ModHasKeyboard() ? std::nullopt : m_ui.Bounds(documents.front());
	if (!window)
	{
		m_ui.Hide(m_sign);
		return;
	}
	if (!m_ui.IsOpen(m_sign))
		m_sign = m_ui.LoadDocument(kSignDocument);
	if (m_signAt != *window)
	{
		m_signAt = *window;
		m_signModel.Changed("left");
		m_signModel.Changed("top");
	}
	if (!m_ui.IsShown(m_sign))
		m_ui.Show(m_sign);
}


bool ModScreens::CloseFront()
{
	const std::vector<Ui::DocumentHandle> documents = m_ui.ModDocuments();
	if (documents.empty())
		return false;
	m_ui.Close(documents.front());
	for (auto &[script, owner] : m_owners)
	{
		const auto open = std::ranges::find(owner.shown, documents.front(), &Shown::handle);
		if (open == owner.shown.end())
			continue;
		ModOf(owner.mount).closedUntil = m_seconds + kReopenSeconds;
		constexpr bool kByPlayer = true;
		constexpr bool kAsked = true;
		Wait(script, Script::ScreenClosed{open->path, kByPlayer}, !kAsked);
		owner.shown.erase(open);
		break;
	}
	return true;
}


void ModScreens::Press(
    std::string_view script, std::string_view name, std::span<const std::string> values)
{
	const std::vector<Script::ScriptStatus> loaded = m_scripts.Scripts();
	if (std::ranges::find(loaded, script, &Script::ScriptStatus::name) == loaded.end())
		throw std::invalid_argument{std::format("there is no script '{}'", script)};
	constexpr bool kAsked = true;
	Wait(script, Script::ScreenPressed{{}, std::string{name}, PressedValues(values)}, kAsked);
}


void ModScreens::Act(std::string_view script, Script::ActionPressed pressed)
{
	constexpr bool kAsked = true;
	Wait(script, std::move(pressed), kAsked);
}


std::vector<ModScreens::RefusedPanel> ModScreens::Refused(std::string_view mount) const
{
	std::vector<RefusedPanel> refused;
	for (const Defined &panel : m_defined)
		if (panel.mount == mount && !panel.refused.empty())
			refused.push_back({panel.path, panel.refused});
	return refused;
}


std::vector<Ui::RefusedRule> ModScreens::RefusedRules(std::string_view mount) const
{
	const auto mod = m_mods.find(mount);
	return mod != m_mods.end() ? m_ui.RefusedRules(mod->second.handle) : std::vector<Ui::RefusedRule>{};
}


std::vector<std::string> ModScreens::Describe() const
{
	std::vector<std::string> lines;
	const std::vector<Ui::DocumentHandle> over = m_ui.ModDocuments();
	const auto add = [&](const std::string &script, const Owner &owner, const Shown &shown)
	{
		const bool front = !over.empty() && over.front() == shown.handle;
		lines.push_back(
		    std::format(
		        "{}: {} of the mod {}, {}{}", script, shown.path, ModName(owner.mount),
		        shown.place.empty()          ? "over the game"
		        : shown.place == kPanelPlace ? "a panel of the HUD"
		                                     : std::format("in '{}'", shown.place),
		        !front                  ? ""
		        : m_ui.ModHasKeyboard() ? ", with the keyboard"
		                                : ", waiting for the keyboard"));
	};
	for (const Ui::DocumentHandle handle : over)
		for (const auto &[script, owner] : m_owners)
			for (const Shown &shown : owner.shown)
				if (shown.handle == handle)
					add(script, owner, shown);
	for (const auto &[script, owner] : m_owners)
		for (const Shown &shown : owner.shown)
			if (!shown.place.empty())
				add(script, owner, shown);
	for (const Defined &panel : m_defined)
		lines.push_back(
		    std::format(
		        "{}: {} of the mod {}, {}", panel.path, panel.definition.document, ModName(panel.mount),
		        !panel.refused.empty()           ? "refused: " + panel.refused
		        : !m_ui.IsOpen(panel.handle)     ? std::string{"not open"}
		        : panel.definition.place.empty() ? std::string{"a panel of the HUD"}
		                                         : std::format("in '{}'", panel.definition.place)));
	return lines;
}
} // namespace Jettison::App
