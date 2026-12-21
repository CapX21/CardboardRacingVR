#include "theme.h"

#include <windows.h>

#include <filesystem>
#include <string>

namespace crvr::app::theme {
namespace {

Fonts g_fonts;

ImFont* loadFont(const char* file, float size) {
    char windir[MAX_PATH] = {};
    GetWindowsDirectoryA(windir, MAX_PATH);
    const std::string path = std::string(windir) + "\\Fonts\\" + file;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return nullptr;
    return ImGui::GetIO().Fonts->AddFontFromFileTTF(path.c_str(), size);
}

}  // namespace

const Fonts& fonts() { return g_fonts; }

Fonts apply(float dpiScale) {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowPadding = ImVec2(14, 12);
    s.FramePadding = ImVec2(10, 6);
    s.ItemSpacing = ImVec2(10, 8);
    s.ItemInnerSpacing = ImVec2(8, 6);
    s.WindowRounding = 0;
    s.ChildRounding = 8;
    s.FrameRounding = 6;
    s.PopupRounding = 8;
    s.GrabRounding = 6;
    s.TabRounding = 6;
    s.ScrollbarRounding = 6;
    s.WindowBorderSize = 0;
    s.ChildBorderSize = 1;
    s.FrameBorderSize = 0;
    s.ScrollbarSize = 12;
    s.GrabMinSize = 12;

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = rgb(kText);
    c[ImGuiCol_TextDisabled] = rgb(kTextDim);
    c[ImGuiCol_WindowBg] = rgb(kBackground);
    c[ImGuiCol_ChildBg] = rgb(kSurface);
    c[ImGuiCol_PopupBg] = rgb(kSurface);
    c[ImGuiCol_Border] = rgb(kBorder);
    c[ImGuiCol_FrameBg] = rgb(kSurfaceHi);
    c[ImGuiCol_FrameBgHovered] = rgb(0x272C34);
    c[ImGuiCol_FrameBgActive] = rgb(0x2D333C);
    c[ImGuiCol_TitleBg] = rgb(kBackground);
    c[ImGuiCol_TitleBgActive] = rgb(kSurface);
    c[ImGuiCol_ScrollbarBg] = rgb(kSurface);
    c[ImGuiCol_ScrollbarGrab] = rgb(0x2D333C);
    c[ImGuiCol_CheckMark] = rgb(kAccent);
    c[ImGuiCol_SliderGrab] = rgb(kAccent, 0.85f);
    c[ImGuiCol_SliderGrabActive] = rgb(kAccent);
    c[ImGuiCol_Button] = rgb(kSurfaceHi);
    c[ImGuiCol_ButtonHovered] = rgb(0x2A3039);
    c[ImGuiCol_ButtonActive] = rgb(0x323945);
    c[ImGuiCol_Header] = rgb(kSurfaceHi);
    c[ImGuiCol_HeaderHovered] = rgb(0x2A3039);
    c[ImGuiCol_HeaderActive] = rgb(0x323945);
    c[ImGuiCol_Separator] = rgb(kBorder);
    c[ImGuiCol_PlotLines] = rgb(kAccent);
    c[ImGuiCol_PlotHistogram] = rgb(kAccent);
    c[ImGuiCol_TableBorderLight] = rgb(kBorder);
    c[ImGuiCol_TableBorderStrong] = rgb(kBorder);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.6f);

    s.FontSizeBase = 16.0f;
    s.FontScaleDpi = dpiScale;
    s.ScaleAllSizes(dpiScale);

    g_fonts.body = loadFont("segoeui.ttf", 16.0f);
    if (!g_fonts.body) g_fonts.body = ImGui::GetIO().Fonts->AddFontDefault();
    g_fonts.heading = loadFont("seguisb.ttf", 16.0f);
    if (!g_fonts.heading) g_fonts.heading = g_fonts.body;
    g_fonts.mono = loadFont("consola.ttf", 16.0f);
    if (!g_fonts.mono) g_fonts.mono = g_fonts.body;
    ImGui::GetIO().FontDefault = g_fonts.body;
    return g_fonts;
}

}  // namespace crvr::app::theme
