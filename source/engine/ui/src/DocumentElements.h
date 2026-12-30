#pragma once

#include <string_view>
#include <vector>

#include <jettison/ui/UiSystem.h>

namespace Rml
{
class ElementDocument;
}

namespace Jettison::Ui::Detail
{
// UiSystem::Elements and Press, for a document that is shown.
std::vector<ElementInfo> TellElements(Rml::ElementDocument &document);

ElementInfo PressElement(Rml::ElementDocument &document, std::string_view name);
} // namespace Jettison::Ui::Detail
