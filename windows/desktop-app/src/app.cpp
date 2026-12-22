#include "app.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>

#include "crvr/common/clock.h"
#include "crvr/common/log.h"
#include "crvr/common/process.h"
#include "crvr/common/quat.h"
#include "crvr/host/viewer_fov.h"
#include "crvr/video/gpu_device.h"
#include "imgui.h"
#include "orientation_view.h"
#include "theme.h"

namespace crvr::app {
namespace {

using namespace std::chrono_literals;

const char* kSourceKeys[] = {"gameRotationVector", "fusion", "fusionMag"};
const char* kSourceLabels[] = {"Game Rotation Vector (sensor hub, 200 Hz)", "Fusión propia giroscopio + acelerómetro",
                               "Fusión propia + magnetómetro"};

ImU32 u32(unsigned hex, float a = 1.0f) { return ImGui::ColorConvertFloat4ToU32(theme::rgb(hex, a)); }

void textDim(const std::string& s) {
    ImGui::PushStyleColor(ImGuiCol_Text, theme::rgb(theme::kTextDim));
    ImGui::TextWrapped("%s", s.c_str());
    ImGui::PopStyleColor();
}

void statusDot(unsigned color) {
    const float r = ImGui::GetFontSize() * 0.3f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetTextLineHeight();
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + r, p.y + h * 0.5f), r, u32(color));
    ImGui::Dummy(ImVec2(r * 2.0f, h));
    ImGui::SameLine();
}

bool beginCard(const char* id, const char* title) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f * ImGui::GetStyle().FontScaleDpi, 12.0f * ImGui::GetStyle().FontScaleDpi));
    const bool open = ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    ImGui::PopStyleVar();
    if (open && title) {
        ImGui::PushFont(theme::fonts().heading, 0.0f);
        ImGui::TextUnformatted(title);
        ImGui::PopFont();
        ImGui::Spacing();
    }
    return open;
}

void endCard() {
    ImGui::EndChild();
    ImGui::Spacing();
}

bool primaryButton(const char* label, ImVec2 size = ImVec2(-FLT_MIN, 0)) {
    ImGui::PushStyleColor(ImGuiCol_Button, theme::rgb(theme::kAccent, 0.90f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::rgb(theme::kAccent));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::rgb(0x25C48C));
    ImGui::PushStyleColor(ImGuiCol_Text, theme::rgb(theme::kBackground));
    const bool r = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    return r;
}

// Tabla clave / valor de dos columnas.
bool beginKv(const char* id) {
    return ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp);
}
void kv(const char* key, const std::string& value, unsigned color = theme::kText) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::PushStyleColor(ImGuiCol_Text, theme::rgb(theme::kTextDim));
    ImGui::TextUnformatted(key);
    ImGui::PopStyleColor();
    ImGui::TableSetColumnIndex(1);
    ImGui::PushFont(theme::fonts().mono, ImGui::GetStyle().FontSizeBase * 0.9f);
    ImGui::PushStyleColor(ImGuiCol_Text, theme::rgb(color));
    ImGui::TextWrapped("%s", value.c_str());
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

const char* thermalName(uint8_t s) {
    switch (s) {
        case 0: return "normal";
        case 1: return "leve";
        case 2: return "moderado";
        case 3: return "grave";
        case 4: return "crítico";
        case 5: return "emergencia";
        case 6: return "apagado";
        default: return "?";
    }
}

const char* codecName(proto::Codec c) {
    switch (c) {
        case proto::Codec::H264: return "H.264";
        case proto::Codec::Hevc: return "HEVC";
        case proto::Codec::Av1: return "AV1";
    }
    return "?";
}

std::string sensorText(uint8_t f) {
    std::string s;
    auto add = [&](bool on, const char* n) {
        if (!on) return;
        if (!s.empty()) s += ", ";
        s += n;
    };
    add(f & proto::kSensorGyro, "giroscopio");
    add(f & proto::kSensorAccel, "acelerómetro");
    add(f & proto::kSensorMag, "magnetómetro");
    add(f & proto::kSensorGameRotationVector, "game rotation vector");
    add(f & proto::kSensorRotationVector, "rotation vector");
    return s.empty() ? "—" : s;
}

struct Resolution {
    uint16_t w, h;
    const char* label;
};
const Resolution kResolutions[] = {{1920, 1080, "1920×1080 (Performance)"},
                                   {2560, 1440, "2560×1440 (Balanced)"},
                                   {3840, 2160, "3840×2160 (Quality)"}};
const int kFrameRates[] = {60, 72, 90, 120};
const char* kFrameRateLabels[] = {"60 fps", "72 fps", "90 fps", "120 fps"};
const char* kCodecLabels[] = {"HEVC", "H.264"};

// ¿El teléfono declaró un decodificador para este modo? (PROTOCOL.md §6: el PC no puede pedir modos no declarados.)
bool phoneSupports(const proto::Hello& h, proto::Codec c, int w, int hgt, int fps) {
    for (const auto& d : h.decoders) {
        if (d.codec != c) continue;
        for (const auto& m : d.modes)
            if (m.width == w && m.height == hgt && m.maxFps >= fps) return true;
    }
    return false;
}

std::string nowStamp() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    return std::format("{:04}{:02}{:02}-{:02}{:02}{:02}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
}

// Resolución física del monitor principal (el que captura el modo escritorio).
std::pair<uint32_t, uint32_t> primaryDisplaySize() {
    DEVMODEW dm{};
    dm.dmSize = sizeof dm;
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmPelsWidth > 0 && dm.dmPelsHeight > 0)
        return {dm.dmPelsWidth, dm.dmPelsHeight};
    return {1920, 1080};
}

}  // namespace

// ------------------------------------------------------------------------------------------------
App::App(float dpiScale) : dpi_(dpiScale), settings_(appDataDir() / L"settings.ini") {
    settings_.load();
    {
        // Ruta de este ejecutable para el driver: si SteamVR arranca antes que la app (p. ej. lo lanza una web con
        // WebXR), el driver la abre en vez de rendirse.
        wchar_t exe[MAX_PATH] = {};
        if (GetModuleFileNameW(nullptr, exe, MAX_PATH) > 0) {
            std::ofstream f(appDataDir() / L"host-path.txt", std::ios::binary | std::ios::trunc);
            const auto u8 = std::filesystem::path(exe).u8string();
            f.write(reinterpret_cast<const char*>(u8.data()), static_cast<std::streamsize>(u8.size()));
        }
    }
    mode_ = settings_.get("mode", "usb") == "wifi" ? host::LinkMode::Wifi : host::LinkMode::Usb;
    autoStart_ = settings_.getBool("autostart", true);
    videoRes_ = std::clamp(std::stoi(settings_.get("video.res", "1")), 0, 2);
    videoFps_ = std::clamp(std::stoi(settings_.get("video.fps", "1")), 0, 3);
    videoCodec_ = std::clamp(std::stoi(settings_.get("video.codec", "0")), 0, 1);
    videoBitrateMbps_ = std::clamp(std::stoi(settings_.get("video.mbps", "40")), 5, 70);
    videoPreset_ = std::clamp(std::stoi(settings_.get("video.preset", "1")), 1, 7);
    videoWorldLocked_ = settings_.getBool("video.worldLocked", true);
    videoFromSteamVR_ = settings_.getBool("video.steamvr", true);
    videoFromDesktop_ = settings_.getBool("video.desktop", false);
    ipdMm_ = std::clamp(static_cast<float>(settings_.getNumber("viewer.ipdMm", 63.0)), 50.0f, 80.0f);
    // desktop.mode: 0 habitación, 1 fija delante (visor de dron), 2 realidad aumentada. Antes solo existía desktop.ar.
    desktopMode_ = static_cast<video::DesktopMode>(std::clamp(
        static_cast<int>(settings_.getNumber("desktop.mode", settings_.getBool("desktop.ar", false) ? 2 : 0)), 0,
        video::kDesktopModeCount - 1));
    loadDesktopSettings();
    desktop_.setHeadLocked(desktopMode_ == video::DesktopMode::Fixed);
    {
        const auto [w, h] = primaryDisplaySize();
        desktopAspect_ = static_cast<float>(h) / static_cast<float>(w);
    }
    {
        ButtonBinding b;
        b.deviceGuid = settings_.get("recenter.device", "");
        b.deviceName = settings_.get("recenter.deviceName", "");
        try {
            b.button = std::stoi(settings_.get("recenter.button", "-1"));
        } catch (...) {
            b.button = -1;
        }
        buttons_.setBinding(b);
        buttons_.start();
    }
    loadPresets();
    identity_ = host::loadOrCreateIdentity();
    steam_ = detectSteam();
    localIps_ = net::localIPv4Addresses();
    logInfo("Cardboard Racing VR PC iniciado (host {}, GPU {})", identity_.hostName, gpu_.available() ? gpu_.name() : "sin NVML");
    if (autoStart_) startServer();
}

App::~App() {
    buttons_.stop();
    stopServer();
}

// ------------------------------------------------------------------------------------------------
// Modo escritorio
void App::loadDesktopSettings() {
    video::DesktopSettings d;
    auto num = [&](const char* k, float def, float lo, float hi) {
        return std::clamp(static_cast<float>(settings_.getNumber(k, def)), lo, hi);
    };
    auto geometry = [&](video::DesktopMode m, const char* kWidth, const char* kCurv, const char* kDist) {
        video::ScreenGeometry g = video::defaultGeometry(m);
        g.widthDeg = num(kWidth, g.widthDeg, 40, 140);
        g.curvature = num(kCurv, g.curvature, 0, 1);
        g.distanceM = num(kDist, g.distanceM, 0.6f, 4);
        return g;
    };
    // Habitación y realidad aumentada comparten las claves de siempre; la pantalla fija delante tiene las suyas.
    roomGeometry_ = geometry(video::DesktopMode::Room, "desktop.widthDeg", "desktop.curvature", "desktop.distance");
    fixedGeometry_ =
        geometry(video::DesktopMode::Fixed, "desktop.fixedWidthDeg", "desktop.fixedCurvature", "desktop.fixedDistance");
    d.geometry = modeGeometry();
    d.headMouse = settings_.getBool("desktop.headMouse", true);
    arCameras_ = std::clamp(static_cast<int>(num("desktop.arCameras", 0, 0, 2)), 0, 2);
    arDepth_ = settings_.getBool("desktop.arDepth", true);
    d.mouse.gainLeft = num("desktop.gainLeft", 1, 0.1f, 5);
    d.mouse.gainRight = num("desktop.gainRight", 1, 0.1f, 5);
    d.mouse.gainUp = num("desktop.gainUp", 1, 0.1f, 5);
    d.mouse.gainDown = num("desktop.gainDown", 1, 0.1f, 5);
    d.mouse.limitLeft = num("desktop.limitLeft", d.mouse.limitLeft, 0, 90);
    d.mouse.limitRight = num("desktop.limitRight", d.mouse.limitRight, 0, 90);
    d.mouse.limitUp = num("desktop.limitUp", d.mouse.limitUp, 0, 90);
    d.mouse.limitDown = num("desktop.limitDown", d.mouse.limitDown, 0, 90);
    d.ipdM = ipdMm_ / 1000.0f;
    desktop_.setSettings(d);
}

