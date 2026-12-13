#pragma once

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementInstancer.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace Jettison::Input
{
class InputSystem;
}

namespace Jettison::Ui
{
class StringTable;
}

namespace Jettison::Ui::Detail
{
// What the <key> elements and the code that builds its own texts name an action's input by
// (UiSystem::KeyName).
class KeyNames
{
  public:
	explicit KeyNames(const StringTable &strings) : m_strings{strings}
	{
	}

	void SetInput(const Input::InputSystem &input)
	{
		m_pInput = &input;
	}

	std::string Name(std::string_view action, std::string_view way, std::string_view component) const;

	// Changes when a name may have.
	std::uint64_t Revision() const;

	// The names asked for that are no action's, each counted once.
	std::size_t Problems() const
	{
		return m_unknown.size();
	}

  private:
	const StringTable &m_strings;
	const Input::InputSystem *m_pInput{nullptr};
	mutable std::set<std::string, std::less<>> m_unknown;
};

// <key action="helm.helm_dock"/>, whose text is the name of the input the action is on
// (docs/ui.md, "Naming an input").
class KeyElement final : public Rml::Element
{
  public:
	KeyElement(const Rml::String &tag, const KeyNames &names) : Rml::Element{tag}, m_names{names}
	{
	}

  protected:
	void OnAttributeChange(const Rml::ElementAttributes &changed) override;

	// Compares a number in a frame where nothing the name is read from has changed.
	void OnUpdate() override;

  private:
	const KeyNames &m_names;
	std::optional<std::uint64_t> m_shown;
};

class KeyInstancer final : public Rml::ElementInstancer
{
  public:
	explicit KeyInstancer(const KeyNames &names) : m_names{names}
	{
	}

	Rml::ElementPtr InstanceElement(
	    Rml::Element *pParent, const Rml::String &tag, const Rml::XMLAttributes &attributes) override;

	void ReleaseElement(Rml::Element *pElement) override;

  private:
	const KeyNames &m_names;
};
} // namespace Jettison::Ui::Detail
