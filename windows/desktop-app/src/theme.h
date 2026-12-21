// Identidad visual compartida con la app Android (ver 02-arquitectura.md §8).
#pragma once

#include "imgui.h"

namespace crvr::app::theme {

inline ImVec4 rgb(unsigned hex, float a = 1.0f) {
    return ImVec4(((hex >> 16) & 0xFF) / 255.0f, ((hex >> 8) & 0xFF) / 255.0f, (hex & 0xFF) / 255.0f, a);
}

inline constexpr unsigned kBackground = 0x0E1013;
inline constexpr unsigned kSurface = 0x171A1F;
inline constexpr unsigned kSurfaceHi = 0x1F232A;
inline constexpr unsigned kBorder = 0x262A31;
inline constexpr unsigned kText = 0xE6E8EB;
inline constexpr unsigned kTextDim = 0x8A919C;
inline constexpr unsigned kAccent = 0x2EE6A6;
inline constexpr unsigned kWarning = 0xFFB547;
inline constexpr unsigned kError = 0xFF5C5C;
inline constexpr unsigned kInfo = 0x5AA9FF;

struct Fonts {
    ImFont* body = nullptr;
    ImFont* heading = nullptr;
    ImFont* mono = nullptr;
};

// Aplica estilo y carga fuentes del sistema (Segoe UI, Segoe UI Semibold, Consolas).
Fonts apply(float dpiScale);
const Fonts& fonts();

}  // namespace crvr::app::theme