void App::saveDesktopSettings(const video::DesktopSettings& d) {
    modeGeometry() = d.geometry;  // d.geometry es la del modo actual
    settings_.setNumber("desktop.widthDeg", roomGeometry_.widthDeg);
    settings_.setNumber("desktop.curvature", roomGeometry_.curvature);
    settings_.setNumber("desktop.distance", roomGeometry_.distanceM);
    settings_.setNumber("desktop.fixedWidthDeg", fixedGeometry_.widthDeg);
    settings_.setNumber("desktop.fixedCurvature", fixedGeometry_.curvature);
    settings_.setNumber("desktop.fixedDistance", fixedGeometry_.distanceM);
    settings_.setBool("desktop.headMouse", d.headMouse);
    settings_.setNumber("desktop.gainLeft", d.mouse.gainLeft);
    settings_.setNumber("desktop.gainRight", d.mouse.gainRight);
    settings_.setNumber("desktop.gainUp", d.mouse.gainUp);
    settings_.setNumber("desktop.gainDown", d.mouse.gainDown);
    settings_.setNumber("desktop.limitLeft", d.mouse.limitLeft);
    settings_.setNumber("desktop.limitRight", d.mouse.limitRight);
    settings_.setNumber("desktop.limitUp", d.mouse.limitUp);
    settings_.setNumber("desktop.limitDown", d.mouse.limitDown);
    settings_.save();
}

void App::setDesktopMode(video::DesktopMode m) {
    if (m == desktopMode_) return;
    desktopMode_ = m;
    settings_.setNumber("desktop.mode", static_cast<int>(m));
    settings_.setBool("desktop.ar", m == video::DesktopMode::Ar);  // lo que leían las versiones anteriores
    settings_.save();
    video::DesktopSettings d = desktop_.settings();
    d.geometry = modeGeometry();
    desktop_.setSettings(d);
    desktop_.setHeadLocked(m == video::DesktopMode::Fixed);
    if (desktop_.status().active) startVideo();  // cambia el formato del stream
}

void App::drawDesktop(const host::HostSnapshot& s) {
    if (!beginCard("##desktop", "Escritorio en el visor")) return endCard();

    // Dónde se ve la pantalla (va primero: cambia el resto de la tarjeta)
    int mode = static_cast<int>(desktopMode_);
    bool modeChanged = ImGui::RadioButton("Fija en la habitación", &mode, 0);
    ImGui::SetItemTooltip("La pantalla queda quieta en el espacio y la recorres girando la cabeza. El ratón puede seguir "
                          "a la cabeza.");
    ImGui::SameLine();
    modeChanged |= ImGui::RadioButton("Fija delante (visor de dron)", &mode, 1);
    ImGui::SetItemTooltip("La pantalla va pegada a la vista, como en unas gafas FPV: siempre en el mismo sitio delante de "
                          "tus ojos aunque gires la cabeza. El ratón es el tuyo; la cabeza no mueve nada.");
    ImGui::SameLine();
    modeChanged |= ImGui::RadioButton("Realidad aumentada", &mode, 2);
    ImGui::SetItemTooltip("El PC envía el escritorio plano y el teléfono lo dibuja sobre la imagen de su cámara trasera, "
                          "fijo en la habitación (ARCore: también sigue tus movimientos, no solo el giro). "
                          "El visor no debe tapar la cámara.");
    if (modeChanged) setDesktopMode(static_cast<video::DesktopMode>(mode));
    const bool fixed = desktopMode_ == video::DesktopMode::Fixed;

    video::DesktopSettings d = desktop_.settings();
    const auto st = desktop_.status();
    bool changed = false;

    // Estado y atajos
    statusDot(st.active ? (st.headMouse || st.handMouse || fixed ? theme::kAccent : theme::kWarning) : theme::kTextDim);
    if (!st.active)
        ImGui::TextUnformatted("Inactivo: pulsa \"Enviar el escritorio al teléfono\" en la tarjeta de vídeo.");
    else if (fixed)
        ImGui::TextUnformatted("Pantalla fija delante de los ojos: usa el ratón o el touchpad.");
    else if (st.handMouse)
        ImGui::TextUnformatted("La mano mueve el ratón (Ctrl+Alt+H para parar): el ratón por cabeza espera.");
    else if (st.headMouse)
        ImGui::TextUnformatted(std::format("Ratón por cabeza activo · cabeza {:+.0f}° / {:+.0f}° · cursor ({}, {})", st.head.yaw,
                                           st.head.pitch, st.cursorX, st.cursorY)
                                   .c_str());
    else
        ImGui::TextUnformatted("Ratón por cabeza en pausa: usa el ratón o el touchpad.");
    if (!fixed) {
        bool hm = d.headMouse;
        if (ImGui::Checkbox("Mover el ratón con la cabeza (Ctrl+Alt+M)", &hm)) {
            desktop_.setHeadMouse(hm);
            d.headMouse = hm;
            saveDesktopSettings(d);
        }
        ImGui::SameLine();
        if (ImGui::Button("Centrar (Ctrl+Alt+C)")) desktop_.center();
        ImGui::SetItemTooltip("Mira al frente y pulsa: la pantalla se coloca delante y el cursor vuelve al centro. "
                              "El botón de recentrado del volante también sirve.");
    }
    if (desktopMode_ == video::DesktopMode::Ar) {
        ImGui::TextUnformatted("Cámaras del teléfono");
        ImGui::SetNextItemWidth(-FLT_MIN);
        static const char* kCameras[] = {"Las dos a la vez (6DoF y campo amplio)", "Solo la principal (6DoF)",
                                         "Solo la ultra gran angular (campo amplio, sin 6DoF)"};
        if (ImGui::Combo("##arcams", &arCameras_, kCameras, 3)) {
            settings_.setNumber("desktop.arCameras", arCameras_);
            settings_.save();
            sendNumber(proto::param::kArCameras, arCameras_);  // el teléfono reabre la cámara
        }
        ImGui::SetItemTooltip("6DoF: puedes acercarte y moverte alrededor de la pantalla. Con la ultra sola, la pantalla sigue el "
                              "giro de la cabeza pero no los desplazamientos; a cambio la imagen va más fluida y el teléfono "
                              "trabaja menos. Si tu teléfono no puede con las dos, usa solo la principal.");
        ImGui::BeginDisabled(arCameras_ != 0);
        if (ImGui::Checkbox("Relieve del fondo (profundidad)", &arDepth_)) {
            settings_.setBool("desktop.arDepth", arDepth_);
            settings_.save();
            sendBool(proto::param::kArDepth, arDepth_);
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("El teléfono calcula a qué distancia está cada cosa y cada ojo la ve desde su sitio. Necesita las "
                              "dos cámaras y un Snapdragon 8 Gen 3 (Galaxy S24). Quítalo si se calienta mucho.");
        if (st.active)
            for (const auto& p : s.phoneParams)
                if (p.key == proto::param::kStatsAr && !p.text.empty()) textDim(("Teléfono: " + p.text).c_str());
    }

    // Pantalla
    ImGui::SeparatorText("Pantalla virtual");
    ImGui::SetNextItemWidth(-FLT_MIN);
    changed |= ImGui::SliderFloat("##wdeg", &d.geometry.widthDeg, 40, 140, "tamaño %.0f° (ancho visto de frente)");
    ImGui::SetNextItemWidth(-FLT_MIN);
    float curvPct = d.geometry.curvature * 100.0f;
    if (ImGui::SliderFloat("##curv", &curvPct, 0, 100, "curvatura %.0f %%")) {
        d.geometry.curvature = curvPct / 100.0f;
        changed = true;
    }
    ImGui::SetItemTooltip("0 %% = plana. 100 %% = cilindro centrado en tus ojos (todo a la misma distancia). "
                          "Entre 15 y 35 %% da una concavidad leve.");
    ImGui::SetNextItemWidth(-FLT_MIN);
    changed |= ImGui::SliderFloat("##dist", &d.geometry.distanceM, 0.6f, 4.0f, "distancia %.1f m (profundidad estéreo)");

    // Pantalla fija delante: lo que queda fuera de las lentes no se puede mirar (la cabeza no la mueve).
    if (fixed) {
        if (auto t = host::viewerTangents(s, 0.0f)) {
            video::ScreenGeometry g = d.geometry;
            g.aspect = desktopAspect_;
            const float maxDeg = std::floor(video::maxFittingWidthDeg(g, d.ipdM, *t));
            if (maxDeg <= 0)
                textDim("Con esta distancia y curvatura la pantalla no cabe entera en tu visor.");
            else if (d.geometry.widthDeg <= maxDeg + 0.5f)
                textDim(std::format("Se ve entera en tu visor (cabe hasta unos {:.0f}°).", maxDeg).c_str());
            else {
                statusDot(theme::kWarning);
                ImGui::TextUnformatted(
                    std::format("Los bordes quedan fuera de las lentes: cabe entera hasta unos {:.0f}°.", maxDeg).c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Ajustar")) {
                    d.geometry.widthDeg = std::max(40.0f, maxDeg);
                    changed = true;
                }
                ImGui::SetItemTooltip("Pone el tamaño más grande con el que se ve la pantalla entera.");
            }
        }
    }

    // Ratón: ganancia y límite por eje y lado (no hay ratón por cabeza con la pantalla fija delante)
    if (!fixed) ImGui::SeparatorText("Ratón por cabeza: ganancia y límite por lado");
    if (!fixed && ImGui::BeginTable("##hm", 3, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Lado", ImGuiTableColumnFlags_WidthFixed, 80.0f * dpi_);
        ImGui::TableSetupColumn("Ganancia");
        ImGui::TableSetupColumn("Límite de giro");
        ImGui::TableHeadersRow();
        struct Row {
            const char* name;
            float* gain;
            float* limit;
        };
        Row rows[] = {{"Izquierda", &d.mouse.gainLeft, &d.mouse.limitLeft},
                      {"Derecha", &d.mouse.gainRight, &d.mouse.limitRight},
                      {"Arriba", &d.mouse.gainUp, &d.mouse.limitUp},
                      {"Abajo", &d.mouse.gainDown, &d.mouse.limitDown}};
        for (auto& r : rows) {
            ImGui::PushID(r.name);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(r.name);
            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(-FLT_MIN);
            changed |= ImGui::SliderFloat("##g", r.gain, 0.1f, 5.0f, "×%.2f", ImGuiSliderFlags_Logarithmic);
            ImGui::TableSetColumnIndex(2);
            ImGui::SetNextItemWidth(-FLT_MIN);
            changed |= ImGui::SliderFloat("##l", r.limit, 0.0f, 90.0f, "%.0f°");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (ImGui::Button("Valores por defecto")) {
        d.geometry = video::defaultGeometry(desktopMode_);  // solo la pantalla de este modo
        if (!fixed) d.mouse = video::HeadMouseConfig{};
        changed = true;
    }
    if (changed) {
        desktop_.setSettings(d);
        saveDesktopSettings(d);
        if (video::desktopFlat(desktopMode_)) sendDesktopGeometry();  // la dibuja el teléfono
    }
    switch (desktopMode_) {
        case video::DesktopMode::Fixed:
            textDim("Visor de dron: la pantalla queda siempre en el mismo sitio delante de tus ojos, gires la cabeza o no. "
                    "Elige un tamaño con el que la veas entera y la distancia que te resulte cómoda (cambia la "
                    "profundidad). El teléfono la dibuja a partir del escritorio a su resolución, sin cámara; no hace "
                    "falta centrar. Tamaño, curvatura y distancia se guardan aparte de los de los otros modos.");
            break;
        case video::DesktopMode::Ar:
            textDim("Realidad aumentada: la pantalla queda siempre fija en tu habitación (también al acercarte o moverte). "
                    "Con ganancia ×1 el cursor está donde miras; con más ganancia llegas a los bordes girando menos la "
                    "cabeza. Centrar recoloca la pantalla delante de ti. Con la cámara abierta el teléfono funciona a 60 Hz.");
            break;
        default:
            textDim("El cursor está siempre en el centro de tu vista. Ganancia ×1 = la pantalla queda fija en el espacio "
                    "(lo más natural); más ganancia = menos giro de cabeza para llegar al borde. Pasado el límite, el "
                    "cursor se detiene. Los clics, con tu ratón o touchpad.");
    }
    endCard();
}

void App::pollWheelButton(const host::HostSnapshot& s) {
    ButtonBinding learned;
    if (buttons_.takeLearned(&learned)) {
        buttons_.setBinding(learned);
        settings_.set("recenter.device", learned.deviceGuid);
        settings_.set("recenter.deviceName", learned.deviceName);
        settings_.set("recenter.button", std::to_string(learned.button));
        settings_.save();
        seenPresses_ = buttons_.presses();
        logInfo("Recentrado asignado a {} · botón {}", learned.deviceName, learned.button + 1);
    }
    const uint32_t p = buttons_.presses();
    if (p != seenPresses_) {
        seenPresses_ = p;
        if (server_ && s.state == host::SessionState::Connected) {
            // En modo escritorio solo se centra la pantalla (y el cursor): recentrar también el teléfono haría que la
            // referencia se tomara con la pose de antes del giro y la pantalla quedara desplazada.
            if (desktop_.status().active) desktop_.center();
            else server_->sendRecenter(0);
            lastWheelRecenter_ = std::chrono::steady_clock::now();
            logInfo("Recentrado desde el volante");
        }
    }
}

void App::drawWheelButton() {
    const ButtonBinding b = buttons_.binding();
    ImGui::Spacing();
    if (buttons_.learning()) {
        ImGui::TextUnformatted("Pulsa el botón del volante que quieras usar para recentrar…");
        ImGui::SameLine();
        if (ImGui::SmallButton("Cancelar")) buttons_.cancelLearn();
    } else {
        if (b.valid())
            ImGui::TextUnformatted(std::format("Botón de recentrado: {} · botón {}{}", b.deviceName, b.button + 1,
                                               buttons_.boundDevicePresent() ? "" : " (no conectado)")
                                       .c_str());
        else
            ImGui::TextUnformatted("Botón de recentrado: sin asignar");
        ImGui::SameLine();
        if (ImGui::SmallButton(b.valid() ? "Cambiar" : "Asignar botón del volante")) buttons_.beginLearn();
        if (b.valid()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Quitar")) {
                buttons_.setBinding({});
                settings_.set("recenter.device", "");
                settings_.set("recenter.deviceName", "");
                settings_.set("recenter.button", "-1");
                settings_.save();
            }
        }
    }
    const auto since = std::chrono::steady_clock::now() - lastWheelRecenter_;
    if (lastWheelRecenter_.time_since_epoch().count() != 0 && since < std::chrono::seconds(3)) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.45f, 1.0f), "Recentrado");
    }
    const auto names = buttons_.deviceNames();
    if (names.empty()) textDim("No se detecta ningún volante o mando.");
}

