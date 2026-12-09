#pragma once

#include <imgui.h>

#include <functional>

namespace Jettison::Test
{
// An ImGui context with no renderer, for a suite that links imgui. Owned, made
// current and destroyed by pointer: DestroyContext(nullptr) takes the current context, and
// CreateContext hands the previous one back as current, so two fixtures in one case, with ImGui's
// general allocator handing the same address back (measured), would destroy one context twice.
class HeadlessImGui
{
  public:
	HeadlessImGui() : m_context{ImGui::CreateContext()}
	{
		ImGui::SetCurrentContext(m_context);
		ImGuiIO &io = ImGui::GetIO();
		io.DisplaySize = {kWidth, kHeight};
		io.DeltaTime = kFrameSeconds;
		io.IniFilename = nullptr;
	}


	~HeadlessImGui()
	{
		ImGuiContext *outer = ImGui::GetCurrentContext();
		ImGui::SetCurrentContext(m_context);
		ImGui::DestroyContext(m_context);
		if (outer != m_context)
			ImGui::SetCurrentContext(outer);
	}


	HeadlessImGui(const HeadlessImGui &) = delete;


	HeadlessImGui &operator=(const HeadlessImGui &) = delete;


	// A frame of what draw puts on the screen, the font atlas built first as a renderer would build it,
	// with the fonts added by then.
	static void Frame(const std::function<void()> &draw)
	{
		ImFontAtlas &fonts = *ImGui::GetIO().Fonts;
		if (!fonts.IsBuilt())
		{
			unsigned char *pixels = nullptr;
			int width = 0;
			int height = 0;
			fonts.GetTexDataAsRGBA32(&pixels, &width, &height);
		}
		ImGui::NewFrame();
		draw();
		ImGui::Render();
	}


	static void Key(ImGuiKey key)
	{
		ImGui::GetIO().AddKeyEvent(key, true);
	}


	static void Release(ImGuiKey key)
	{
		ImGui::GetIO().AddKeyEvent(key, false);
	}

  private:
	static constexpr float kWidth = 1280.0f;
	static constexpr float kHeight = 720.0f;
	static constexpr float kFrameSeconds = 1.0f / 60.0f;

	ImGuiContext *m_context{nullptr};
};
} // namespace Jettison::Test
