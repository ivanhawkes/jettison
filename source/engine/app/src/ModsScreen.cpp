#include "ModsScreen.h"

#include <algorithm>
#include <exception>
#include <format>
#include <iterator>
#include <utility>

#include <jettison/core/Text.h>
#include <jettison/input/Actions.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/ui/StringTable.h>

namespace Jettison::App
{
namespace
{
// A document read again has its rows one update later, and lays them out in the next.
constexpr int kKeysFrames = 4;


bool IsOfMods(ModWhy why)
{
	return why >= ModWhy::NeedsAbsent && why <= ModWhy::NeedsEachOther;
}


bool Waits(const ModStatus &mod)
{
	return mod.why && (mod.why->why == ModWhy::LoadsNextStart || mod.why->why == ModWhy::GoesNextStart);
}


// Of screens alone, by what it asks for.
bool IsText(const std::vector<std::string> &asks)
{
	return !asks.empty() &&
	       std::ranges::all_of(
	           asks, [](const std::string &ask) { return ask == "panel" || ask == "looks"; });
}
} // namespace


void RegisterModsScreenTypes()
{
	static const bool registered = []
	{
		Reflect::RegisterType<ModRow>("Shell.ModRow")
		    .Field<&ModRow::mod>("mod")
		    .Field<&ModRow::name>("name")
		    .Field<&ModRow::state>("state")
		    .Field<&ModRow::tone>("tone")
		    .Field<&ModRow::enabled>("enabled")
		    .Field<&ModRow::chosen>("chosen");
		Reflect::RegisterType<ModKey>("Shell.ModKey")
		    .Field<&ModKey::name>("name")
		    .Field<&ModKey::action>("action");
		Reflect::RegisterType<ModAreaRow>("Shell.ModAreaRow")
		    .Field<&ModAreaRow::area>("area")
		    .Field<&ModAreaRow::name>("name")
		    .Field<&ModAreaRow::allow>("allow")
		    .Field<&ModAreaRow::mayLook>("mayLook")
		    .Field<&ModAreaRow::mayAct>("mayAct");
		Reflect::RegisterType<ModDetail>("Shell.ModDetail")
		    .Field<&ModDetail::name>("name")
		    .Field<&ModDetail::byline>("byline")
		    .Field<&ModDetail::about>("about")
		    .Field<&ModDetail::why>("why")
		    .Field<&ModDetail::failed>("failed")
		    .Field<&ModDetail::asked>("asked")
		    .Field<&ModDetail::live>("live")
		    .Field<&ModDetail::text>("text")
		    .Field<&ModDetail::needy>("needy")
		    .Field<&ModDetail::broke>("broke")
		    .Field<&ModDetail::windows>("windows")
		    .Field<&ModDetail::keyboard>("keyboard")
		    .Field<&ModDetail::areas>("areas")
		    .Field<&ModDetail::lacks>("lacks")
		    .Field<&ModDetail::asks>("asks")
		    .Field<&ModDetail::through>("through")
		    .Field<&ModDetail::news>("news")
		    .Field<&ModDetail::required>("required")
		    .Field<&ModDetail::keys>("keys");
		Reflect::RegisterType<ModQuestion>("Shell.ModQuestion")
		    .Field<&ModQuestion::asked>("asked")
		    .Field<&ModQuestion::title>("title")
		    .Field<&ModQuestion::lines>("lines")
		    .Field<&ModQuestion::yes>("yes");
		Reflect::RegisterType<ModsView>("Shell.ModsView")
		    .Field<&ModsView::rows>("rows")
		    .Field<&ModsView::detail>("detail")
		    .Field<&ModsView::question>("question")
		    .Field<&ModsView::message>("message")
		    .Field<&ModsView::done>("done")
		    .Field<&ModsView::server>("server")
		    .Field<&ModsView::none>("none")
		    .Field<&ModsView::hasBack>("hasBack")
		    .Field<&ModsView::orderWaits>("orderWaits");
		return true;
	}();
	(void)registered;
}


ModsScreen::ModsScreen(
    Ui::UiSystem &ui, Mods &mods, const Vfs::FileSystem &files, const Input::InputSystem &input,
    ModWays ways)
    : m_ui{ui}, m_mods{mods}, m_files{files}, m_input{input}, m_ways{std::move(ways)},
      m_model{ui.CreateDataModel("mods")}
{
	m_model.Bind("screen", &m_view);

	// Nothing is done inside an event of the document's, which a deed may have read again.
	const auto bind = [this](std::string_view event, auto handler)
	{
		m_model.BindEvent(
		    event, [this, handler](const Rml::VariantList &arguments)
		    { m_waiting.push_back([handler, arguments] { handler(arguments); }); });
	};
	const auto named = [](const Rml::VariantList &arguments)
	{ return arguments.empty() ? std::string{} : arguments[0].Get<std::string>(); };
	bind("choose", [this, named](const Rml::VariantList &arguments) { Choose(named(arguments)); });
	bind(
	    "turn",
	    [this, named](const Rml::VariantList &arguments)
	    {
		    const std::string mod = named(arguments);
		    const auto &list = m_mods.List().mods;
		    const auto entry = std::ranges::find(list, mod, &ModEntry::mod);
		    if (entry != list.end())
			    Do(entry->enabled ? ModDeed::Off : ModDeed::On, mod);
	    });
	bind(
	    "move",
	    [this](const Rml::VariantList &arguments)
	    {
		    Do(!arguments.empty() && arguments[0].Get<int>() < 0 ? ModDeed::Earlier : ModDeed::Later,
		       m_chosen);
	    });
	bind("leave_off", [this](const Rml::VariantList &) { Do(ModDeed::Off, m_chosen); });
	bind("put_right", [this](const Rml::VariantList &) { Do(ModDeed::On, m_chosen); });
	bind(
	    "allow",
	    [this](const Rml::VariantList &arguments)
	    {
		    constexpr std::size_t kAreaAndLevel = 2;
		    if (arguments.size() != kAreaAndLevel)
			    return;
		    const auto area = arguments[0].Get<std::string>();
		    const auto level = std::ranges::find(kAllowanceNames, arguments[1].Get<std::string>());
		    if (level == kAllowanceNames.end())
			    return;
		    const auto allow = static_cast<Allowance>(level - kAllowanceNames.begin());
		    const auto game = std::ranges::find(m_ways.areas, area, &Area::name);
		    if (game == m_ways.areas.end() || allow > game->modsMost)
			    return;
		    Set([&](Mods &list) { list.Allow(m_chosen, area, allow); });
	    });
	bind(
	    "seen",
	    [this](const Rml::VariantList &)
	    {
		    Set([this](Mods &list) { list.SeeAsks(m_chosen); });
		    GiveKeys({});
	    });
	bind(
	    "keyboard", [this](const Rml::VariantList &)
	    { Set([this](Mods &list) { list.LetKeyboard(m_chosen, !m_view.detail.keyboard); }); });
	bind("all_off", [this](const Rml::VariantList &) { Do(ModDeed::AllOff, {}); });
	bind("all_back", [this](const Rml::VariantList &) { Do(ModDeed::AllBack, {}); });
	bind("copy", [this](const Rml::VariantList &) { Copy(m_chosen); });
	bind("paste", [this](const Rml::VariantList &) { Paste(m_ui.ClipboardText()); });
	bind("find", [this, named](const Rml::VariantList &arguments) { m_find = named(arguments); });
	bind("close", [this](const Rml::VariantList &) { Show(false); });
	bind(
	    "yes",
	    [this](const Rml::VariantList &)
	    {
		    std::optional<Question> question = std::exchange(m_question, std::nullopt);
		    if (!question)
			    return;
		    if (question->setup)
		    {
			    PutIn(*std::move(question->setup));
			    return;
		    }
		    if (question->saved.empty())
			    Carry(question->deed, question->mod, question->plan);

		    // Each planned on what the one before it made of the list.
		    for (const std::string &mod : question->saved)
			    Carry(ModDeed::On, mod, m_mods.Plan(ModDeed::On, mod));
	    });
	bind(
	    "no",
	    [this](const Rml::VariantList &)
	    {
		    if (m_question)
			    Back();
	    });
	m_document = m_ui.LoadDocument(kModsDocument);
}


void ModsScreen::Show(bool shown)
{
	m_shown = shown;
	m_question.reset();
	ClearWords();
	if (!shown)
	{
		m_ui.Hide(m_document);
		return;
	}
	if (const std::vector<std::string> doubted = m_mods.Doubted(); !doubted.empty())
		m_chosen = doubted.front();
	Fill();
	m_ui.Show(m_document);
	GiveKeys({});
}


void ModsScreen::OfferSave(std::span<const Sim::ModVersion> mods)
{
	Question question;
	std::vector<std::string> needed;
	std::vector<std::string> absent;
	const std::vector<ModStatus> all = m_ways.describe();
	for (const Sim::ModVersion &saved : mods)
	{
		const auto mod = std::ranges::find(all, saved.mod, &ModStatus::mod);
		if (mod == all.end() || m_mods.Find(saved.mod) == nullptr)
		{
			absent.push_back(saved.mod);
			continue;
		}
		if (mod->loaded || Waits(*mod))
			continue;
		const ModPlan plan = m_mods.Plan(ModDeed::On, saved.mod);
		if (plan.refused)
		{
			question.lines.push_back(
			    std::format("{}: {}", Named(plan.refused->mod), Words(plan.refused->reason)));
			continue;
		}
		if (!m_offered.insert(saved.mod).second)
			continue;
		question.saved.push_back(saved.mod);
		for (const std::string &name : plan.others)
			if (std::ranges::find(needed, name) == needed.end())
				needed.push_back(name);
		if (std::ranges::find(needed, saved.mod) == needed.end())
			needed.push_back(saved.mod);
	}
	if (question.saved.empty())
		return;
	question.lines.insert(question.lines.begin(), Text("mods.screen.ask.here", NamesOf(needed)));
	if (!absent.empty())
		question.lines.push_back(Text("mods.screen.ask.absent", NamesOf(absent)));
	Show(true);
	m_question = std::move(question);
	GiveKeys("yes");
}


void ModsScreen::SetServerMods(std::optional<std::vector<std::string>> mods)
{
	m_server = std::move(mods);
}


void ModsScreen::Back()
{
	if (!m_question)
		return Show(false);
	m_question.reset();
	GiveKeys({});
}


void ModsScreen::GiveKeys(std::string element)
{
	m_keysTo = std::move(element);
	m_keysFrames = kKeysFrames;
}


void ModsScreen::Choose(std::string mod)
{
	// A question is of what was chosen as it was asked, and so is what was said.
	if (mod != m_chosen)
	{
		m_question.reset();
		ClearWords();
	}
	m_chosen = std::move(mod);
}


void ModsScreen::Do(ModDeed deed, std::string_view mod)
{
	m_question.reset();
	ClearWords();
	const auto found = std::ranges::find(m_mods.List().mods, mod, &ModEntry::mod);
	if (deed != ModDeed::AllOff && deed != ModDeed::AllBack && found == m_mods.List().mods.end())
		return;
	ModPlan plan = m_mods.Plan(deed, mod);
	if (plan.refused)
	{
		m_message = std::format("{}: {}", Named(plan.refused->mod), Words(plan.refused->reason));
		return;
	}
	const bool asks =
	    (deed == ModDeed::On || deed == ModDeed::Off) && (!plan.others.empty() || !plan.moved.empty());
	if (!asks)
	{
		Carry(deed, std::string{mod}, plan);
		return;
	}
	m_question = Question{deed, std::string{mod}, std::move(plan)};
	GiveKeys("yes");
}


void ModsScreen::Carry(ModDeed deed, const std::string &mod, const ModPlan &plan)
{
	try
	{
		m_mods.Carry(deed, mod, plan);
		m_ways.apply();
	}
	catch (const std::exception &problem)
	{
		m_message = Text("mods.screen.unchanged", problem.what());
	}

	// The documents may have been read again, and the focus with them.
	if (deed == ModDeed::Earlier)
		GiveKeys("earlier");
	else if (deed == ModDeed::Later)
		GiveKeys("later");
	else
		GiveKeys({});
}


void ModsScreen::Set(const std::function<void(Mods &mods)> &set)
{
	ClearWords();
	try
	{
		set(m_mods);
		m_ways.apply();
	}
	catch (const std::exception &problem)
	{
		m_message = Text("mods.screen.unchanged", problem.what());
	}
}


void ModsScreen::ClearWords()
{
	m_message.clear();
	m_done.clear();
}


std::string ModsScreen::Copy(std::string_view mod)
{
	ClearWords();
	GiveKeys({});
	try
	{
		const FoundMod *pMod = m_mods.Find(mod);
		if (pMod == nullptr)
			throw std::invalid_argument{std::format("there is no mod '{}'", mod)};
		m_ui.SetClipboardText(WriteSetup(m_mods, *pMod));
		return m_done = Text("mods.screen.copied", Named(mod));
	}
	catch (const SetupError &problem)
	{
		return m_message = Text(problem);
	}
	catch (const std::exception &problem)
	{
		return m_message = Text("mods.screen.unchanged", problem.what());
	}
}


std::string ModsScreen::Paste(std::string_view text)
{
	ClearWords();
	m_question.reset();
	GiveKeys({});
	try
	{
		Question question;
		question.setup = ReadSetup(m_mods, m_files, text);
		const FoundMod &found = question.setup->found;
		if (found.problem)
			return m_message = std::format("{}: {}", CutName(found.mod), Words(*found.problem));
		m_question = std::move(question);
		GiveKeys("yes");
		ModQuestion asked;
		FillSetup(*m_question->setup, asked);
		return std::format("{} {}", asked.title, Core::Join(asked.lines, " "));
	}
	catch (const SetupError &problem)
	{
		return m_message = Text(problem);
	}
	catch (const std::exception &problem)
	{
		return m_message = Text("mods.screen.unchanged", problem.what());
	}
}


void ModsScreen::PutIn(Setup setup)
{
	GiveKeys({});
	const std::string mod = setup.found.mod;
	try
	{
		m_mods.PutIn(std::move(setup.found), setup.pack);
		m_ways.apply();
		m_chosen = mod;
		m_find.clear();
		m_done = Text("mods.screen.setup.put", Named(mod));
	}
	catch (const std::exception &problem)
	{
		m_message = Text("mods.screen.unchanged", problem.what());
	}
}


void ModsScreen::FillSetup(const Setup &setup, ModQuestion &question) const
{
	constexpr std::uintmax_t kKilobyte = 1000;
	const Host::PackageDescription &own = setup.found.description;
	question.asked = true;
	question.title = Text(
	    "mods.screen.setup.ask", CutName(own.name.empty() ? std::string_view{setup.named} : own.name));
	if (!own.author.empty())
		question.lines.push_back(Text("mods.screen.by", CutName(own.author)));
	if (!own.about.empty())
		question.lines.push_back(CutAbout(own.about));
	for (const std::string &ask : AsksWorded(setup.found.asks, m_ui.Strings()))
		question.lines.push_back(Text("mods.screen.setup.does", ask));
	for (const std::string &required : own.required)
		question.lines.push_back(std::format("{}: {}", Text("mods.screen.needs"), Named(required)));
	question.lines.push_back(m_ui.Strings().FormatArguments(
	    "mods.screen.setup.holds",
	    std::vector{
	        std::to_string(setup.files), std::to_string((setup.bytes + kKilobyte - 1) / kKilobyte)}));
	if (setup.found.mod != setup.named)
		question.lines.push_back(Text("mods.screen.setup.called", setup.found.mod));
	question.lines.push_back(Text("mods.screen.setup.start"));
	question.yes = Text("mods.screen.setup.yes");
}


void ModsScreen::Update()
{
	if (!m_shown)
	{
		m_waiting.clear();
		return;
	}
	while (!m_waiting.empty() && m_shown)
	{
		const std::function<void()> next = std::move(m_waiting.front());
		m_waiting.pop_front();
		next();
	}
	if (!m_shown)
		return;
	Fill();
	if (m_keysFrames == 0 && !m_ui.HasFocus(m_document))
		GiveKeys({});
	if (m_keysFrames == 0)
		return;
	std::string element = m_keysTo;
	if (element.empty())
	{
		const auto chosen = std::ranges::find(m_view.rows, true, &ModRow::chosen);
		element =
		    chosen == m_view.rows.end() ? "close" : std::format("on-{}", chosen - m_view.rows.begin());
	}
	if (--m_keysFrames < kKeysFrames - 1)
		m_ui.Focus(m_document, element);
}


std::string ModsScreen::Text(std::string_view key) const
{
	return std::string{m_ui.Strings().Text(key)};
}


std::string ModsScreen::Text(std::string_view key, const std::string &name) const
{
	return m_ui.Strings().FormatArguments(key, std::vector{name});
}


std::string ModsScreen::Text(const SetupError &problem) const
{
	return Text("mods.screen.setup." + problem.Key(), CutName(problem.Name()));
}


std::string ModsScreen::Named(std::string_view mod) const
{
	const FoundMod *pMod = m_mods.Find(mod);
	return pMod != nullptr && !pMod->description.name.empty() ? CutName(pMod->description.name)
	                                                          : CutName(mod);
}


std::string ModsScreen::NamesOf(const std::vector<std::string> &mods) const
{
	std::vector<std::string> names;
	std::ranges::transform(
	    mods, std::back_inserter(names), [this](const std::string &mod) { return Named(mod); });
	return Core::Join(names, ", ");
}


std::string ModsScreen::Words(const ModReason &reason) const
{
	ModReason named = reason;
	if (IsOfMods(reason.why))
		for (std::string &name : named.names)
			name = Named(name);
	return Worded(named, m_ui.Strings());
}


void ModsScreen::FillDetail(const ModStatus &mod, ModDetail &detail) const
{
	detail.name = mod.name;
	detail.byline = mod.mod;
	if (!mod.release.empty())
		detail.byline += " " + mod.release;
	if (!mod.author.empty())
		detail.byline += ", " + Text("mods.screen.by", mod.author);
	detail.about = mod.about;
	detail.live = mod.live;
	detail.text = m_mods.Find(mod.mod) != nullptr && IsText(mod.asks);
	detail.asked = m_server && std::ranges::find(*m_server, mod.mod) != m_server->end();
	if (mod.why && mod.why->why != ModWhy::Off)
	{
		detail.why = Words(*mod.why);
		detail.failed = !Waits(mod);
		detail.needy = mod.why->why == ModWhy::NeedsOff || mod.why->why == ModWhy::NeedsAfter;
		detail.broke = mod.why->why == ModWhy::BrokeStart;
	}
	detail.windows = std::ranges::find(mod.asks, Script::kScreenCapability) != mod.asks.end();
	detail.keyboard = mod.keyboard;
	for (const AreaAllowance &area : mod.areas)
	{
		const std::optional<std::string_view> name = m_ui.Strings().Find("areas.name." + area.area);
		const auto game = std::ranges::find(m_ways.areas, area.area, &Area::name);
		const Allowance most = game != m_ways.areas.end() ? game->modsMost : Allowance::Act;
		detail.areas.push_back(
		    {area.area, std::string{name.value_or(area.area)},
		     std::string{kAllowanceNames.at(static_cast<std::size_t>(area.allow))},
		     most >= Allowance::Look, most >= Allowance::Act});
	}
	std::ranges::transform(
	    mod.lacks, std::back_inserter(detail.lacks),
	    [this](const ModReason &reason) { return Words(reason); });
	detail.asks = AsksWorded(mod.asks, m_ui.Strings());
	for (const ModThrough &each : mod.through)
		detail.through.push_back(m_ui.Strings().FormatArguments(
		    "mods.screen.through",
		    std::vector{Named(each.mod), Core::Join(AsksWorded(each.asks, m_ui.Strings()), "; ")}));
	detail.news = AsksWorded(mod.news, m_ui.Strings());
	std::ranges::transform(
	    mod.required, std::back_inserter(detail.required),
	    [this](const std::string &required) { return Named(required); });
	const std::string own = Input::ModSegment(mod.mod) + ".";
	if (mod.loaded)
		for (const Input::NamedAction &action : m_input.ActionsOf(Input::kModContext))
			if (action.name.starts_with(own))
				detail.keys.push_back(
				    {action.name.substr(own.size()),
				     std::format("{}.{}", Input::kModContext, action.name)});
}


void ModsScreen::Fill()
{
	const std::vector<ModStatus> all = m_ways.describe();
	ModsView view;
	view.none = all.empty();
	view.message = m_message;
	view.done = m_done;
	view.hasBack = m_mods.HasBack();
	view.orderWaits = OrderWaits(m_mods, m_files);
	if (m_server)
		view.server = m_server->empty() ? Text("mods.screen.server.asks_none")
		                                : Text("mods.screen.server.asks", NamesOf(*m_server));

	std::vector<const ModStatus *> found;
	for (const ModStatus &mod : all)
		if (Core::ContainsIgnoringCase(mod.name, m_find) ||
		    Core::ContainsIgnoringCase(mod.mod, m_find) ||
		    Core::ContainsIgnoringCase(mod.author, m_find))
			found.push_back(&mod);
	if (!found.empty() &&
	    std::ranges::none_of(found, [this](const ModStatus *pMod) { return pMod->mod == m_chosen; }))
		m_chosen = found.front()->mod;
	for (const ModStatus *pMod : found)
	{
		ModRow &row = view.rows.emplace_back();
		row.mod = pMod->mod;
		row.name = pMod->name;
		row.enabled = pMod->enabled;
		row.chosen = pMod->mod == m_chosen;
		const auto state = [&](std::string_view key, std::string_view tone)
		{
			row.state = Text(std::format("mods.screen.state.{}", key));
			row.tone = tone;
		};
		if (Waits(*pMod))
			state("waits", "warning");
		else if (pMod->loaded)
			!pMod->news.empty()   ? state("news", "warning")
			: pMod->lacks.empty() ? state("loaded", "")
			                      : state("part", "warning");
		else if (pMod->why && pMod->why->why == ModWhy::Off)
			state("off", "faint");
		else
			state("failed", "danger");
		if (row.chosen)
			FillDetail(*pMod, view.detail);
	}
	if (m_question && m_question->setup)
		FillSetup(*m_question->setup, view.question);
	else if (m_question)
	{
		const bool on = m_question->deed == ModDeed::On;
		const ModPlan &plan = m_question->plan;
		view.question.asked = true;
		view.question.title =
		    Text(on ? "mods.screen.ask.on" : "mods.screen.ask.off", Named(m_question->mod));
		if (!plan.others.empty())
			view.question.lines.push_back(
			    Text(on ? "mods.screen.ask.needs" : "mods.screen.ask.takes", NamesOf(plan.others)));
		if (!plan.moved.empty())
			view.question.lines.push_back(Text("mods.screen.ask.moved", NamesOf(plan.moved)));
		if (!m_question->saved.empty())
		{
			view.question.title = Text("mods.screen.ask.save");
			view.question.lines = m_question->lines;
		}
		view.question.yes = Text(on ? "mods.screen.ask.yes_on" : "mods.screen.ask.yes_off");
	}
	if (view == m_view)
		return;
	m_view = std::move(view);
	m_model.Changed("screen");
}
} // namespace Jettison::App
