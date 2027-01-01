#include "Rules.h"

#include <Core/DataModel.h>

#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/StringUtilities.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <ranges>
#include <stdexcept>
#include <utility>

#include <jettison/core/Bytes.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/ui/Amount.h>

#include "UiLog.h"

namespace Jettison::Ui::Detail
{
namespace
{
constexpr std::string_view kAttribute = "data-rule-";

// What a rule sets in the place of a class: whether its element shows.
constexpr std::string_view kShown = "shown";

// A rule's parts after the first, each a word, a colon and what it is.
constexpr std::string_view kUntil = "until";
constexpr std::string_view kLeast = "least";
constexpr std::string_view kSound = "sound";

// The most names a refusal lists for one there is not.
constexpr std::size_t kMostNames = 12;


std::string_view Trimmed(std::string_view text)
{
	constexpr std::string_view kSpace = " \t\r\n";
	const std::size_t first = text.find_first_not_of(kSpace);
	if (first == std::string_view::npos)
		return {};
	return text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}


// The parts between semicolons, but for one in a quoted text.
std::vector<std::string_view> PartsOf(std::string_view text)
{
	std::vector<std::string_view> parts;
	bool quoted = false;
	std::size_t from = 0;
	for (std::size_t at = 0; at < text.size(); ++at)
	{
		if (text[at] == '\'' && (at == 0 || text[at - 1] != '\\'))
			quoted = !quoted;
		if (text[at] != ';' || quoted)
			continue;
		parts.push_back(Trimmed(text.substr(from, at - from)));
		from = at + 1;
	}
	parts.push_back(Trimmed(text.substr(from)));
	while (parts.size() > 1 && parts.back().empty())
		parts.pop_back();
	return parts;
}


// What RmlUi said of an expression, for whoever wrote it.
std::string Reworded(const std::string &said, const Rml::DataModel &model)
{
	constexpr std::string_view kNoVariable = "Could not find variable name '";
	constexpr std::string_view kParsing = "Error in data expression at ";
	constexpr std::string_view kRunning = "Error during execution. ";
	if (said.starts_with(kNoVariable))
	{
		const std::string_view rest = std::string_view{said}.substr(kNoVariable.size());
		std::vector<std::string> names;
		for (const auto &[name, variable] : model.GetAllVariables())
			names.push_back(name);
		std::ranges::sort(names);
		const bool more = names.size() > kMostNames;
		names.resize(std::min(names.size(), kMostNames));
		return std::format(
		    "there is no '{}' here; there is {}{}", rest.substr(0, rest.find_first_of(".['")),
		    names.empty() ? "nothing" : Core::Join(names, ", "), more ? " and more" : "");
	}
	if (said.starts_with(kParsing))
	{
		const std::string_view rest = std::string_view{said}.substr(kParsing.size());
		const std::size_t dot = rest.find(". ");
		if (dot != std::string_view::npos)
			return std::format("at its character {}: {}", rest.substr(0, dot), rest.substr(dot + 2));
	}
	constexpr std::string_view kNoFunction =
	    "Error during execution. Failed to execute transform function: ";
	if (said.starts_with(kNoFunction))
	{
		const std::string_view rest = std::string_view{said}.substr(kNoFunction.size());
		return std::format("there is no function '{}'", rest.substr(0, rest.find('(')));
	}
	return said.starts_with(kRunning) ? said.substr(kRunning.size()) : said;
}


// While it lives, what RmlUi logs is kept here and not logged.
class Listening
{
  public:
	explicit Listening(SystemInterface &system) : m_system{system}, m_pBefore{system.KeepLog(&m_said)}
	{
	}

	~Listening()
	{
		m_system.KeepLog(m_pBefore);
	}

	Listening(const Listening &) = delete;

	Listening &operator=(const Listening &) = delete;

	const std::vector<std::string> &Said() const
	{
		return m_said;
	}

