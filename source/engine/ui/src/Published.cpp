#include <jettison/ui/Amount.h>
#include <jettison/ui/Published.h>

#include <RmlUi/Core/Context.h>

#include <algorithm>
#include <format>
#include <stdexcept>
#include <utility>

#include "UiState.h"

namespace Jettison::Ui
{
Published::Published(std::string_view model, bool grows)
    : m_pState{std::make_unique<Detail::PublishedState>()}
{
	m_pState->model = model;
	m_pState->grows = grows;
	RegisterAmountTypes();
}


Published::~Published() = default;


void Published::BindValue(Value value, const void *pValue)
{
	try
	{
		Detail::CheckWord(value.name, value.name);
	}
	catch (const std::invalid_argument &error)
	{
		throw std::logic_error{std::format("Published: {}", error.what())};
	}
	if (m_pState->given && !m_pState->grows)
		throw std::logic_error{
		    std::format("Published: '{}' is bound once a UI has the rest", value.name)};
	if (std::ranges::any_of(
	        m_pState->values,
	        [&](const Detail::PublishedState::Bound &each) { return each.value.name == value.name; }))
		throw std::logic_error{std::format("Published: '{}' is bound already", value.name)};
	if (value.about.empty())
		throw std::logic_error{std::format("Published: nothing is said about '{}'", value.name)};
	auto pDefinitions = std::make_unique<Detail::Definitions>(Detail::PublishedState::kReadOnly);
	Rml::VariableDefinition *pDefinition = pDefinitions->For(value.type, value.name);

	// RmlUi's pointers are not const; the definitions write through none of these.
	m_pState->values.push_back(
	    {std::move(value), std::move(pDefinitions), pDefinition, const_cast<void *>(pValue)});
	for (Detail::PublishedState::Attachment &each : m_pState->attachments)
		Detail::PublishedState::BindOn(each.constructor, m_pState->values.back());
}


void Published::Changed(std::string_view name)
{
	m_pState->Dirty(std::string{name});
}


std::vector<Published::Value> Published::Values() const
{
	std::vector<Value> values;
	for (const Detail::PublishedState::Bound &each : m_pState->values)
		values.push_back(each.value);
	return values;
}


void Detail::PublishedState::Attach(Surface &surface, const StringTable &strings)
{
	Rml::DataModelConstructor constructor = surface.pContext->CreateDataModel(model, nullptr, grows);
	if (!constructor)
		throw std::logic_error{std::format("UiSystem: RmlUi refused the model '{}'", model)};
	surface.NeedTransforms(constructor, strings);
	for (const Bound &each : values)
		BindOn(constructor, each);
	attachments.push_back({&surface, constructor});
}


void Detail::PublishedState::Dirty(const std::string &name)
{
	for (Attachment &each : attachments)
	{
		each.constructor.GetModelHandle().DirtyVariable(name);
		each.pSurface->dirty = true;
	}
}


void Detail::PublishedState::BindOn(Rml::DataModelConstructor &constructor, const Bound &value)
{
	constructor.BindCustomDataVariable(
	    value.value.name, Rml::DataVariable{value.pDefinition, value.pValue});
}


void Detail::PublishedState::Detach(const Surface &surface)
{
	std::erase_if(attachments, [&](const Attachment &each) { return each.pSurface == &surface; });
}
} // namespace Jettison::Ui