void App::startServer() {
    stopServer();
    host::HostConfig cfg;
    cfg.mode = mode_;
    cfg.hostId = identity_.hostId;
    cfg.hostName = identity_.hostName;
    cfg.pairingFile = identity_.pairingFile;
    server_ = std::make_unique<host::HostServer>(cfg);
    server_->setKeyframeCallback([this] { streamer_.requestKeyframe(); });
    // Cada muestra de tracking va también al driver de SteamVR (si está cargado).
    if (!bridge_.running()) {
        std::string berr;
        if (!bridge_.start(&berr)) logWarn("IPC con SteamVR no disponible: {}", berr);
    }
    server_->setTrackingCallback([this](const proto::Tracking& t, uint64_t, std::optional<uint64_t> samplePc) {
        bridge_.publishPose(t, samplePc.value_or(0));
        // Solo actúa con el vídeo en modo escritorio.
        desktop_.onPose(t.orientation.data(), (t.flags & proto::kTrackingRecentered) != 0);
    });
    startError_.clear();
    if (!server_->start(&startError_)) server_.reset();
}

void App::stopServer() {
    stopVideo();
    if (server_) {
        server_->stop();
        server_.reset();
    }
}

void App::setMode(host::LinkMode m) {
    if (m == mode_) return;
    const bool wasRunning = server_ && server_->running();
    mode_ = m;
    settings_.set("mode", m == host::LinkMode::Wifi ? "wifi" : "usb");
    settings_.save();
    if (wasRunning) startServer();
}

void App::sendNumber(const char* key, double v) {
    if (server_) server_->sendParam(proto::SetParam::ofNumber(key, v));
}

void App::sendBool(const char* key, bool v) {
    if (server_) server_->sendParam(proto::SetParam::ofBool(key, v));
}

void App::startVideo() {
    stopVideo();
    if (!server_) return;
    video::StreamSettings vs;
    const auto& r = kResolutions[videoRes_];
    vs.encoder.width = r.w;
    vs.encoder.height = r.h;
    vs.encoder.fps = static_cast<uint32_t>(kFrameRates[videoFps_]);
    vs.encoder.codec = videoCodec_ == 1 ? proto::Codec::H264 : proto::Codec::Hevc;
    vs.encoder.bitrateKbps = static_cast<uint32_t>(videoBitrateMbps_) * 1000;
    vs.encoder.preset = videoPreset_;
    vs.worldLocked = videoWorldLocked_;
    const auto snap = server_->snapshot();
    if (auto t = host::viewerTangents(snap)) {
        vs.tanLeftEye = (*t)[0];
        vs.tanRightEye = (*t)[1];
    }
    uint32_t streamW = r.w, streamH = r.h;
    if (videoFromDesktop_) {
        vs.fromDesktop = true;
        vs.desktopMode = desktopMode_;
        streamer_.setDesktop(&desktop_);
        auto [w, h] = primaryDisplaySize();
        desktopAspect_ = static_cast<float>(h) / static_cast<float>(w);
        if (video::desktopFlat(desktopMode_)) {
            // Fija delante y realidad aumentada: el escritorio a su resolución física (máx. 3840 de ancho), sin estéreo.
            if (w > 3840) {
                h = h * 3840 / w;
                w = 3840;
            }
            streamW = vs.encoder.width = w & ~1u;
            streamH = vs.encoder.height = h & ~1u;
        }
    } else if (videoFromSteamVR_) {
        vs.fromSteamVR = true;
        streamer_.setIpc(&bridge_.mapping());
        publishDriverConfig(snap);
    }

    proto::StreamConfig sc;
    sc.overscan = host::kDefaultOverscan;
    sc.configId = ++videoConfigId_;
    sc.codec = vs.encoder.codec;
    sc.videoTransport = 1;
    sc.streamWidth = static_cast<uint16_t>(streamW);
    sc.streamHeight = static_cast<uint16_t>(streamH);
    sc.fps = static_cast<uint16_t>(vs.encoder.fps);
    sc.bitrateKbps = vs.encoder.bitrateKbps;
    for (int e = 0; e < 2; ++e) {
        const auto& t = e == 0 ? vs.tanLeftEye : vs.tanRightEye;
        sc.eyeFov[static_cast<size_t>(e)] = {std::atan(t[0]), std::atan(t[1]), std::atan(t[2]), std::atan(t[3])};
    }
    // Modos planos (layout 1 y 2): eyeFov[0] lleva la geometría de la pantalla (PROTOCOL.md, STREAM_CONFIG). Va después
    // del FOV para que no la pise. Los cambios en vivo van por SET_PARAM.
    if (vs.fromDesktop) video::applyDesktopLayout(sc, vs.desktopMode, desktop_.settings().geometry);
    host::HostServer* srv = server_.get();
    streamer_.setPoseProvider([srv]() -> std::optional<video::LatestPose> {
        video::LatestPose p;
        if (!srv->latestPose(p.sample, p.samplePcNs)) return std::nullopt;
        return p;
    });
    streamer_.setPcToPhone([srv](uint64_t pc) { return srv->pcToPhone(pc); });
    streamer_.setSink([srv](const proto::VideoFrameHeader& h, std::span<const uint8_t> b) { return srv->sendVideoFrame(h, b); });
    videoError_.clear();
    // Realidad aumentada: el centrado (botón, volante, Ctrl+Alt+C) lo hace el teléfono para que la pantalla que dibuja
    // y la referencia del ratón cambien con la misma muestra.
    // Pantalla fija delante: no hay nada que centrar (la cabeza no la mueve).
    const bool ar = vs.fromDesktop && vs.desktopMode == video::DesktopMode::Ar;
    if (ar) desktop_.setCenterHandler([srv] { srv->sendRecenter(0); });
    else desktop_.setCenterHandler(nullptr);
    if (!streamer_.start(vs, &videoError_)) return;
    if (ar) {
        sendNumber(proto::param::kArCameras, arCameras_);  // antes de que el teléfono abra la cámara
        sendBool(proto::param::kArDepth, arDepth_);
    }
    server_->setStreamConfig(sc);
    if (ar) desktop_.center();  // punto de partida común: delante de donde mira ahora
}

// Geometría de la pantalla virtual para el teléfono (pantalla fija delante y realidad aumentada: la dibuja él).
void App::sendDesktopGeometry() {
    const auto g = desktop_.settings().geometry;
    sendNumber("desktop.widthDeg", g.widthDeg);
    sendNumber("desktop.curvature", g.curvature);
    sendNumber("desktop.distance", g.distanceM);
}

// Configuración del visor virtual que leerá el driver al activarse (resolución por ojo, fps, FOV del visor + margen).
void App::publishDriverConfig(const host::HostSnapshot& s) {
    if (!bridge_.running()) return;
    ipc::Config c;
    const auto& r = kResolutions[videoRes_];
    c.eyeWidth = r.w / 2u;
    c.eyeHeight = r.h;
    c.fps = static_cast<uint32_t>(kFrameRates[videoFps_]);
    video::StreamSettings def;
    std::array<float, 4> tl = def.tanLeftEye, tr = def.tanRightEye;
    if (auto t = host::viewerTangents(s)) {
        tl = (*t)[0];
        tr = (*t)[1];
    }
    for (int k = 0; k < 4; ++k) {
        c.tan[0][k] = tl[static_cast<size_t>(k)];
        c.tan[1][k] = tr[static_cast<size_t>(k)];
    }
    if (gpuLuid_ == 0 && !gpuLuidTried_) {
        gpuLuidTried_ = true;  // crear un dispositivo D3D11 es caro: solo un intento
        if (auto g = video::createNvidiaDevice(nullptr))
            gpuLuid_ = (static_cast<uint64_t>(static_cast<uint32_t>(g->luid.HighPart)) << 32) | g->luid.LowPart;
    }
    c.adapterLuid = gpuLuid_;
    c.ipdMeters = ipdMm_ / 1000.0f;
    bridge_.setConfig(c);
    bridge_.setPhoneConnected(s.state == host::SessionState::Connected);
}

void App::stopVideo() {
    streamer_.stop();
    if (server_) server_->setStreamConfig(std::nullopt);
}

