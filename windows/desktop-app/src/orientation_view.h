#pragma once

#include "crvr/common/quat.h"
#include "imgui.h"

namespace crvr::app {

// Dibuja un "visor" 3D orientado con q (convención OpenVR), visto desde detrás y algo por encima del usuario.
void drawOrientationView(const Quat& q, bool live, ImVec2 size);

}  // namespace crvr::app
