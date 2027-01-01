#pragma once

#include <Core/DataExpression.h>
#include <Core/DataView.h>

#include <cstddef>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <jettison/ui/UiSystem.h>
#include <jettison/vfs/FileSystem.h>

#include "RmlInterfaces.h"

namespace Rml
{
class ElementDocument;
}

namespace Jettison::Ui::Detail
{
// The most rules one document has at work: a raid of forty with ten each is 400. What they cost is in
// docs/ui.md, "Rules in a document".
inline constexpr std::size_t kMaxRules = 500;

// How a rule stands. It is the rule's in the list's row it is about, and not the element's, so a row
// that moves up as another goes keeps it, and so does a document read again.
struct RuleState
{
	// Whether it has been looked at once: what is so from the first is no turn, and makes no sound.
	bool settled{false};
	bool on{false};
	double since{-std::numeric_limits<double>::infinity()};
};

class RuleView;

// The rules of every document (docs/ui.md, "Rules in a document"): RmlUi makes a RuleView of each
// data-rule-<class>, and this keeps what outlives one.
class Rules final : public Rml::DataViewInstancer
{
  public:
	Rules(const Vfs::FileSystem &files, SystemInterface &system) : m_files{files}, m_system{system}
	{
	}

	Rml::DataViewPtr InstanceView(Rml::Element *pElement) override;

	// Before the documents are laid out: each rule that waits for its least time is looked at again.
	// The function is given a document that has changed by it.
	void Revisit(const std::function<void(Rml::ElementDocument &)> &changed);

	// After it: the states no rule has any more go. The sounds of those that turned on are given, each
	// once however many did.
	std::set<std::string> Finish();

	// The document is about to be read, by its key: what was refused of it is no longer.
	void Forget(const std::string &document);

	// Those of a mod's documents, or of the game's for null.
	std::vector<RefusedRule> Refused(const Reach *pReach) const;

  private:
	friend class RuleView;

	// A line of a document's source, for its author.
	std::string PlaceOf(
	    const Reach *pReach, const std::string &document, const std::string &attribute,
	    const std::string &text) const;

	struct Refusal
	{
		const Reach *pReach;
		std::string document;
		RefusedRule rule;
	};

	const Vfs::FileSystem &m_files;
	SystemInterface &m_system;
	std::unordered_map<std::string, std::shared_ptr<RuleState>> m_states;
	bool m_stale{false};
	std::set<RuleView *> m_held;
	std::map<const Rml::ElementDocument *, std::size_t> m_counts;
	std::set<std::string> m_sounds;
	std::vector<Refusal> m_refused;
};

class RuleView final : public Rml::DataView
{
  public:
	RuleView(Rml::Element *pElement, Rules &rules);

	~RuleView() override;

	RuleView(const RuleView &) = delete;

	RuleView &operator=(const RuleView &) = delete;

	// Never false, for which RmlUi has words of its own: one that is wrong is told of (Rules::Refused)
	// and does nothing, and its element is as the document has it.
	bool Initialize(
	    Rml::DataModel &model, Rml::Element *pElement, const Rml::String &text,
	    const Rml::String &sets) override;

	bool Update(Rml::DataModel &model) override;

	Rml::StringList GetVariableNameList() const override;

  protected:
	void Release() override;

  private:
	// Throws std::invalid_argument, saying why, for a part that is wrong.
	void Read(Rml::DataModel &model, Rml::Element &element, const std::string &text);

	std::unique_ptr<Rml::DataExpression> Parse(
	    Rml::DataModel &model, Rml::Element &element, std::string_view text) const;

	bool Holds(Rml::DataModel &model, Rml::Element &element, Rml::DataExpression &expression) const;

	void FindRows(Rml::DataModel &model, Rml::Element &element, std::string_view text);

	// The names of the rows it is about, or their places where they have none.
	std::string RowsNow(const Rml::DataModel &model) const;

	void Refuse(const Rml::Element &element, const std::string &why);

	bool Apply(Rml::Element &element, bool on) const;

	struct Row
	{
		Rml::DataAddress address;
		bool named{false};
	};

	Rules &m_rules;
	const Rml::ElementDocument *m_pDocument{nullptr};
	std::string m_sets;
	std::string m_text;
	std::string m_key;
	std::unique_ptr<Rml::DataExpression> m_pWhen;
	std::unique_ptr<Rml::DataExpression> m_pUntil;
	double m_least{0.0};
	std::string m_sound;
	std::vector<Row> m_rows;
	std::string m_rowsThen;
	std::shared_ptr<RuleState> m_pState;
};
} // namespace Jettison::Ui::Detail