// El teléfono es la autoridad: los controles reflejan lo que informa, salvo mientras se arrastran.
void App::syncFromPhone(const host::HostSnapshot& s) {
    if (ImGui::IsAnyItemActive()) return;
    for (const auto& p : s.phoneParams) {
        using namespace proto::param;
        if (p.key == kTrackingSource) {
            for (int i = 0; i < 3; ++i)
                if (p.text == kSourceKeys[i]) source_ = i;
        } else if (p.key == kSensitivityYaw) sensYaw_ = static_cast<float>(p.number);
        else if (p.key == kSensitivityPitch) sensPitch_ = static_cast<float>(p.number);
        else if (p.key == kSensitivityRoll) sensRoll_ = static_cast<float>(p.number);
        else if (p.key == kInvertYaw) invYaw_ = p.flag;
        else if (p.key == kInvertPitch) invPitch_ = p.flag;
        else if (p.key == kInvertRoll) invRoll_ = p.flag;
        else if (p.key == kSmoothing) smoothing_ = static_cast<float>(p.number);
        else if (p.key == kCalibrated) calibrated_ = p.flag;
        else if (p.key == kViewerProfile) viewerProfile_ = p.text == "v1" ? 1 : p.text == "flat" ? 2 : p.text == "custom" ? 3 : 0;
        else if (p.key == kViewerInterLensMm) interLensMm_ = static_cast<float>(p.number);
        else if (p.key == kViewerScreenToLensMm) screenToLensMm_ = static_cast<float>(p.number);
        else if (p.key == kViewerTrayToLensMm) trayToLensMm_ = static_cast<float>(p.number);
        else if (p.key == kViewerK1) k1_ = static_cast<float>(p.number);
        else if (p.key == kViewerK2) k2_ = static_cast<float>(p.number);
        else if (p.key == kViewerReprojection) reprojection_ = p.flag;
        else if (p.key == kViewerCalibration) calibration_ = p.flag;
    }
    syncedSession_ = s.sessionId;
}

// ------------------------------------------------------------------------------------------------
// Lógica sin interfaz: corre también con la ventana minimizada (main.cpp la llama aunque no se dibuje).
host::HostSnapshot App::tick() {
    const auto now = std::chrono::steady_clock::now();
    const bool running = server_ && server_->running();
    adb_.setReverseWanted(running && mode_ == host::LinkMode::Usb);
    const host::HostSnapshot snap = running ? server_->snapshot() : host::HostSnapshot{};
    pollWheelButton(snap);
    autoStartSteamVrVideo(snap);
    // El driver lee la configuración al activarse: se mantiene publicada aunque no haya vídeo en marcha.
    if (running && now - lastConfigPublish_ > 1s && !streamer_.running()) {
        publishDriverConfig(snap);
        lastConfigPublish_ = now;
    }
    return snap;
}

