// Mouse con la mano: mueve el cursor de Windows y pulsa los botones y la rueda con lo que le manda server.js.
//
// Entrada (stdin, una orden por línea):
//   on | off          activa o pausa el control
//   m <x> <y> <0|1>   destino del cursor (0..1 del monitor principal) y botón
//   r                 clic derecho en el último destino
//   w <n>             rueda (120 = una muesca; positivo = hacia arriba)
//   n                 no hay mano: suelta el botón
// Salida (stdout): "ready", "hotkey" (Ctrl+Alt+H) y "blocked" (clic sobre una ventana de administrador,
// que Windows no deja controlar desde un programa normal).
//
// La cámara va a 20–30 fps: aquí se interpola a 125 Hz para que el cursor vaya fluido. Si tocas el mouse o el touchpad
// de verdad, la mano se aparta un momento. El botón se suelta siempre: al perder la mano, al dejar de llegar órdenes,
// al pausar y al cerrarse stdin.
// Mientras está activo existe el evento Local\CRVR.HandMouse: la app del PC pausa con él su ratón por cabeza.

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

namespace {

constexpr double kTauMs = 25.0;       // suavizado entre fotogramas de la cámara
constexpr double kStaleMs = 400.0;    // sin órdenes: se suelta el botón
constexpr double kYieldMs = 800.0;    // pausa al usar el mouse físico
constexpr UINT kHookMsg = WM_APP + 1; // pone o quita el gancho del mouse (solo mientras está activo)
constexpr int kPhysicalPx = 6;        // movimiento físico mínimo (ignora vibraciones de la mesa)

double nowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

std::mutex g_mtx;
bool g_on = false, g_hand = false, g_down = false;
bool g_right = false;
int g_wheel = 0;
double g_x = 0.5, g_y = 0.5, g_last = 0;
std::atomic<bool> g_quit{false};
std::atomic<double> g_physical{-1e9};

void say(const char* s) {
    std::printf("%s\n", s);
    std::fflush(stdout);
}

bool inject(double x, double y, DWORD button) {
    INPUT in{};
    in.type = INPUT_MOUSE;
    // Coordenadas absolutas: 0..65535 sobre el monitor principal; +0,5 para caer en el centro del píxel.
    const int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    in.mi.dx = static_cast<LONG>((std::floor(x * (w - 1) + 0.5) + 0.5) * 65536.0 / w);
    in.mi.dy = static_cast<LONG>((std::floor(y * (h - 1) + 0.5) + 0.5) * 65536.0 / h);
    in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | button;
    return SendInput(1, &in, sizeof(in)) == 1;
}

// Botón "principal" aunque en Windows estén intercambiados (zurdos).
DWORD downFlag() { return GetSystemMetrics(SM_SWAPBUTTON) ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN; }
DWORD secondaryClick() {
    return GetSystemMetrics(SM_SWAPBUTTON) ? MOUSEEVENTF_LEFTDOWN | MOUSEEVENTF_LEFTUP
                                           : MOUSEEVENTF_RIGHTDOWN | MOUSEEVENTF_RIGHTUP;
}
DWORD upFlag() { return GetSystemMetrics(SM_SWAPBUTTON) ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP; }

// SendInput no avisa de que Windows bloquea la entrada a programas con más privilegios: se mira de quién es la ventana.
bool elevatedAt(int px, int py) {
    DWORD pid = 0;
    const HWND w = WindowFromPoint(POINT{px, py});
    if (!w || !GetWindowThreadProcessId(w, &pid)) return false;
    const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return GetLastError() == ERROR_ACCESS_DENIED;
    HANDLE token = nullptr;
    bool elevated = false;
    if (OpenProcessToken(p, TOKEN_QUERY, &token)) {
        TOKEN_ELEVATION e{};
        DWORD n = 0;
        elevated = GetTokenInformation(token, TokenElevation, &e, sizeof(e), &n) && e.TokenIsElevated != 0;
        CloseHandle(token);
    } else {
        elevated = GetLastError() == ERROR_ACCESS_DENIED;
    }
    CloseHandle(p);
    return elevated;
}

LRESULT CALLBACK mouseHook(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        const auto* m = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
        if (!(m->flags & LLMHF_INJECTED)) {
            static double t0 = 0;
            static int moved = 0;
            const double t = nowMs();
            if (t - t0 > 200) moved = 0;
            t0 = t;
            if (wp == WM_MOUSEMOVE) {
                POINT p{};
                GetCursorPos(&p);
                moved += std::abs(m->pt.x - p.x) + std::abs(m->pt.y - p.y);
            } else {
                moved = kPhysicalPx;  // botón o rueda
            }
            if (moved >= kPhysicalPx) g_physical = t;
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

void readLoop(DWORD mainThread) {
    std::string line;
    while (std::getline(std::cin, line)) {
        double x = 0, y = 0;
        int b = 0;
        std::lock_guard lock(g_mtx);
        if (line.starts_with("m ")) {
            if (sscanf_s(line.c_str(), "m %lf %lf %d", &x, &y, &b) == 3 && std::isfinite(x) && std::isfinite(y)) {
                g_x = std::fmin(1.0, std::fmax(0.0, x));
                g_y = std::fmin(1.0, std::fmax(0.0, y));
                g_down = b != 0;
                g_hand = true;
                g_last = nowMs();
            }
        } else if (line == "r") {
            g_right = true;
        } else if (line.starts_with("w ")) {
            g_wheel = std::clamp(g_wheel + std::atoi(line.c_str() + 2), -1200, 1200);
        } else if (line.starts_with("n")) {
            g_hand = g_down = false;
        } else if (line.starts_with("on")) {
            g_on = true;
            g_hand = g_down = false;
            PostThreadMessageW(mainThread, kHookMsg, 1, 0);
        } else if (line.starts_with("off")) {
            g_on = g_hand = g_down = false;
            PostThreadMessageW(mainThread, kHookMsg, 0, 0);
        }
    }
    g_quit = true;
    PostThreadMessageW(mainThread, WM_QUIT, 0, 0);
}

void moveLoop() {
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    HANDLE active = nullptr;
    bool pressed = false, tracking = false, needRelease = false;
    double cx = 0.5, cy = 0.5, prev = nowMs();
    int sentX = -1, sentY = -1;
    while (!g_quit) {
        LARGE_INTEGER due{};
        due.QuadPart = -80000;  // 8 ms
        if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 50);
        else Sleep(8);
        const double t = nowMs(), dt = t - prev;
        prev = t;
        bool on, hand, down, right;
        int wheel;
        double x, y;
        {
            std::lock_guard lock(g_mtx);
            on = g_on;
            hand = g_hand && t - g_last < kStaleMs;
            down = g_down;
            right = std::exchange(g_right, false);  // si no se puede usar ahora, se descarta
            wheel = std::exchange(g_wheel, 0);
            x = g_x;
            y = g_y;
        }
        if (on && !active) active = CreateEventW(nullptr, TRUE, TRUE, L"Local\\CRVR.HandMouse");
        if (!on && active) {
            CloseHandle(active);
            active = nullptr;
        }
        const bool yielding = t - g_physical.load() < kYieldMs;
        if (!on || !hand || yielding) {
            if (pressed) {
                INPUT in{};
                in.type = INPUT_MOUSE;
                in.mi.dwFlags = upFlag();
                SendInput(1, &in, sizeof(in));
                pressed = false;
            }
            // Una pinza interrumpida no vuelve a pulsar sola: hay que abrir los dedos antes.
            if (yielding && down) needRelease = true;
            tracking = false;
            continue;
        }
        if (!down) needRelease = false;
        const bool want = down && !needRelease;
        if (!tracking) {
            // La mano toma el cursor desde donde está
            POINT p{};
            GetCursorPos(&p);
            cx = static_cast<double>(p.x) / (GetSystemMetrics(SM_CXSCREEN) - 1);
            cy = static_cast<double>(p.y) / (GetSystemMetrics(SM_CYSCREEN) - 1);
            tracking = true;
            sentX = sentY = -1;
        }
        const double a = 1.0 - std::exp(-dt / kTauMs);
        cx += a * (x - cx);
        cy += a * (y - cy);
        DWORD button = 0;
        if (want != pressed) {
            button = want ? downFlag() : upFlag();
            if (want) {  // el clic va al punto exacto, no a mitad de camino
                cx = x;
                cy = y;
            }
        }
        if (right && !want && !pressed) {
            button = secondaryClick();
            cx = x;
            cy = y;
        }
        if (wheel) {
            INPUT in{};
            in.type = INPUT_MOUSE;
            in.mi.dwFlags = MOUSEEVENTF_WHEEL;
            in.mi.mouseData = static_cast<DWORD>(wheel);
            SendInput(1, &in, sizeof(in));
        }
        const int px = static_cast<int>(cx * (GetSystemMetrics(SM_CXSCREEN) - 1) + 0.5);
        const int py = static_cast<int>(cy * (GetSystemMetrics(SM_CYSCREEN) - 1) + 0.5);
        if (!button && px == sentX && py == sentY) continue;
        if (inject(cx, cy, button)) {
            if (want != pressed) pressed = want;
            sentX = px;
            sentY = py;
            if (button && (want || right) && elevatedAt(px, py)) say("blocked");
        }
    }
    if (pressed) {
        INPUT in{};
        in.type = INPUT_MOUSE;
        in.mi.dwFlags = upFlag();
        SendInput(1, &in, sizeof(in));
    }
    if (active) CloseHandle(active);
    if (timer) CloseHandle(timer);
}

}  // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);  // píxeles físicos
    MSG msg;
    PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);  // crea la cola de mensajes antes de lanzar los hilos
    HHOOK hook = nullptr;
    const bool hotkey = RegisterHotKey(nullptr, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'H') != 0;
    std::thread reader(readLoop, GetCurrentThreadId());
    std::thread mover(moveLoop);
    say(hotkey ? "ready" : "ready nohotkey");
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_HOTKEY) {
            say("hotkey");
        } else if (msg.message == kHookMsg) {
            if (msg.wParam && !hook) hook = SetWindowsHookExW(WH_MOUSE_LL, mouseHook, GetModuleHandleW(nullptr), 0);
            if (!msg.wParam && hook) {
                UnhookWindowsHookEx(hook);
                hook = nullptr;
            }
        }
    }
    g_quit = true;
    mover.join();
    if (hook) UnhookWindowsHookEx(hook);
    reader.join();
    return 0;
}