  private:
	SystemInterface &m_system;
	std::vector<std::string> m_said;
	std::vector<std::string> *m_pBefore;
};
} // namespace


Rml::DataViewPtr Rules::InstanceView(Rml::Element *pElement)
{
	return Rml::DataViewPtr{new RuleView{pElement, *this}};
}


void Rules::Revisit(const std::function<void(Rml::ElementDocument &)> &changed)
{
	for (RuleView *pView : std::exchange(m_held, {}))
	{
		Rml::Element *pElement = pView->IsValid() ? pView->GetElement() : nullptr;
		if (pElement == nullptr || pElement->GetDataModel() == nullptr)
			continue;
		if (pView->Update(*pElement->GetDataModel()) && pElement->GetOwnerDocument() != nullptr)
			changed(*pElement->GetOwnerDocument());
	}
}


std::set<std::string> Rules::Finish()
{
	if (std::exchange(m_stale, false))
		std::erase_if(m_states, [](const auto &each) { return each.second.use_count() == 1; });
	return std::exchange(m_sounds, {});
}


void Rules::Forget(const std::string &document)
{
	std::erase_if(m_refused, [&](const Refusal &each) { return each.document == document; });
}


std::vector<RefusedRule> Rules::Refused(const Reach *pReach) const
{
	std::vector<RefusedRule> refused;
	for (const Refusal &each : m_refused)
		if (each.pReach == pReach)
			refused.push_back(each.rule);
	return refused;
}


std::string Rules::PlaceOf(
    const Reach *pReach, const std::string &document, const std::string &attribute,
    const std::string &text) const
{
	const std::string path{
	    pReach != nullptr ? pReach->PathOf(document).value_or(document) : std::string_view{document}};
	std::optional<std::vector<std::byte>> bytes;
	if (Vfs::FileSystem::IsValidPath(path))
		bytes = pReach != nullptr ? pReach->Read(path) : m_files.Read(path);
	const std::string_view source = bytes ? Core::AsText(*bytes) : std::string_view{};
	for (std::size_t at = source.find(attribute); at != std::string_view::npos;
	     at = source.find(attribute, at + 1))
	{
		const std::size_t open = source.find_first_not_of(" \t\r\n=", at + attribute.size());
		if (open == std::string_view::npos || (source[open] != '"' && source[open] != '\''))
			continue;
		const std::string_view value =
		    source.substr(open + 1, source.find(source[open], open + 1) - open - 1);
		if (value == text || Rml::StringUtilities::DecodeRml(Rml::String{value}) == text)
			return std::format(
			    "{}, line {}, {}", path, std::ranges::count(source.substr(0, at), '\n') + 1, attribute);
	}
	return std::format("{}, {}", path, attribute);
}


// Above every other view's place, so that a class is there as what goes by it is worked out.
RuleView::RuleView(Rml::Element *pElement, Rules &rules) : Rml::DataView{pElement, 0}, m_rules{rules}
{
}


RuleView::~RuleView()
{
	m_rules.m_held.erase(this);
	m_rules.m_stale = true;
	if (const auto count = m_rules.m_counts.find(m_pDocument);
	    count != m_rules.m_counts.end() && --count->second == 0)
		m_rules.m_counts.erase(count);
}


void RuleView::Release()
{
	// RmlUi hands back what Rules::InstanceView made.
	delete this; // NOLINT(cppcoreguidelines-owning-memory)
}


bool RuleView::Initialize(
    Rml::DataModel &model, Rml::Element *pElement, const Rml::String &text, const Rml::String &sets)
{
	m_sets = sets;
	m_text = text;
	m_pDocument = pElement->GetOwnerDocument();
	const std::size_t count = ++m_rules.m_counts[m_pDocument];
	try
	{
		if (count > kMaxRules)
			throw std::invalid_argument{
			    std::format("it is past the {} rules that one document may have at work", kMaxRules)};
		if (m_sets.empty())
			throw std::invalid_argument{std::format(
			    "it does not say what it sets: a class, as {0}low, or {0}{1}", kAttribute, kShown)};
		Read(model, *pElement, m_text);
	}
	catch (const std::invalid_argument &problem)
	{
		Refuse(*pElement, problem.what());
		m_pWhen.reset();
		m_pUntil.reset();
	}
	return true;
}


void RuleView::Read(Rml::DataModel &model, Rml::Element &element, const std::string &text)
{
	const std::vector<std::string_view> parts = PartsOf(text);
	m_pWhen = Parse(model, element, parts.front());
	FindRows(model, element, parts.front());
	for (const std::string_view part : parts | std::views::drop(1))
	{
		const std::size_t colon = part.find(':');
		const std::string_view word = Trimmed(part.substr(0, colon));
		const std::string_view rest =
		    colon == std::string_view::npos ? std::string_view{} : Trimmed(part.substr(colon + 1));
		if (word == kUntil)
		{
			m_pUntil = Parse(model, element, rest);
			FindRows(model, element, rest);
		}
		else if (word == kLeast)
		{
			const std::optional<double> seconds = Core::ParseNumber<double>(rest);
			if (!seconds || *seconds < 0.0)
				throw std::invalid_argument{
				    std::format("'{}' is not how many seconds it stays at the least", rest)};
			m_least = *seconds;
		}
		else if (word == kSound)
		{
			const Reach *pReach = m_rules.m_system.ActiveReach();
			Rml::String joined;
			m_rules.m_system.JoinPath(
			    joined, m_pDocument != nullptr ? m_pDocument->GetSourceURL() : Rml::String{},
			    Rml::String{rest});
			if (pReach != nullptr)
				joined = pReach->PathOf(joined).value_or(std::string_view{});
			if (!Vfs::FileSystem::IsValidPath(joined) ||
			    !(pReach != nullptr ? pReach->Find(joined).has_value()
			                        : m_rules.m_files.Exists(joined)))
				throw std::invalid_argument{std::format("there is no sound '{}'", rest)};
			m_sound = joined;
		}
		else
			throw std::invalid_argument{std::format(
			    "'{}' is not a part of a rule: after what it is on by come {}:, {}: and {}:", word,
			    kUntil, kLeast, kSound)};
	}
}


std::unique_ptr<Rml::DataExpression> RuleView::Parse(
    Rml::DataModel &model, Rml::Element &element, std::string_view text) const
{
	if (text.empty())
		throw std::invalid_argument{"it does not say when"};
	auto pExpression = std::make_unique<Rml::DataExpression>(Rml::String{text});
	const Rml::DataExpressionInterface reads{&model, &element};
	const Listening listening{m_rules.m_system};

	// Looked at once as it is read: RmlUi finds a field there is not as it reads one.
	Rml::Variant result;
	if (!pExpression->Parse(reads, false) || !pExpression->Run(reads, result) ||
	    !listening.Said().empty())
		throw std::invalid_argument{
		    listening.Said().empty() ? "it cannot be read" : Reworded(listening.Said().front(), model)};
	return pExpression;
}


bool RuleView::Holds(
    Rml::DataModel &model, Rml::Element &element, Rml::DataExpression &expression) const
{
	const Listening listening{m_rules.m_system};
	Rml::Variant result;
	return expression.Run(Rml::DataExpressionInterface{&model, &element}, result) && result.Get<bool>();
}


void RuleView::FindRows(Rml::DataModel &model, Rml::Element &element, std::string_view text)
{
	const Listening listening{m_rules.m_system};
	const auto inName = [](char c)
	{
		return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '.' || c == '[' ||
		       c == ']';
	};
	for (std::size_t at = 0; at < text.size();)
	{
		if (text[at] == '\'')
		{
			at = std::min(text.find('\'', at + 1), text.size() - 1) + 1;
			continue;
		}
		std::size_t end = at;
		while (end < text.size() && inName(text[end]))
			++end;
		if (end == at || std::isalpha(static_cast<unsigned char>(text[at])) == 0)
		{
			at = std::max(end, at + 1);
			continue;
		}
		const Rml::DataAddress address =
		    model.ResolveAddress(Rml::String{text.substr(at, end - at)}, &element);
		at = end;
		for (std::size_t part = 1; part < address.size(); ++part)
		{
			if (address[part].index < 0)
				continue;
			Row row{{address.begin(), address.begin() + static_cast<std::ptrdiff_t>(part) + 1}};
			const auto isIt = [&](const Row &each)
			{
				return std::ranges::equal(
				    each.address, row.address, [](const auto &left, const auto &right)
				    { return left.name == right.name && left.index == right.index; });
			};
			if (std::ranges::any_of(m_rows, isIt))
				continue;
			const Rml::DataVariable variable = model.GetVariable(row.address);
			row.named = variable && static_cast<bool>(variable.Child(Rml::String{kRowName}));
			m_rows.push_back(std::move(row));
		}
	}
}


std::string RuleView::RowsNow(const Rml::DataModel &model) const
{
	std::string rows;
	for (const Row &row : m_rows)
	{
		Rml::Variant name{row.address.back().index};
		if (row.named)
			if (const Rml::DataVariable variable = model.GetVariable(row.address))
				if (const Rml::DataVariable id = variable.Child(Rml::String{kRowName}))
					id.Get(name);
		rows += '\n' + name.Get<Rml::String>();
	}
	return rows;
}


bool RuleView::Update(Rml::DataModel &model)
{
	Rml::Element *pElement = m_pWhen ? GetElement() : nullptr;
	if (pElement == nullptr)
		return false;
	if (std::string rows = RowsNow(model); !m_pState || rows != m_rowsThen)
	{
		m_rowsThen = std::move(rows);
		const std::string document =
		    m_pDocument != nullptr ? m_pDocument->GetSourceURL() : Rml::String{};
		std::shared_ptr<RuleState> &pState =
		    m_rules.m_states[std::format("{}\n{}\n{}{}", document, m_sets, m_text, m_rowsThen)];
		if (!pState)
			pState = std::make_shared<RuleState>();
		m_pState = pState;
		m_rules.m_stale = true;
	}

	// On, it stays while either says so, so marks the wrong way round do not have it turn for ever.
	RuleState &state = *m_pState;
	const bool when = Holds(model, *pElement, *m_pWhen);
	const bool on = when || (state.on && m_pUntil && !Holds(model, *pElement, *m_pUntil));
	const double now = m_rules.m_system.GetElapsedTime();
	if (on != state.on && now - state.since < m_least)
		m_rules.m_held.insert(this);
	else if (on != state.on)
	{
		const bool heard = on && state.settled && m_pDocument != nullptr && m_pDocument->IsVisible();
		if (heard && !m_sound.empty())
			m_rules.m_sounds.insert(m_sound);
		state.on = on;
		state.since = state.settled ? now : state.since;
	}
	state.settled = true;
	return Apply(*pElement, state.on);
}


bool RuleView::Apply(Rml::Element &element, bool on) const
{
	if (m_sets != kShown)
	{
		if (element.IsClassSet(m_sets) == on)
			return false;
		element.SetClass(m_sets, on);
		return true;
	}
	if (!element.GetLocalStyleProperties().contains(Rml::PropertyId::Display) == on)
		return false;
	if (on)
		element.RemoveProperty(Rml::PropertyId::Display);
	else
		element.SetProperty(Rml::PropertyId::Display, Rml::Property{Rml::Style::Display::None});
	return true;
}


Rml::StringList RuleView::GetVariableNameList() const
{
	Rml::StringList names;
	for (const auto *pExpression : {m_pWhen.get(), m_pUntil.get()})
		if (pExpression != nullptr)
			std::ranges::copy(pExpression->GetVariableNameList(), std::back_inserter(names));
	return names;
}


void RuleView::Refuse(const Rml::Element & /*element*/, const std::string &why)
{
	const Reach *pReach = m_rules.m_system.ActiveReach();
	const std::string document = m_pDocument != nullptr ? m_pDocument->GetSourceURL() : Rml::String{};
	const RefusedRule rule{
	    m_rules.PlaceOf(
	        pReach, document, m_sets.empty() ? "data-rule" : std::string{kAttribute} + m_sets, m_text),
	    why};

	// A rule in a list's row is one, however many the rows.
	const bool told = std::ranges::any_of(
	    m_rules.m_refused, [&](const Rules::Refusal &each)
	    { return each.document == document && each.rule.place == rule.place; });
	if (told)
		return;
	m_rules.m_refused.push_back({pReach, document, rule});
	m_rules.m_system.CountProblem();
	Core::Log(
	    Core::Severity::Warning, kUi, "{}{}: the rule is left out: {}",
	    pReach != nullptr ? std::format("The mod '{}', ", pReach->Name()) : std::string{}, rule.place,
	    why);
}
} // namespace Jettison::Ui::Detail