void App::frame() {
    const auto now = std::chrono::steady_clock::now();
    if (now - lastGpuPoll_ > 1s) {
        gpu_.poll();
        lastGpuPoll_ = now;
    }
    if (now - lastIpRefresh_ > 5s) {
        localIps_ = net::localIPv4Addresses();
        lastIpRefresh_ = now;
    }
    const host::HostSnapshot snap = tick();
    const AdbStatus adb = adb_.status();
    syncFromPhone(snap);

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("##main", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    drawHeader(snap);

    if (ImGui::BeginTable("##columns", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoPadOuterX)) {
        ImGui::TableSetupColumn("izquierda", ImGuiTableColumnFlags_WidthFixed, 350.0f * dpi_);
        ImGui::TableSetupColumn("centro", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("derecha", ImGuiTableColumnFlags_WidthFixed, 370.0f * dpi_);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        ImGui::BeginChild("##left", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
        drawConnection(snap, adb);
        drawPhoneInfo(snap);
        drawLaunchers();
        ImGui::EndChild();

        ImGui::TableSetColumnIndex(1);
        ImGui::BeginChild("##center", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
        drawOrientation(snap);
        drawVideo(snap);
        if (videoFromDesktop_) drawDesktop(snap);
        drawViewer(snap);
        drawAdvanced(snap);
        ImGui::EndChild();

        ImGui::TableSetColumnIndex(2);
        ImGui::BeginChild("##right", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
        drawStats(snap);
        drawTrackingSettings(snap);
        drawPhoneStatus(snap);
        drawPcStatus();
        ImGui::EndChild();
        ImGui::EndTable();
    }
    drawPairingModal(snap);
    drawCalibrationWizard(snap);
    ImGui::End();
}

void App::drawHeader(const host::HostSnapshot& s) {
    ImGui::PushFont(theme::fonts().heading, ImGui::GetStyle().FontSizeBase * 1.35f);
    ImGui::TextUnformatted("CARDBOARD RACING VR");
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, theme::rgb(theme::kTextDim));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("PC · Fase 3: tracking 3DoF + vídeo");
    ImGui::PopStyleColor();

    // Estado general a la derecha
    unsigned color = theme::kTextDim;
    std::string text = "Servidor detenido";
    const bool live = s.hasTracking && s.lastTrackingAgeMs < 500;
    if (server_ && server_->running()) {
        switch (s.state) {
            case host::SessionState::Listening: color = theme::kWarning; text = "Esperando al teléfono"; break;
            case host::SessionState::AwaitingPairing: color = theme::kWarning; text = "Emparejamiento pendiente"; break;
            case host::SessionState::Connected:
                color = live ? theme::kAccent : theme::kWarning;
                text = live ? std::format("Tracking en vivo · {:.0f} Hz", s.stats.rateHz) : "Conectado · sin tracking";
                break;
            default: break;
        }
    }
    const float w = ImGui::CalcTextSize(text.c_str()).x + ImGui::GetFontSize() * 1.6f;
    ImGui::SameLine(ImGui::GetContentRegionMax().x - w);
    ImGui::AlignTextToFramePadding();
    statusDot(color);
    ImGui::TextUnformatted(text.c_str());
    ImGui::Separator();
    ImGui::Spacing();
}

void App::drawConnection(const host::HostSnapshot& s, const AdbStatus& adb) {
    if (!beginCard("##conn", "Conexión")) return endCard();
    const bool running = server_ && server_->running();

    int mode = mode_ == host::LinkMode::Usb ? 0 : 1;
    if (ImGui::RadioButton("USB (adb)", &mode, 0)) setMode(host::LinkMode::Usb);
    ImGui::SameLine();
    if (ImGui::RadioButton("Wi-Fi", &mode, 1)) setMode(host::LinkMode::Wifi);

    if (running) {
        if (ImGui::Button("Detener servidor", ImVec2(-FLT_MIN, 0))) stopServer();
    } else if (primaryButton("Iniciar servidor")) {
        startServer();
    }
    if (ImGui::Checkbox("Iniciar al abrir la aplicación", &autoStart_)) {
        settings_.setBool("autostart", autoStart_);
        settings_.save();
    }
    if (!startError_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::rgb(theme::kError));
        ImGui::TextWrapped("No se pudo iniciar: %s", startError_.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Spacing();

    if (beginKv("##connkv")) {
        kv("Servidor", running ? host::stateName(s.state) : "detenido",
           running ? (s.state == host::SessionState::Connected ? theme::kAccent : theme::kWarning) : theme::kTextDim);
        if (running) {
            kv("Puertos", std::format("control {} · tracking {}", s.controlPort, s.trackingPort));
            if (!s.controlPeer.empty()) kv("Teléfono en", s.controlPeer);
            if (s.trackingBound) kv("Canal tracking", std::format("{} {}", s.trackingOverUdp ? "UDP" : "TCP", s.trackingPeer));
        }
        ImGui::EndTable();
    }

    if (mode_ == host::LinkMode::Usb) {
        ImGui::SeparatorText("USB");
        statusDot(adb.reverseOk ? theme::kAccent : (adb.serial.empty() ? theme::kError : theme::kWarning));
        ImGui::TextWrapped("%s", adb.message.empty() ? "Comprobando adb..." : adb.message.c_str());
        if (!adb.serial.empty()) textDim(std::format("{} · {}", adb.model, adb.serial));
        ImGui::BeginDisabled(adb.serial.empty());
        if (ImGui::Button("Abrir la app en el teléfono", ImVec2(-FLT_MIN, 0))) adb_.requestStartPhoneApp();
        ImGui::EndDisabled();
        textDim("Requiere la depuración USB activada. Funciona con cables USB-C a USB-C y USB-A a USB-C.");
    } else {
        ImGui::SeparatorText("Wi-Fi");
        textDim("En el teléfono elige Wi-Fi: el PC se descubre solo. Si no aparece, escribe una de estas IP:");
        for (const auto& a : localIps_) {
            ImGui::PushFont(theme::fonts().mono, 0.0f);
            ImGui::TextUnformatted(a.ip.c_str());
            ImGui::PopFont();
            ImGui::SameLine();
            textDim(a.adapter);
        }
        textDim("La primera vez, Windows pedirá permiso en el firewall: permite solo redes privadas.");
    }
    endCard();
}

void App::drawPhoneInfo(const host::HostSnapshot& s) {
    if (!beginCard("##phone", "Teléfono")) return endCard();
    if (!s.helloValid) {
        textDim("Sin teléfono conectado. Abre Cardboard Racing VR Mobile en el teléfono.");
        return endCard();
    }
    const auto& h = s.hello;
    if (beginKv("##phonekv")) {
        kv("Modelo", h.deviceModel);
        kv("App", h.appVersion);
        kv("Pantalla", std::format("{} × {} px", h.displayWidthPx, h.displayHeightPx));
        std::string rates;
        for (float r : h.refreshRates) rates += std::format("{}{:.0f}", rates.empty() ? "" : " / ", r);
        kv("Refresco", rates.empty() ? "—" : rates + " Hz");
        kv("Sensores", sensorText(h.sensorFlags));
        kv("Giroscopio máx.", std::format("{} Hz", h.maxSensorRateHz));
        const char* transport = h.transport == proto::Transport::UsbAdb ? "USB (adb)"
                                : h.transport == proto::Transport::Wifi  ? "Wi-Fi"
                                                                         : "Anclaje USB";
        kv("Transporte", transport);
        ImGui::EndTable();
    }
    if (!h.decoders.empty()) {
        ImGui::SeparatorText("Decodificadores de vídeo");
        for (const auto& d : h.decoders) {
            std::string modes;
            for (const auto& m : d.modes) modes += std::format("{}{}x{}@{}", modes.empty() ? "" : "  ", m.width, m.height, m.maxFps);
            ImGui::PushFont(theme::fonts().mono, 0.0f);
            ImGui::TextWrapped("%s %s%s", codecName(d.codec), d.name.c_str(), d.lowLatency ? "  [baja latencia]" : "");
            ImGui::PopFont();
            if (!modes.empty()) textDim(modes);
        }
    }
    endCard();
}

void App::drawLaunchers() {
    if (!beginCard("##launch", "Simuladores")) return endCard();
    ImGui::BeginDisabled(!steam_.steamVr);
    if (ImGui::Button("Iniciar SteamVR", ImVec2(-FLT_MIN, 0))) launchSteamApp(kAppSteamVR);
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!steam_.assettoCorsa);
    if (ImGui::Button("Iniciar Assetto Corsa", ImVec2(-FLT_MIN, 0))) launchSteamApp(kAppAssettoCorsa);
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!steam_.acc);
    if (ImGui::Button(steam_.acc ? "Iniciar Assetto Corsa Competizione" : "ACC no instalado", ImVec2(-FLT_MIN, 0)))
        launchSteamApp(kAppACC);
    ImGui::EndDisabled();

    // Minecraft Java con el mod Vivecraft (CurseForge): usa SteamVR, así que ve el teléfono como cualquier juego.
    const auto now = std::chrono::steady_clock::now();
    if (now - lastMcRefresh_ > std::chrono::seconds(10)) {
        mc_ = detectMinecraft();
        lastMcRefresh_ = now;
    }
    ImGui::BeginDisabled(mc_.curseforgeExe.empty());
    if (ImGui::Button(mc_.curseforgeExe.empty() ? "CurseForge no instalado" : "Minecraft VR: abrir CurseForge", ImVec2(-FLT_MIN, 0)))
        launchCurseForge(mc_);
    ImGui::EndDisabled();
    if (!mc_.curseforgeExe.empty()) {
        if (mc_.withVivecraft() == 0) {
            textDim("Ninguna instancia tiene Vivecraft. En CurseForge: crea un perfil (p. ej. 1.21.1 NeoForge) y añade el "
                    "mod \"Vivecraft\".");
        } else {
            for (const auto& i : mc_.instances)
                if (!i.vivecraftJar.empty()) textDim(std::format("VR listo: {} ({} {})", i.name, i.version, i.loader));
        }
        ImGui::SetItemTooltip("Orden: SteamVR y \"Enviar SteamVR al teléfono\" primero; luego Jugar en CurseForge. Sin mandos, "
                              "usa el modo sentado de Vivecraft (teclado y ratón; la cabeza solo mira).");
    }
    textDim("Con SteamVR abierto y el vídeo en modo SteamVR, los juegos ven el teléfono como visor.");
    endCard();
}

void App::drawOrientation(const host::HostSnapshot& s) {
    if (!beginCard("##orient", "Orientación de la cabeza (3DoF)")) return endCard();
    const bool live = s.hasTracking && s.lastTrackingAgeMs < 500;
    const auto& o = s.lastTracking.orientation;
    const Quat q = s.hasTracking ? Quat{o[0], o[1], o[2], o[3]} : Quat{};
    const float width = ImGui::GetContentRegionAvail().x;
    drawOrientationView(q, live, ImVec2(width, std::clamp(width * 0.62f, 220.0f * dpi_, 520.0f * dpi_)));

    const auto e = toEulerYXZ(q);
    if (ImGui::BeginTable("##euler", 3, ImGuiTableFlags_SizingStretchSame)) {
        const char* names[] = {"YAW", "PITCH", "ROLL"};
        const float vals[] = {e.yaw * kRadToDeg, e.pitch * kRadToDeg, e.roll * kRadToDeg};
        ImGui::TableNextRow();
        for (int i = 0; i < 3; ++i) {
            ImGui::TableSetColumnIndex(i);
            textDim(names[i]);
            ImGui::PushFont(theme::fonts().mono, ImGui::GetStyle().FontSizeBase * 1.8f);
            ImGui::TextUnformatted(std::format("{:+6.1f}°", vals[i]).c_str());
            ImGui::PopFont();
        }
        ImGui::EndTable();
    }
    const bool connected = s.state == host::SessionState::Connected;
    ImGui::BeginDisabled(!connected);
    const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3.0f;
    if (primaryButton("Recentrar (yaw)", ImVec2(bw, 0))) server_->sendRecenter(0);
    ImGui::SameLine();
    if (ImGui::Button("Recentrar completo", ImVec2(bw, 0))) server_->sendRecenter(1);
    ImGui::SameLine();
    if (ImGui::Button("Calibrar giroscopio", ImVec2(bw, 0))) sendBool(proto::param::kCalibrate, true);
    ImGui::EndDisabled();
    drawWheelButton();
    textDim("Solo rotación: este sistema no mide la posición de la cabeza. Calibra con el teléfono quieto sobre la mesa.");
    endCard();
}

void App::drawAdvanced(const host::HostSnapshot& s) {
    if (!beginCard("##adv", nullptr)) return endCard();
    if (ImGui::CollapsingHeader("Avanzado: grabación y registro")) {
        const bool running = server_ && server_->running();
        ImGui::BeginDisabled(!running);
        if (!s.recording) {
            if (ImGui::Button("Grabar tracking en CSV")) {
                const auto path = appDataDir() / L"recordings" / widen(std::format("tracking-{}.csv", nowStamp()));
                std::string err;
                if (!server_->startRecording(path, &err)) logError("{}", err);
            }
        } else {
            if (ImGui::Button("Detener grabación")) server_->stopRecording();
            ImGui::SameLine();
            textDim(std::format("{} muestras · {}", s.recordedSamples, s.recordingPath));
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Abrir carpeta de datos")) {
            ShellExecuteW(nullptr, L"open", appDataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        ImGui::BeginChild("##log", ImVec2(0, 200.0f * dpi_), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
        ImGui::PushFont(theme::fonts().mono, ImGui::GetStyle().FontSizeBase * 0.85f);
        for (const auto& line : logRecent(200)) ImGui::TextUnformatted(line.c_str());
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f) ImGui::SetScrollHereY(1.0f);
        ImGui::PopFont();
        ImGui::EndChild();
    }
    endCard();
}

void App::drawStats(const host::HostSnapshot& s) {
    if (!beginCard("##stats", "Rendimiento del tracking")) return endCard();
    const auto& st = s.stats;
    const bool hasLat = st.latencyMs.count > 0;
    if (beginKv("##statskv")) {
        kv("Frecuencia", std::format("{:.0f} Hz", st.rateHz), st.rateHz >= 180 ? theme::kAccent : theme::kWarning);
        kv("Latencia IMU→PC", hasLat ? std::format("p50 {:.1f} · p95 {:.1f} · p99 {:.1f} ms", st.latencyMs.p50, st.latencyMs.p95, st.latencyMs.p99)
                                     : std::string("sincronizando reloj..."));
        kv("Llegadas p95", std::format("{:.2f} ms (hueco máx. {:.1f} ms)", st.arrivalIntervalMs.p95, st.maxArrivalGapMs));
        kv("Muestreo teléfono", st.sampleIntervalMs.count ? std::format("{:.2f} ms ≈ {:.0f} Hz", st.sampleIntervalMs.mean,
                                                                       st.sampleIntervalMs.mean > 0 ? 1000.0f / st.sampleIntervalMs.mean : 0.0f)
                                                          : std::string("—"));
        kv("RTT", s.clock.valid ? std::format("{:.2f} ms", nsToMs(s.clock.bestRttNs)) : std::string("—"));
        kv("Paquetes", std::format("{} (perdidos {})", st.packets, st.lost), st.lost ? theme::kWarning : theme::kText);
        if (s.hasTracking) {
            const uint32_t src = (s.lastTracking.flags & proto::kTrackingSourceMask) >> proto::kTrackingSourceShift;
            kv("Fuente", src < 3 ? kSourceLabels[src] : "fusión + magnetómetro");
        }
        ImGui::EndTable();
    }
    const float plotH = 54.0f * dpi_;
    if (!st.rateHistory.empty()) {
        ImGui::PlotLines("##rate", st.rateHistory.data(), static_cast<int>(st.rateHistory.size()), 0, "Hz (120 s)", 0.0f,
                         std::max(250.0f, *std::max_element(st.rateHistory.begin(), st.rateHistory.end()) * 1.1f),
                         ImVec2(-FLT_MIN, plotH));
    }
    if (!st.latencyHistory.empty() && hasLat) {
        ImGui::PlotLines("##lat", st.latencyHistory.data(), static_cast<int>(st.latencyHistory.size()), 0, "latencia p50 (ms)", 0.0f,
                         std::max(10.0f, *std::max_element(st.latencyHistory.begin(), st.latencyHistory.end()) * 1.2f),
                         ImVec2(-FLT_MIN, plotH));
    }
    endCard();
}

void App::drawTrackingSettings(const host::HostSnapshot& s) {
    if (!beginCard("##tset", "Ajustes de tracking (teléfono)")) return endCard();
    const bool connected = s.state == host::SessionState::Connected;
    ImGui::BeginDisabled(!connected);
    using namespace proto::param;
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::Combo("##source", &source_, kSourceLabels, 3) && server_)
        server_->sendParam(proto::SetParam::ofString(kTrackingSource, kSourceKeys[source_]));
    auto slider = [&](const char* label, float* v, const char* key) {
        ImGui::SetNextItemWidth(-90.0f * dpi_);
        if (ImGui::SliderFloat(label, v, 0.25f, 3.0f, "%.2f×", ImGuiSliderFlags_AlwaysClamp)) sendNumber(key, *v);
    };
    slider("Sens. yaw", &sensYaw_, kSensitivityYaw);
    slider("Sens. pitch", &sensPitch_, kSensitivityPitch);
    slider("Sens. roll", &sensRoll_, kSensitivityRoll);
    if (ImGui::Checkbox("Invertir yaw", &invYaw_)) sendBool(kInvertYaw, invYaw_);
    ImGui::SameLine();
    if (ImGui::Checkbox("pitch", &invPitch_)) sendBool(kInvertPitch, invPitch_);
    ImGui::SameLine();
    if (ImGui::Checkbox("roll", &invRoll_)) sendBool(kInvertRoll, invRoll_);
    ImGui::SetNextItemWidth(-90.0f * dpi_);
    if (ImGui::SliderFloat("Filtro", &smoothing_, 0.0f, 0.95f, smoothing_ <= 0.001f ? "desactivado" : "%.2f", ImGuiSliderFlags_AlwaysClamp))
        sendNumber(kSmoothing, smoothing_);
    ImGui::SetItemTooltip("Filtro de vibraciones adaptativo: suaviza los movimientos lentos y apenas afecta a los rápidos.");
    ImGui::EndDisabled();
    if (connected) {
        statusDot(calibrated_ ? theme::kAccent : theme::kWarning);
        ImGui::TextUnformatted(calibrated_ ? "Giroscopio calibrado" : "Giroscopio sin calibrar");
    } else {
        textDim("Disponible con el teléfono conectado. Los mismos ajustes están en la app del teléfono.");
    }
    endCard();
}

void App::drawPhoneStatus(const host::HostSnapshot& s) {
    if (!beginCard("##phonestat", "Estado del teléfono")) return endCard();
    if (!s.hasPhoneStats) {
        textDim("—");
        return endCard();
    }
    const auto& p = s.phoneStats;
    if (beginKv("##pskv")) {
        kv("Batería", std::format("{}%{}", p.batteryPercent, p.charging ? " · cargando" : ""));
        kv("Temperatura", std::format("{:.1f} °C", p.batteryTempC), p.batteryTempC >= 40.0f ? theme::kWarning : theme::kText);
        kv("Estado térmico", thermalName(p.thermalStatus), p.thermalStatus >= 2 ? theme::kWarning : theme::kText);
        ImGui::EndTable();
    }
    endCard();
}

void App::drawPcStatus() {
    if (!beginCard("##pcstat", "PC")) return endCard();
    if (beginKv("##pckv")) {
        if (gpu_.available()) {
            kv("GPU", gpu_.name());
            kv("Temperatura GPU", gpu_.temperatureC() >= 0 ? std::format("{} °C", gpu_.temperatureC()) : std::string("—"),
               gpu_.temperatureC() >= 85 ? theme::kWarning : theme::kText);
            kv("Uso GPU", gpu_.utilizationPct() >= 0 ? std::format("{}%", gpu_.utilizationPct()) : std::string("—"));
            kv("NVENC", gpu_.encoderPct() >= 0 ? std::format("{}%", gpu_.encoderPct()) : std::string("—"));
        } else {
            kv("GPU", "NVML no disponible");
        }
        kv("Equipo", identity_.hostName);
        ImGui::EndTable();
    }
    endCard();
}

void App::drawVideo(const host::HostSnapshot& s) {
    if (!beginCard("##video", "Vídeo de prueba (patrón estéreo → teléfono)")) return endCard();
    const bool running = streamer_.running();
    const auto vst = streamer_.stats();
    auto save = [&] {
        settings_.set("video.res", std::to_string(videoRes_));
        settings_.set("video.fps", std::to_string(videoFps_));
        settings_.set("video.codec", std::to_string(videoCodec_));
        settings_.set("video.mbps", std::to_string(videoBitrateMbps_));
        settings_.set("video.preset", std::to_string(videoPreset_));
        settings_.setBool("video.worldLocked", videoWorldLocked_);
        settings_.save();
    };

    ImGui::BeginDisabled(running);
    int source = videoFromDesktop_ ? 2 : videoFromSteamVR_ ? 1 : 0;
    bool changed = ImGui::RadioButton("SteamVR (juegos)", &source, 1);
    ImGui::SameLine();
    changed |= ImGui::RadioButton("Escritorio del PC", &source, 2);
    ImGui::SetItemTooltip("La pantalla del portátil en una pantalla virtual curva, con el ratón movido por la cabeza "
                          "(ajustes en la tarjeta \"Escritorio en el visor\").");
    ImGui::SameLine();
    changed |= ImGui::RadioButton("Patrón de prueba", &source, 0);
    if (changed) {
        videoFromSteamVR_ = source == 1;
        videoFromDesktop_ = source == 2;
        settings_.setBool("video.steamvr", videoFromSteamVR_);
        settings_.setBool("video.desktop", videoFromDesktop_);
        settings_.save();
    }
    const char* resLabels[] = {kResolutions[0].label, kResolutions[1].label, kResolutions[2].label};
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    ImGui::SetNextItemWidth(half);
    if (ImGui::Combo("##res", &videoRes_, resLabels, 3)) save();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(half * 0.5f - ImGui::GetStyle().ItemSpacing.x * 0.5f);
    if (ImGui::Combo("##fps", &videoFps_, kFrameRateLabels, 4)) save();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::Combo("##codec", &videoCodec_, kCodecLabels, 2)) save();
    ImGui::SetNextItemWidth(half);
    if (ImGui::SliderInt("##preset", &videoPreset_, 1, 4, "preset NVENC P%d")) save();
    ImGui::SetItemTooltip("P1 = mínima latencia (recomendado). P2–P4: algo más de calidad a cambio de más ms por frame.");
    ImGui::SameLine();
    if (ImGui::Checkbox("Rejilla fija al mundo", &videoWorldLocked_)) save();
    ImGui::SetItemTooltip("La rejilla gira con la orientación del teléfono: al mover la cabeza el mundo debe quedarse quieto.");
    ImGui::EndDisabled();
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::SliderInt("##mbps", &videoBitrateMbps_, 5, 70, "%d Mbps")) {
        save();
        if (running) streamer_.setBitrate(static_cast<uint32_t>(videoBitrateMbps_) * 1000);
    }

    const bool connected = s.state == host::SessionState::Connected;
    const auto& r = kResolutions[videoRes_];
    const auto codec = videoCodec_ == 1 ? proto::Codec::H264 : proto::Codec::Hevc;
    const bool supported = !s.helloValid || phoneSupports(s.hello, codec, r.w, r.h, kFrameRates[videoFps_]);
    if (!supported) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::rgb(theme::kWarning));
        ImGui::TextWrapped("El teléfono no declara un decodificador para este modo; elige otra resolución o fps.");
        ImGui::PopStyleColor();
    }
    if (running) {
        if (ImGui::Button("Detener vídeo", ImVec2(-FLT_MIN, 0))) {
            stopVideo();
            videoStoppedByUser_ = true;  // no se vuelve a arrancar solo hasta que se pulse Enviar
        }
    } else {
        ImGui::BeginDisabled(!server_ || !supported);
        if (primaryButton(videoFromDesktop_   ? "Enviar el escritorio al teléfono"
                          : videoFromSteamVR_ ? "Enviar SteamVR al teléfono"
                                              : "Enviar patrón de prueba al teléfono"))
        {
            videoStoppedByUser_ = false;
            startVideo();
        }
        ImGui::EndDisabled();
    }
    if (videoFromSteamVR_ && !videoFromDesktop_) {
        const auto d = bridge_.status();
        statusDot(d.driverLoaded ? theme::kAccent : theme::kWarning);
        ImGui::TextWrapped("%s", d.driverLoaded ? std::format("Driver de SteamVR activo · {} frames · {} poses", d.presents, d.poseUpdates).c_str()
                                                : "Driver de SteamVR no cargado: inicia SteamVR con esta app abierta.");
        ImGui::BeginDisabled(!d.driverLoaded);
        if (ImGui::Button("Abrir/cerrar el menú de SteamVR", ImVec2(-FLT_MIN, 0))) bridge_.pressSystemButton();
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Pulsa el botón de sistema de un mando virtual. SteamVR abre su menú al arrancar y lo cierra "
                              "solo el driver; usa este botón si vuelve a aparecer.");
        textDim("Orden: 1) teléfono conectado · 2) elige resolución/fps · 3) \"Iniciar SteamVR\" · 4) \"Enviar SteamVR al teléfono\". "
                "Si cambias resolución o fps, reinicia SteamVR.");
    }
    const std::string err = !videoError_.empty() ? videoError_ : (!vst.running ? vst.error : std::string());
    if (!err.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::rgb(theme::kError));
        ImGui::TextWrapped("%s", err.c_str());
        ImGui::PopStyleColor();
    }
    if (running || vst.framesEncoded > 0) {
        auto ms = [](const Summary& m) { return m.count ? std::format("{:.1f} / p95 {:.1f} ms", m.mean, m.p95) : std::string("—"); };
        double phone[11];
        const char* keys[] = {proto::param::kStatsVideoFps,     proto::param::kStatsVideoRecvMs,     proto::param::kStatsVideoRecvP95Ms,
                              proto::param::kStatsVideoDecodeMs, proto::param::kStatsVideoDecodeP95Ms, proto::param::kStatsVideoDisplayMs,
                              proto::param::kStatsVideoDisplayP95Ms, proto::param::kStatsVideoPoseMs, proto::param::kStatsVideoPoseP95Ms,
                              proto::param::kStatsVideoDropped, proto::param::kStatsVideoRecoveryMs};
        std::string decoderName;
        for (int i = 0; i < 11; ++i) phone[i] = -1;
        for (const auto& p : s.phoneParams) {
            for (int i = 0; i < 11; ++i)
                if (p.key == keys[i] && p.valueType == proto::SetParam::ValueType::Number) phone[i] = p.number;
            if (p.key == proto::param::kStatsVideoDecoder) decoderName = p.text;
        }
        auto pair = [&](int a, int b) { return phone[a] >= 0 ? std::format("{:.1f} / p95 {:.1f} ms", phone[a], phone[b]) : std::string("—"); };
        if (ImGui::BeginTable("##vidcols", 2, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::SeparatorText("PC");
            if (beginKv("##vpc")) {
                kv("Cadencia", std::format("{:.0f} fps · {:.1f} Mbps", vst.fps, vst.mbps));
                kv("GPU + NVENC", ms(vst.encodeMs));
                kv("Envío", ms(vst.sendMs));
                kv("Frame medio", vst.frameKB.count ? std::format("{:.0f} KB", vst.frameKB.mean) : std::string("—"));
                kv("Enviados", std::format("{} · sin canal {} · IDR {}", vst.framesSent, vst.framesNotSent, vst.idrFrames));
                kv("Canal", s.videoBound ? (s.streamAck && s.streamAck->result == 0 ? "aceptado por el teléfono" : "enlazado")
                                         : (connected ? "esperando al teléfono" : "sin teléfono"),
                   s.videoBound ? theme::kAccent : theme::kWarning);
                ImGui::EndTable();
            }
            ImGui::TableSetColumnIndex(1);
            ImGui::SeparatorText("Teléfono");
            if (beginKv("##vph")) {
                kv("Mostrados", phone[0] >= 0 ? std::format("{:.0f} fps", phone[0]) : std::string("—"));
                kv("PC→recibido", pair(1, 2));
                kv("Decodificación", pair(3, 4));
                kv("PC→entregado", pair(5, 6));
                kv("Pose→entregado", pair(7, 8));
                kv("Descartados", phone[9] >= 0 ? std::format("{:.0f}", phone[9]) : std::string("—"),
                   phone[9] > 0 ? theme::kWarning : theme::kText);
                if (!decoderName.empty()) kv("Decodificador", decoderName);
                ImGui::EndTable();
            }
            ImGui::EndTable();
        }
        textDim(std::format("GPU: {} · NVENC API del driver {}. \"Entregado\" = imagen entregada a la pantalla del "
                            "teléfono (la presentación real añade hasta un refresco). Sin lentes ni reproyección todavía: "
                            "llegan en la Fase 4.",
                            vst.gpuName.empty() ? "—" : vst.gpuName, vst.nvencApi.empty() ? "—" : vst.nvencApi));
    } else {
        textDim("Genera en la GPU un patrón estéreo (rejilla, horizonte, número de frame, un cuadrado por ojo), lo "
                "codifica con NVENC y lo envía al teléfono por USB. Sirve para medir el vídeo antes del driver de SteamVR.");
    }
    endCard();
}

