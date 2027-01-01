#include "ViewsPanel.h"

#include <imgui.h>

#include <algorithm>
#include <span>
#include <stdexcept>
#include <string_view>

#include <jettison/math/Colour.h>
#include <jettison/render/DebugViews.h>

#include "ViewList.h"

namespace Jettison::App
{
namespace
{
const char *GroupTitle(Render::ViewGroup group)
{
	switch (group)
	{
		case Render::ViewGroup::Picture: return "The picture";
		case Render::ViewGroup::Light: return "Light";
		case Render::ViewGroup::Cost: return "What things cost";
		case Render::ViewGroup::Surface: return "Surfaces";
		case Render::ViewGroup::Motion: return "Motion";
	}
	return "";
}


void Text(std::string_view text)
{
	ImGui::PushTextWrapPos(0.0f);
	ImGui::TextUnformatted(text.data(), text.data() + text.size());
	ImGui::PopTextWrapPos();
}


// Over the item just drawn, which may be greyed.
void Tip(const std::string &text)
{
	if (!text.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		ImGui::SetTooltip("%s", text.c_str());
}


void DrawKey(std::span<const Render::ViewColour> key)
{
	for (const Render::ViewColour &line : key)
	{
		const auto shown = [](float linear)
		{ return Math::LinearToSrgb(std::clamp(linear, 0.0f, 1.0f)); };
		ImGui::PushID(&line);
		ImGui::ColorButton(
		    "colour", {shown(line.colour.r), shown(line.colour.g), shown(line.colour.b), 1.0f},
		    ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoPicker,
		    {ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()});
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::TextUnformatted(line.means.data(), line.means.data() + line.means.size());
	}
}


bool DrawPainted(ViewList &views)
{
	bool changed = false;
	const Render::DebugViewInfo &now = Render::InfoOf(views.Painted());
	ImGui::SeparatorText("Paint the surfaces with");
	if (ImGui::ArrowButton("back", ImGuiDir_Left))
	{
		views.StepPainted(false);
		changed = true;
	}
	ImGui::SameLine();
	if (ImGui::ArrowButton("next", ImGuiDir_Right))
	{
		views.StepPainted(true);
		changed = true;
	}
	ImGui::SameLine();
	ImGui::SetNextItemWidth(-1.0f);
	if (ImGui::BeginCombo("##painted", std::string{now.title}.c_str(), ImGuiComboFlags_HeightLargest))
	{
		constexpr std::array kGroups{
		    Render::ViewGroup::Picture, Render::ViewGroup::Light, Render::ViewGroup::Cost,
		    Render::ViewGroup::Surface, Render::ViewGroup::Motion};
		for (const Render::ViewGroup group : kGroups)
		{
			if (std::ranges::find(Render::kDebugViews, group, &Render::DebugViewInfo::group) ==
			    Render::kDebugViews.end())
				continue;
			ImGui::SeparatorText(GroupTitle(group));
			for (const Render::DebugViewInfo &view : Render::kDebugViews)
			{
				if (view.group != group)
					continue;
				const std::string why = views.WhyNot(view);
				ImGui::BeginDisabled(!why.empty());
				if (ImGui::Selectable(std::string{view.title}.c_str(), view.view == now.view))
				{
					views.Paint(view.name);
					changed = true;
				}
				ImGui::EndDisabled();
				Tip(why.empty() ? std::string{view.shows} : "Not in this run: " + why);
			}
		}
		ImGui::EndCombo();
	}
	Text(Render::InfoOf(views.Painted()).shows);
	return changed;
}


bool DrawOverlays(ViewList &views)
{
	bool changed = false;
	ImGui::SeparatorText("Lay over the picture");
	for (const ViewOverlay &overlay : views.Overlays())
	{
		ImGui::PushID(overlay.name.c_str());
		const std::string why = ViewList::WhyNot(overlay);
		bool on = views.OverlayOn(overlay.name);

		// One that is on can always be turned off.
		ImGui::BeginDisabled(!why.empty() && !on);
		if (ImGui::Checkbox(overlay.title.c_str(), &on))
		{
			views.TurnOverlay(overlay.name, on);
			changed = true;
		}
		ImGui::EndDisabled();
		Tip(why.empty() ? overlay.shows : "Not in this run: " + why);
		if (on)
		{
			ImGui::Indent();
			for (const ViewSetting &setting : overlay.settings)
			{
				float value = setting.value;
				if (ImGui::SliderFloat(
				        setting.title.c_str(), &value, setting.least, setting.most, "%.0f",
				        ImGuiSliderFlags_AlwaysClamp))
					views.Set(overlay.name, setting.name, value);
			}
			ImGui::Unindent();
		}
		ImGui::PopID();
	}
	return changed;
}


bool DrawSets(ViewList &views, ViewsPanelState &state)
{
	bool changed = false;
	ImGui::SeparatorText("Sets kept by name");
	std::string used;
	std::string forgotten;
	for (const auto &[name, names] : views.Sets())
	{
		ImGui::PushID(name.c_str());
		if (ImGui::Button(name.c_str()))
			used = name;
		Tip(names.empty() ? "Nothing on" : JoinNames(names));
		ImGui::SameLine();
		if (ImGui::SmallButton("Forget"))
			forgotten = name;
		ImGui::PopID();
	}
	if (!used.empty())
		state.said = views.UseSet(used);
	if (!forgotten.empty())
		views.ForgetSet(forgotten);
	changed = !used.empty() || !forgotten.empty();
	constexpr float kNameWidth = 160.0f;
	ImGui::SetNextItemWidth(kNameWidth);
	ImGui::InputTextWithHint("##set", "a name", state.setName.data(), state.setName.size());
	ImGui::SameLine();
	if (ImGui::Button("Keep what is on"))
		try
		{
			views.KeepSet(state.setName.data());
			state.setName = {};
			state.said.clear();
			changed = true;
		}
		catch (const std::invalid_argument &why)
		{
			state.said = {why.what()};
		}
	for (const std::string &line : state.said)
		Text(line);
	return changed;
}
} // namespace


bool DrawViewsPanel(ViewList &views, ViewsPanelState &state)
{
	// Beside the Cues and the Animation panels, until the player moves it.
	constexpr ImVec2 kPlace{1230.0f, 24.0f};
	constexpr ImVec2 kSize{400.0f, 640.0f};
	ImGui::SetNextWindowPos(kPlace, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(kSize, ImGuiCond_FirstUseEver);
	bool changed = false;
	if (ImGui::Begin("Views"))
	{
		if (ImGui::Button("All off"))
		{
			views.AllOff();
			changed = true;
		}
		ImGui::SameLine();
		ImGui::Checkbox("Say what the colours mean", &views.showKey);
		changed |= DrawPainted(views);
		changed |= DrawOverlays(views);
		changed |= DrawSets(views, state);
		ImGui::Separator();
		changed |= ImGui::Checkbox("The same views again at the next start", &views.again);
	}
	ImGui::End();
	return changed;
}


void DrawViewKeys(const ViewList &views)
{
	if (!views.showKey)
		return;
	const Render::DebugViewInfo &painted = Render::InfoOf(views.Painted());
	const bool any =
	    !painted.key.empty() || std::ranges::any_of(
	                                views.Overlays(), [&](const ViewOverlay &overlay)
	                                { return !overlay.key.empty() && views.OverlayOn(overlay.name); });
	if (!any)
		return;
	constexpr float kMargin = 12.0f;
	constexpr float kBacking = 0.7f;
	const ImGuiViewport *pViewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(
	    {pViewport->WorkPos.x + pViewport->WorkSize.x - kMargin,
	     pViewport->WorkPos.y + pViewport->WorkSize.y - kMargin},
	    ImGuiCond_Always, {1.0f, 1.0f});
	ImGui::SetNextWindowBgAlpha(kBacking);
	constexpr ImGuiWindowFlags kOverPicture =
	    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize |
	    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
	if (ImGui::Begin("View keys", nullptr, kOverPicture))
	{
		if (!painted.key.empty())
		{
			ImGui::TextUnformatted(std::string{painted.title}.c_str());
			DrawKey(painted.key);
		}
		for (const ViewOverlay &overlay : views.Overlays())
			if (!overlay.key.empty() && views.OverlayOn(overlay.name))
			{
				ImGui::TextUnformatted(overlay.title.c_str());
				DrawKey(overlay.key);
			}
	}
	ImGui::End();
}
} // namespace Jettison::App
