#include "ViewsPanel.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <span>
#include <stdexcept>
#include <string_view>

#include <jettison/core/Bytes.h>
#include <jettison/math/Colour.h>
#include <jettison/render/DebugViews.h>

#include "CostList.h"
#include "ViewList.h"

namespace Jettison::App
{
namespace
{
// The panel's place, beside the Cues and the Animation panels, until the player moves it; what the
// colours mean is at its left while the panels are shown.
constexpr ImVec2 kPanelPlace{1230.0f, 24.0f};

// Of what is said while the picture is wrong on purpose.
constexpr ImU32 kWarning = IM_COL32(255, 191, 51, 255);
constexpr ImU32 kWarningBacking = IM_COL32(16, 16, 24, 230);


// A checker's square (checker.glsl).
constexpr float kCheckerTexels = 128.0f;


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


// As many digits as an artist has a use for.
std::string Rounded(float amount)
{
	constexpr float kWhole = 10.0f;
	return amount >= kWhole ? std::format("{:.0f}", amount) : std::format("{:.2g}", amount);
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


// Against a view's mark the colours have the amounts they stand for.
void DrawKey(
    std::span<const Render::ViewColour> key, const Render::CostMark *pMark = nullptr,
    std::string_view unit = {}, bool lessCostsMore = false)
{
	const std::array<float, Render::kCostSteps> steps =
	    Render::CostSteps(pMark != nullptr ? *pMark : Render::CostMark{}, lessCostsMore);
	for (std::size_t index = 0; index < key.size(); ++index)
	{
		const Render::ViewColour &line = key[index];
		if (line.colour.r < 0.0f)
		{
			ImGui::TextUnformatted(line.means.data(), line.means.data() + line.means.size());
			continue;
		}
		std::string means{line.means};
		if (pMark != nullptr && index < steps.size())
		{
			const bool least = index == (lessCostsMore ? steps.size() - 1 : 0);
			const bool most = index == (lessCostsMore ? 0 : steps.size() - 1);
			const std::string_view end = least ? " or fewer" : most ? " or more" : "";
			means = std::format(
			    "{} {}{}{}{}", Rounded(steps[index]), unit, end, means.empty() ? "" : ": ", means);
		}
		const auto shown = [](float linear)
		{ return Math::LinearToSrgb(std::clamp(linear, 0.0f, 1.0f)); };
		ImGui::PushID(&line);
		ImGui::ColorButton(
		    "colour", {shown(line.colour.r), shown(line.colour.g), shown(line.colour.b), 1.0f},
		    ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoPicker,
		    {ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()});
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::TextUnformatted(means.c_str());
	}
}


std::string DescribeShadow(const Render::ShadowCost &shadow)
{
	std::string text = "in none of the sun's maps";
	if (shadow.maps != 0u)
	{
		const std::string maps = shadow.maps ? std::format("{}", *shadow.maps) : "some";
		const char *why = shadow.why == Render::ShadowDrawn::Moved      ? "it moved or bends"
		                  : shadow.why == Render::ShadowDrawn::SunMoved ? "the sun moved"
		                                                                : "nothing moved";
		text = std::format("drawn into {} of the sun's maps, and {}", maps, why);
	}
	return std::format("{}; {} lamps' shadows here", text, shadow.lampRays);
}


// The numbers as a painting program and a material's file have them.
std::string DescribeSurface(const Render::SurfaceValues &surface)
{
	const auto byte = [](float share) { return std::lround(share * 255.0f); };
	std::string text = std::format(
	    "colour {} {} {}, roughness {:.2f}, metal {:.2f}", byte(surface.colour.r),
	    byte(surface.colour.g), byte(surface.colour.b), surface.roughness, surface.metal);
	if (surface.blackerThanCoal)
		text += "; blacker than coal";
	if (surface.whiterThanSnow)
		text += "; whiter than snow";
	if (surface.halfMetal)
		text += "; half a metal";
	return text;
}


// The textures larger than anything has wanted, those with the most to save first.
void DrawWaste(std::span<const Render::TextureUse> textures)
{
	constexpr std::size_t kMostSaid = 20;
	ImGui::SeparatorText("Larger than was wanted");
	for (const std::string &line : DescribeWaste(textures, kMostSaid))
		Text(line);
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


// Along the top of the screen, a line each, over the panels: they begin under the first.
void DrawWarnings(const ViewList &views)
{
	constexpr ImVec2 kPadding{10.0f, 2.0f};
	const ImGuiViewport *pViewport = ImGui::GetMainViewport();
	float top = pViewport->WorkPos.y;
	for (const ViewOverlay &overlay : views.Overlays())
	{
		if (!overlay.warns || !views.OverlayOn(overlay.name))
			continue;
		const std::string text = overlay.warns();
		const ImVec2 size = ImGui::CalcTextSize(text.c_str());
		const float left = pViewport->WorkPos.x + (pViewport->WorkSize.x - size.x) * 0.5f;
		const float bottom = top + size.y + 2.0f * kPadding.y;
		ImDrawList *pOver = ImGui::GetForegroundDrawList();
		pOver->AddRectFilled(
		    {left - kPadding.x, top}, {left + size.x + kPadding.x, bottom}, kWarningBacking);
		pOver->AddText({left, top + kPadding.y}, kWarning, text.c_str());
		top = bottom;
	}
}


// Those laid over the picture, or the ways of drawing it.
bool DrawOverlays(ViewList &views, bool ways)
{
	const auto among = [ways](const ViewOverlay &overlay)
	{ return (overlay.warns != nullptr) == ways; };
	if (std::ranges::none_of(views.Overlays(), among))
		return false;
	bool changed = false;
	ImGui::SeparatorText(ways ? "Ways of drawing" : "Lay over the picture");
	for (const ViewOverlay &overlay : views.Overlays())
	{
		if (!among(overlay))
			continue;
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


std::vector<std::string> DescribeWaste(std::span<const Render::TextureUse> textures, std::size_t most)
{
	const auto mebibytes = [](std::uint64_t bytes)
	{ return static_cast<double>(bytes) / static_cast<double>(Core::kMebibyte); };
	std::uint64_t saved = 0;
	std::size_t larger = 0;
	std::vector<std::string> lines;
	for (const Render::TextureUse &texture : textures)
	{
		if (texture.neverWanted == 0)
			continue;
		saved += texture.saved;
		if (++larger <= most)
			lines.push_back(
			    std::format(
			        "{}: {} x {}, {} x {} would do, {:.1f} MiB of {:.1f} less", texture.path,
			        texture.width, texture.height, std::max(texture.width >> texture.neverWanted, 1u),
			        std::max(texture.height >> texture.neverWanted, 1u), mebibytes(texture.saved),
			        mebibytes(texture.bytes)));
	}
	lines.insert(
	    lines.begin(),
	    std::format(
	        "{} of the {} textures drawn so far are larger than anything has wanted: {:.1f} "
	        "MiB would be saved",
	        larger, textures.size(), mebibytes(saved)));
	if (larger > most)
		lines.push_back(std::format("and {} more", larger - most));
	return lines;
}


std::string DescribeCostAt(
    const Render::DebugViewInfo &view, const Render::CostAtPointer &at,
    const std::optional<std::string> &name)
{
	std::string amount = "nothing to measure";
	if (at.levels == 1)
		amount = "one level of detail alone";
	else if (at.levels != 0)
		amount = std::format("level {:.0f} of {}, 1 the finest", at.amount + 1.0f, at.levels);
	else if (at.amount >= 0.0f && view.pMark != nullptr)
		amount = std::format("{} {}", Rounded(at.amount), view.unit);
	else if (at.amount > 0.0f)
		amount = std::format("{:.0f} times as wide as was wanted", std::exp2(at.amount));
	else if (at.amount == 0.0f)
		amount = "all of it has been wanted";
	if (view.view == Render::DebugView::Overdraw)
		amount += std::format(
		    ": {} cut out, {} see-through, {} of smoke and fire, and what is seen", at.layers[0],
		    at.layers[1], at.layers[2]);
	if (at.shadow)
		amount = DescribeShadow(*at.shadow);
	if (at.surface)
		amount = DescribeSurface(*at.surface);
	if (view.view == Render::DebugView::Checker)
		amount = at.amount > 0.0f
		             ? std::format(
		                   "squares of {} cm here, {} texels a metre", Rounded(at.amount * 100.0f),
		                   Rounded(kCheckerTexels / at.amount))
		             : "it has no texture";
	const std::string model = SayModel(at.model);
	std::string text = std::format("{}: {}", name ? *name : model, amount);
	if (name)
		text += "\n" + model;
	if (!at.texture.empty())
		text += "\n" + at.texture;
	return text;
}


std::optional<glm::vec2> PointerShare(bool without)
{
	const ImGuiIO &io = ImGui::GetIO();
	if (without || !ImGui::IsMousePosValid(&io.MousePos))
		return glm::vec2{0.5f};
	if (!(io.DisplaySize.x > 0.0f && io.DisplaySize.y > 0.0f))
		return std::nullopt;
	const glm::vec2 share{io.MousePos.x / io.DisplaySize.x, io.MousePos.y / io.DisplaySize.y};
	const bool inside = share.x >= 0.0f && share.x < 1.0f && share.y >= 0.0f && share.y < 1.0f;
	return inside ? std::optional{share} : std::nullopt;
}


bool DrawViewsPanel(
    ViewList &views, ViewsPanelState &state, std::span<const Render::TextureUse> textures)
{
	constexpr ImVec2 kSize{400.0f, 640.0f};
	ImGui::SetNextWindowPos(kPanelPlace, ImGuiCond_FirstUseEver);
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
		if (!textures.empty())
			DrawWaste(textures);
		changed |= DrawOverlays(views, false);
		changed |= DrawOverlays(views, true);
		changed |= DrawSets(views, state);
		ImGui::Separator();
		changed |= ImGui::Checkbox("The same views again at the next start", &views.again);
	}
	ImGui::End();
	return changed;
}


void DrawViewKeys(const ViewList &views, const std::string &atPointer, bool besidePanels)
{
	DrawWarnings(views);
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
	constexpr float kBacking = 0.85f;
	const ImGuiViewport *pViewport = ImGui::GetMainViewport();
	const float right =
	    besidePanels ? std::min(kPanelPlace.x, pViewport->WorkSize.x) : pViewport->WorkSize.x;
	ImGui::SetNextWindowPos(
	    {pViewport->WorkPos.x + right - kMargin,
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
			DrawKey(
			    painted.key, painted.pMark != nullptr ? &(views.marks.*painted.pMark) : nullptr,
			    painted.unit, painted.lessCostsMore);
			if (!atPointer.empty())
			{
				ImGui::SeparatorText("At the pointer, or in the middle without one");
				ImGui::TextUnformatted(atPointer.c_str());
			}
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