void App::drawViewer(const host::HostSnapshot& s) {
    if (!beginCard("##viewer", "Visor (lentes y calibración)")) return endCard();
    const bool connected = s.state == host::SessionState::Connected;
    using namespace proto::param;
    ImGui::BeginDisabled(!connected);
    const char* profiles[] = {"Cardboard v2 (referencia)", "Cardboard v1 (referencia)", "Sin lentes (vista plana)", "Personalizado"};
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::Combo("##vprof", &viewerProfile_, profiles, 4) && server_ && viewerProfile_ < 3) {
        const char* keys[] = {"v2", "v1", "flat"};
        server_->sendParam(proto::SetParam::ofString(kViewerProfile, keys[viewerProfile_]));
    }
    auto slider = [&](const char* label, float* v, float lo, float hi, const char* fmt, const char* key) {
        ImGui::SetNextItemWidth(-150.0f * dpi_);
        if (ImGui::SliderFloat(label, v, lo, hi, fmt, ImGuiSliderFlags_AlwaysClamp)) sendNumber(key, *v);
    };
    ImGui::BeginDisabled(viewerProfile_ == 2);
    slider("Entre lentes", &interLensMm_, 50.0f, 80.0f, "%.1f mm", kViewerInterLensMm);
    ImGui::SetItemTooltip("Distancia entre los centros de las lentes. Correcta = las marcas rojas se ven nítidas y como una sola.");
    slider("Pantalla–lente", &screenToLensMm_, 25.0f, 60.0f, "%.1f mm", kViewerScreenToLensMm);
    ImGui::SetItemTooltip("Cambia la escala (FOV). Correcta = al girar la cabeza el mundo no \"nada\".");
    slider("Bandeja–lente", &trayToLensMm_, 15.0f, 60.0f, "%.1f mm", kViewerTrayToLensMm);
    ImGui::SetItemTooltip("Altura del centro de la lente sobre el borde inferior del teléfono. Correcta = marcas rojas centradas en vertical.");
    slider("k1", &k1_, -0.5f, 1.5f, "%.3f", kViewerK1);
    slider("k2", &k2_, -0.5f, 1.5f, "%.3f", kViewerK2);
    ImGui::SetItemTooltip("Distorsión de la lente. Correcta = las rectas de la rejilla se ven rectas también en los bordes.");
    ImGui::EndDisabled();
    if (ImGui::Checkbox("Rejilla de calibración", &calibration_)) sendBool(kViewerCalibration, calibration_);
    ImGui::SameLine();
    if (ImGui::Checkbox("Reproyección", &reprojection_)) sendBool(kViewerReprojection, reprojection_);
    ImGui::SetItemTooltip("Corrige en el teléfono, en cada refresco, el giro de la cabeza desde que se generó el frame.");
    ImGui::EndDisabled();

    if (auto t = host::viewerTangents(s, 0.0f)) {
        const auto& l = (*t)[0];
        textDim(std::format("FOV del ojo izquierdo: izq. {:.1f}° · der. {:.1f}° · arriba {:.1f}° · abajo {:.1f}°", std::atan(l[0]) * 57.2958f,
                            std::atan(l[1]) * 57.2958f, std::atan(l[2]) * 57.2958f, std::atan(l[3]) * 57.2958f));
    }
    if (streamer_.running()) {
        if (ImGui::Button("Aplicar el FOV actual al vídeo (reinicia el stream)", ImVec2(-FLT_MIN, 0))) startVideo();
    }
    for (const auto& p : s.phoneParams) {
        if (p.key == kStatsDisplayFps && p.number > 0) {
            double pose = -1, pc = -1, rend = -1;
            for (const auto& q : s.phoneParams) {
                if (q.key == kStatsDisplayPoseMs) pose = q.number;
                if (q.key == kStatsDisplayPcMs) pc = q.number;
                if (q.key == kStatsDisplayRenderMs) rend = q.number;
            }
            if (beginKv("##dispkv")) {
                kv("Pantalla", std::format("{:.0f} Hz", p.number));
                kv("Tracking→presentación", pose >= 0 ? std::format("{:.1f} ms (se compensa con predicción)", pose) : "—");
                kv("PC→presentación", pc >= 0 ? std::format("{:.1f} ms", pc) : "—");
                kv("Render del visor p95", rend >= 0 ? std::format("{:.2f} ms", rend) : "—");
                ImGui::EndTable();
            }
        }
    }
    ImGui::Spacing();
    ImGui::BeginDisabled(!connected);
    if (primaryButton("Asistente de calibración (paso a paso)")) {
        wizardOpen_ = true;
        setWizardStep(0);
    }
    ImGui::EndDisabled();
    if (!connected) textDim("Conecta el teléfono para calibrar o aplicar presets.");
    drawPresets(connected);
    textDim("Pon el teléfono en el visor y activa la rejilla: ajusta hasta que las rectas sean rectas y las marcas rojas "
            "se fundan en una. Los cambios se guardan en el teléfono como perfil \"Personalizado\".");
    endCard();
}

void App::drawPairingModal(const host::HostSnapshot& s) {
    const char* id = "Emparejar teléfono";
    if (s.pairingPending && !ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (!s.pairingPending) {
            ImGui::CloseCurrentPopup();
        } else {
            ImGui::TextUnformatted(std::format("{} quiere conectarse por Wi-Fi.", s.hello.deviceModel).c_str());
            textDim("Acepta solo si el teléfono muestra este mismo código:");
            ImGui::PushFont(theme::fonts().mono, ImGui::GetStyle().FontSizeBase * 3.0f);
            ImGui::TextUnformatted(std::format("{:04}", s.pairingCode).c_str());
            ImGui::PopFont();
            if (primaryButton("Aceptar", ImVec2(160.0f * dpi_, 0))) {
                server_->respondPairing(true);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Rechazar", ImVec2(160.0f * dpi_, 0))) {
                server_->respondPairing(false);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
}

}  // namespace crvr::app

namespace crvr::app {

void App::autoStartSteamVrVideo(const host::HostSnapshot& s) {
    if (!videoFromSteamVR_ || videoFromDesktop_ || videoStoppedByUser_ || !server_ || streamer_.running()) return;
    if (s.state != host::SessionState::Connected || !bridge_.status().driverLoaded) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - lastAutoVideo_ < std::chrono::seconds(3)) return;  // si falla, se reintenta sin saturar
    lastAutoVideo_ = now;
    logInfo("SteamVR activo y teléfono conectado: el vídeo arranca solo");
    startVideo();
}

}  // namespace crvr::app

namespace crvr::app {

// El driver abrió la app porque SteamVR arrancó primero (una web con WebXR, un juego OpenXR…): en esta sesión la fuente
// es SteamVR aunque la guardada sea otra, y el vídeo arranca solo en cuanto el teléfono se conecte.
void App::setLaunchedBySteamVR() {
    videoFromSteamVR_ = true;
    videoFromDesktop_ = false;
    videoStoppedByUser_ = false;
    logInfo("Abierta por el driver de SteamVR: fuente de vídeo SteamVR en esta sesión");
}

}  // namespace crvr::app

// ------------------------------------------------------------------------------------------------
// IPD, presets del visor y asistente de calibración
namespace crvr::app {
namespace {

std::vector<std::string> splitBar(const std::string& s) {
    std::vector<std::string> out;
    size_t a = 0;
    for (;;) {
        const size_t b = s.find('|', a);
        out.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) return out;
        a = b + 1;
    }
}

float toF(const std::string& s, float def) {
    try {
        return std::stof(s);
    } catch (...) {
        return def;
    }
}

std::string cleanName(std::string n) {
    for (char& c : n)
        if (c == '|' || c == '=' || c == '\n' || c == '\r') c = ' ';
    while (!n.empty() && n.back() == ' ') n.pop_back();
    while (!n.empty() && n.front() == ' ') n.erase(n.begin());
    return n;
}

const char* kProfileNames[] = {"Cardboard v2", "Cardboard v1", "Sin lentes", "Personalizado"};

}  // namespace

void App::setIpd(float mm) {
    ipdMm_ = std::clamp(mm, 50.0f, 80.0f);
    settings_.setNumber("viewer.ipdMm", std::round(ipdMm_ * 10.0f) / 10.0f);
    settings_.save();
    // SteamVR: el driver la lee de la configuración compartida y la aplica en caliente.
    if (bridge_.running()) {
        ipc::Config c;
        if (bridge_.mapping()->configSeq.load() != 0 && ipc::seqRead(bridge_.mapping()->configSeq, bridge_.mapping()->config, c)) {
            c.ipdMeters = ipdMm_ / 1000.0f;
            bridge_.setConfig(c);
        }
    }
    // Modo escritorio: separación estéreo de la pantalla virtual.
    video::DesktopSettings d = desktop_.settings();
    d.ipdM = ipdMm_ / 1000.0f;
    desktop_.setSettings(d);
}

void App::loadPresets() {
    presets_.clear();
    const int n = std::clamp(static_cast<int>(settings_.getNumber("preset.count", 0)), 0, 200);
    for (int i = 0; i < n; ++i) {
        const auto f = splitBar(settings_.get(std::format("preset.{}", i)));
        if (f.size() < 8 || f[0].empty()) continue;
        ViewerPreset p;
        p.name = f[0];
        p.profile = std::clamp(static_cast<int>(toF(f[1], 3)), 0, 3);
        p.interLens = toF(f[2], p.interLens);
        p.screenToLens = toF(f[3], p.screenToLens);
        p.trayToLens = toF(f[4], p.trayToLens);
        p.k1 = toF(f[5], p.k1);
        p.k2 = toF(f[6], p.k2);
        p.ipd = toF(f[7], p.ipd);
        presets_.push_back(p);
    }
}

void App::savePresets() {
    const int old = static_cast<int>(settings_.getNumber("preset.count", 0));
    for (int i = 0; i < old; ++i) settings_.erase(std::format("preset.{}", i));
    for (size_t i = 0; i < presets_.size(); ++i) {
        const auto& p = presets_[i];
        settings_.set(std::format("preset.{}", i), std::format("{}|{}|{:.2f}|{:.2f}|{:.2f}|{:.4f}|{:.4f}|{:.1f}", p.name, p.profile,
                                                               p.interLens, p.screenToLens, p.trayToLens, p.k1, p.k2, p.ipd));
    }
    settings_.setNumber("preset.count", static_cast<double>(presets_.size()));
    settings_.save();
}

void App::saveCurrentAsPreset(const std::string& rawName) {
    const std::string name = cleanName(rawName);
    if (name.empty()) {
        presetMsg_ = "Escribe un nombre para el preset.";
        return;
    }
    ViewerPreset p;
    p.name = name;
    p.profile = viewerProfile_;
    p.interLens = interLensMm_;
    p.screenToLens = screenToLensMm_;
    p.trayToLens = trayToLensMm_;
    p.k1 = k1_;
    p.k2 = k2_;
    p.ipd = ipdMm_;
    auto it = std::find_if(presets_.begin(), presets_.end(), [&](const ViewerPreset& q) { return q.name == name; });
    if (it != presets_.end()) {
        *it = p;
        presetSel_ = static_cast<int>(it - presets_.begin());
        presetMsg_ = "Preset \"" + name + "\" actualizado.";
    } else {
        presets_.push_back(p);
        presetSel_ = static_cast<int>(presets_.size()) - 1;
        presetMsg_ = "Preset \"" + name + "\" guardado.";
    }
    savePresets();
}

void App::applyPreset(const ViewerPreset& p) {
    using namespace proto::param;
    setIpd(p.ipd);
    viewerProfile_ = p.profile;
    if (!server_) return;
    if (p.profile < 3) {
        const char* keys[] = {"v2", "v1", "flat"};
        server_->sendParam(proto::SetParam::ofString(kViewerProfile, keys[p.profile]));
        presetMsg_ = "Aplicado \"" + p.name + "\".";
        return;
    }
    interLensMm_ = p.interLens;
    screenToLensMm_ = p.screenToLens;
    trayToLensMm_ = p.trayToLens;
    k1_ = p.k1;
    k2_ = p.k2;
    sendNumber(kViewerInterLensMm, p.interLens);
    sendNumber(kViewerScreenToLensMm, p.screenToLens);
    sendNumber(kViewerTrayToLensMm, p.trayToLens);
    sendNumber(kViewerK1, p.k1);
    sendNumber(kViewerK2, p.k2);
    presetMsg_ = "Aplicado \"" + p.name + "\"." + (streamer_.running() ? " Pulsa \"Aplicar el FOV actual al vídeo\" si cambió la escala." : "");
}

void App::drawPresets(bool connected) {
    ImGui::Separator();
    ImGui::TextUnformatted("Presets");
    if (presetSel_ >= static_cast<int>(presets_.size())) presetSel_ = -1;
    const char* preview = presetSel_ >= 0 ? presets_[static_cast<size_t>(presetSel_)].name.c_str() : "Elige un preset…";
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##presets", preview)) {
        if (presets_.empty()) ImGui::TextDisabled("Aún no hay presets guardados");
        for (size_t i = 0; i < presets_.size(); ++i) {
            const auto& p = presets_[i];
            const std::string label = std::format("{}  ·  {}, lentes {:.1f} mm, IPD {:.1f} mm##p{}", p.name, kProfileNames[p.profile],
                                                  p.interLens, p.ipd, i);
            if (ImGui::Selectable(label.c_str(), presetSel_ == static_cast<int>(i))) {
                presetSel_ = static_cast<int>(i);
                std::snprintf(presetName_, sizeof presetName_, "%s", p.name.c_str());
            }
        }
        ImGui::EndCombo();
    }
    const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    ImGui::BeginDisabled(presetSel_ < 0 || !connected);
    if (ImGui::Button("Aplicar", ImVec2(bw, 0))) applyPreset(presets_[static_cast<size_t>(presetSel_)]);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(presetSel_ < 0);
    if (ImGui::Button("Borrar", ImVec2(bw, 0))) ImGui::OpenPopup("Borrar preset");
    ImGui::EndDisabled();
    if (ImGui::BeginPopupModal("Borrar preset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (presetSel_ >= 0) ImGui::TextUnformatted(std::format("¿Borrar \"{}\"?", presets_[static_cast<size_t>(presetSel_)].name).c_str());
        if (ImGui::Button("Borrar", ImVec2(120.0f * dpi_, 0)) && presetSel_ >= 0) {
            presetMsg_ = "Borrado \"" + presets_[static_cast<size_t>(presetSel_)].name + "\".";
            presets_.erase(presets_.begin() + presetSel_);
            presetSel_ = -1;
            savePresets();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancelar", ImVec2(120.0f * dpi_, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SetNextItemWidth(-150.0f * dpi_);
    ImGui::InputTextWithHint("##pname", "Nombre (p. ej. Visor gris, Gafas puestas)", presetName_, sizeof presetName_);
    ImGui::SameLine();
    if (ImGui::Button("Guardar actual", ImVec2(-FLT_MIN, 0))) saveCurrentAsPreset(presetName_);
    ImGui::SetItemTooltip("Guarda el perfil del visor, las lentes, la distorsión y tu IPD. Con el mismo nombre, lo sobrescribe.");
    if (!presetMsg_.empty()) textDim(presetMsg_);
}

// Pasos del asistente: el patrón que muestra el teléfono y los ajustes de cada paso.
void App::setWizardStep(int step) {
    using namespace proto::param;
    wizardStep_ = std::clamp(step, 0, 6);
    wizardField_ = 0;
    static const int kPattern[] = {0, 1, 2, 3, 4, 1, 0};
    calibration_ = true;
    sendBool(kViewerCalibration, true);
    sendNumber(kViewerCalibStep, kPattern[wizardStep_]);  // también reinicia la referencia del paso de escala
}

void App::closeWizard() {
    using namespace proto::param;
    wizardOpen_ = false;
    sendNumber(kViewerCalibStep, 0);
    calibration_ = false;
    sendBool(kViewerCalibration, false);
}

void App::drawCalibrationWizard(const host::HostSnapshot& s) {
    using namespace proto::param;
    const char* id = "Asistente de calibración";
    if (wizardOpen_ && !ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(620.0f * dpi_, 0));
    if (!ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    if (s.state != host::SessionState::Connected) {
        textDim("El teléfono se ha desconectado. Vuelve a conectarlo para seguir.");
        if (ImGui::Button("Cerrar", ImVec2(-FLT_MIN, 0))) {
            wizardOpen_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return;
    }

    struct Field {
        const char* label;
        float* v;
        float lo, hi, step;
        const char* fmt;
        const char* key;  // nullptr = IPD (se guarda en el PC)
    };
    std::vector<Field> fields;
    const char* title = "";
    const char* what = "";
    const char* good = "";
    switch (wizardStep_) {
        case 0:
            title = "Preparación";
            what = "1. Pon el teléfono en el visor, centrado en la bandeja, y póntelo.\n"
                   "2. Ajusta la correa para que el visor no se mueva y las lentes queden delante de tus pupilas.\n"
                   "3. Si llevas gafas, decide si calibras con ellas o sin ellas (puedes guardar un preset para cada caso).\n\n"
                   "Durante el asistente puedes ajustar sin mirar el monitor: flechas ← → cambian el valor, ↑ ↓ eligen "
                   "ajuste (si hay varios), Intro pasa al siguiente paso y Retroceso vuelve al anterior.";
            good = "El teléfono muestra una rejilla. Si no ves nada, comprueba que la app del teléfono está abierta.";
            break;
        case 1:
            title = "1 · Separación entre lentes";
            what = "El ojo izquierdo ve una cruz verde y el derecho una roja, cada una con un círculo alrededor. "
                   "Mira de frente y relaja la vista, como si miraras a lo lejos.";
            good = "Bien: ves UNA sola cruz (amarillenta) sin esfuerzo. Si se ven dos separadas en horizontal, cambia el valor "
                   "hasta que se junten. Tapa un ojo y luego el otro: cada cruz debe quedar en el centro de su lente.";
            fields = {{"Entre lentes", &interLensMm_, 50.0f, 80.0f, 0.5f, "%.1f mm", kViewerInterLensMm}};
            break;
        case 2:
            title = "2 · Altura de las lentes";
            what = "Ves una línea de horizonte, una vertical amarilla y anillos concéntricos.";
            good = "Bien: los anillos quedan centrados en tu vista (el mismo margen negro arriba que abajo) y el horizonte "
                   "está a la altura de tus ojos. Si la imagen queda alta o baja, cambia el valor.";
            fields = {{"Bandeja–lente", &trayToLensMm_, 15.0f, 60.0f, 0.5f, "%.1f mm", kViewerTrayToLensMm}};
            break;
        case 3:
            title = "3 · Distorsión de la lente";
            what = "Rejilla fina con líneas azules gruesas. Mira al centro y fíjate en los bordes sin mover los ojos.";
            good = "Bien: las líneas son rectas también cerca del borde. Si se curvan hacia fuera (barril), sube k1; si se "
                   "curvan hacia dentro (cojín), bájalo. k2 corrige solo el borde exterior: tócalo al final y poco.";
            fields = {{"k1", &k1_, -0.5f, 1.5f, 0.01f, "%.3f", kViewerK1}, {"k2", &k2_, -0.5f, 1.5f, 0.01f, "%.3f", kViewerK2}};
            break;
        case 4:
            title = "4 · Escala (campo de visión)";
            what = "La rejilla está fija en la habitación con un punto rojo delante. Gira la cabeza despacio a izquierda y "
                   "derecha mirando la rejilla.";
            good = "Bien: la rejilla se queda quieta, como pegada a una pared. Si al girar parece que se mueve CONTIGO, el "
                   "valor es demasiado bajo; si se mueve AL REVÉS que tu cabeza, demasiado alto.";
            fields = {{"Pantalla–lente", &screenToLensMm_, 25.0f, 60.0f, 0.5f, "%.1f mm", kViewerScreenToLensMm}};
            break;
        case 5:
            title = "5 · Tus ojos (IPD)";
            what = "Es la distancia entre TUS pupilas, no la de las lentes. SteamVR la usa para separar las dos cámaras: "
                   "cambia el tamaño con el que percibes el mundo (la cabina de AC, por ejemplo).\n"
                   "Mídela delante de un espejo con una regla pegada a la frente (de centro a centro de la pupila), o con "
                   "una app de medir IPD. La media adulta es 63 mm (rango normal 54–72).";
            good = "Se aplica a SteamVR al momento y al modo escritorio. En un juego: si la cabina se ve como de juguete, "
                   "baja el valor; si se ve gigante, súbelo.";
            fields = {{"Tu IPD", &ipdMm_, 50.0f, 80.0f, 0.5f, "%.1f mm", nullptr}};
            break;
        default:
            title = "Listo: guardar";
            what = "Repasa la rejilla general: si algo se ve mal, vuelve atrás. Los ajustes del visor ya están guardados en "
                   "el teléfono como perfil \"Personalizado\" y tu IPD en el PC.";
            good = "Guárdalo como preset con nombre para recuperarlo en un clic (por ejemplo, uno con gafas y otro sin).";
            break;
    }

    ImGui::PushFont(theme::fonts().heading, 0.0f);
    ImGui::TextUnformatted(std::format("{}   ({}/6)", title, wizardStep_).c_str());
    ImGui::PopFont();
    ImGui::ProgressBar(wizardStep_ / 6.0f, ImVec2(-FLT_MIN, 4.0f * dpi_), "");
    ImGui::Spacing();
    ImGui::TextWrapped("%s", what);
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, theme::rgb(theme::kAccent));
    ImGui::TextWrapped("%s", good);
    ImGui::PopStyleColor();
    ImGui::Spacing();

    if (viewerProfile_ == 2 && wizardStep_ >= 1 && wizardStep_ <= 4) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::rgb(theme::kWarning));
        ImGui::TextWrapped("El perfil actual es \"Sin lentes\": estos ajustes no se aplican. Elige un visor:");
        ImGui::PopStyleColor();
        if (ImGui::Button("Usar Cardboard v2 como base")) {
            viewerProfile_ = 0;
            if (server_) server_->sendParam(proto::SetParam::ofString(kViewerProfile, "v2"));
        }
    }

    auto applyField = [&](const Field& f) {
        *f.v = std::clamp(*f.v, f.lo, f.hi);
        if (f.key) {
            viewerProfile_ = 3;
            sendNumber(f.key, *f.v);
        } else {
            setIpd(*f.v);
        }
    };
    for (size_t i = 0; i < fields.size(); ++i) {
        const auto& f = fields[i];
        const bool sel = static_cast<int>(i) == wizardField_;
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::ArrowButton("##dec", ImGuiDir_Left)) {
            *f.v -= f.step;
            applyField(f);
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-ImGui::GetFrameHeight() - 150.0f * dpi_);
        if (ImGui::SliderFloat("##v", f.v, f.lo, f.hi, f.fmt, ImGuiSliderFlags_AlwaysClamp)) applyField(f);
        ImGui::SameLine();
        if (ImGui::ArrowButton("##inc", ImGuiDir_Right)) {
            *f.v += f.step;
            applyField(f);
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(sel && fields.size() > 1 ? (std::string("» ") + f.label).c_str() : f.label);
        ImGui::PopID();
    }
    if (wizardStep_ == 4 && ImGui::Button("Fijar la rejilla donde miro ahora")) sendNumber(kViewerCalibStep, 4);

    if (wizardStep_ == 6) {
        ImGui::SetNextItemWidth(-150.0f * dpi_);
        ImGui::InputTextWithHint("##wname", "Nombre del preset", presetName_, sizeof presetName_);
        ImGui::SameLine();
        if (primaryButton("Guardar preset", ImVec2(-FLT_MIN, 0))) saveCurrentAsPreset(presetName_);
        if (!presetMsg_.empty()) textDim(presetMsg_);
    }

    // Teclado (para ajustar con el visor puesto sin mirar el ratón).
    if (!ImGui::IsAnyItemActive() && !ImGui::GetIO().WantTextInput) {
        if (!fields.empty()) {
            const int n = static_cast<int>(fields.size());
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) wizardField_ = (wizardField_ + n - 1) % n;
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) wizardField_ = (wizardField_ + 1) % n;
            wizardField_ = std::clamp(wizardField_, 0, n - 1);
            const auto& f = fields[static_cast<size_t>(wizardField_)];
            const float mult = ImGui::GetIO().KeyShift ? 4.0f : 1.0f;
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
                *f.v -= f.step * mult;
                applyField(f);
            }
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {
                *f.v += f.step * mult;
                applyField(f);
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Enter) && wizardStep_ < 6) setWizardStep(wizardStep_ + 1);
        if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && wizardStep_ > 0) setWizardStep(wizardStep_ - 1);
    }

    ImGui::Spacing();
    ImGui::Separator();
    const float bw = (ImGui::GetContentRegionAvail().x - 2.0f * ImGui::GetStyle().ItemSpacing.x) / 3.0f;
    ImGui::BeginDisabled(wizardStep_ == 0);
    if (ImGui::Button("← Anterior", ImVec2(bw, 0))) setWizardStep(wizardStep_ - 1);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(wizardStep_ == 6 ? "Terminar" : "Cerrar", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        closeWizard();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(wizardStep_ == 6);
    if (primaryButton("Siguiente →", ImVec2(bw, 0))) setWizardStep(wizardStep_ + 1);
    ImGui::EndDisabled();
    ImGui::EndPopup();
}

}  // namespace crvr::app
