#include "orientation_view.h"

#include <algorithm>
#include <array>

#include "theme.h"

namespace crvr::app {
namespace {

struct Camera {
    Vec3 pos{0.0f, 1.25f, 3.6f};
    Vec3 f, r, u;
    float focal = 1;
    ImVec2 center;
    Camera(ImVec2 c, float focalPx) : focal(focalPx), center(c) {
        const Vec3 target{0, -0.1f, 0};
        f = target - pos;
        f = f * (1.0f / length(f));
        r = cross(f, Vec3{0, 1, 0});
        r = r * (1.0f / length(r));
        u = cross(r, f);
    }
    // Devuelve la posición en pantalla y la profundidad (z > 0 delante de la cámara).
    ImVec2 project(const Vec3& p, float* depth = nullptr) const {
        const Vec3 d = p - pos;
        const float z = std::max(0.05f, dot(d, f));
        if (depth) *depth = z;
        return ImVec2(center.x + dot(d, r) / z * focal, center.y - dot(d, u) / z * focal);
    }
};

ImU32 col(unsigned hex, float a = 1.0f) { return ImGui::ColorConvertFloat4ToU32(theme::rgb(hex, a)); }

ImU32 shade(unsigned hex, float k, float a = 1.0f) {
    ImVec4 c = theme::rgb(hex, a);
    c.x *= k;
    c.y *= k;
    c.z *= k;
    return ImGui::ColorConvertFloat4ToU32(c);
}

}  // namespace

void drawOrientationView(const Quat& q, bool live, ImVec2 size) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + size.x, p0.y + size.y);
    ImGui::InvisibleButton("##orientation", size);
    dl->AddRectFilled(p0, p1, col(theme::kBackground), 8.0f);
    dl->PushClipRect(p0, p1, true);

    const Camera cam(ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.52f), size.y * 1.05f);

    // Suelo de referencia (el usuario mira hacia −Z).
    const float floorY = -0.95f;
    for (int i = -4; i <= 4; ++i) {
        const float k = static_cast<float>(i) * 0.5f;
        dl->AddLine(cam.project({k, floorY, -2.0f}), cam.project({k, floorY, 2.0f}), col(theme::kBorder), 1.0f);
        dl->AddLine(cam.project({-2.0f, floorY, k}), cam.project({2.0f, floorY, k}), col(theme::kBorder), 1.0f);
    }
    // Dirección "al frente" del mundo
    dl->AddLine(cam.project({0, floorY, 0}), cam.project({0, floorY, -2.2f}), col(theme::kTextDim, 0.6f), 2.0f);

    // Caja con proporciones de visor: ancho 1.5, alto 0.85, fondo 1.1; la cara frontal mira a −Z.
    const Vec3 h{0.75f, 0.42f, 0.55f};
    const std::array<Vec3, 8> local = {Vec3{-h.x, -h.y, -h.z}, Vec3{h.x, -h.y, -h.z}, Vec3{h.x, h.y, -h.z}, Vec3{-h.x, h.y, -h.z},
                                       Vec3{-h.x, -h.y, h.z},  Vec3{h.x, -h.y, h.z},  Vec3{h.x, h.y, h.z},  Vec3{-h.x, h.y, h.z}};
    std::array<Vec3, 8> world{};
    for (size_t i = 0; i < 8; ++i) world[i] = q.rotate(local[i]);

    struct Face {
        std::array<int, 4> idx;
        Vec3 normal;
        unsigned color;
        float depth = 0;
    };
    std::array<Face, 6> faces = {Face{{0, 1, 2, 3}, {0, 0, -1}, theme::kAccent},   // frontal
                                 Face{{5, 4, 7, 6}, {0, 0, 1}, theme::kSurfaceHi},  // trasera
                                 Face{{4, 0, 3, 7}, {-1, 0, 0}, theme::kSurfaceHi},
                                 Face{{1, 5, 6, 2}, {1, 0, 0}, theme::kSurfaceHi},
                                 Face{{3, 2, 6, 7}, {0, 1, 0}, 0x2B313A},
                                 Face{{4, 5, 1, 0}, {0, -1, 0}, 0x14171B}};
    const Vec3 light{-0.4f, 0.8f, 0.45f};
    std::array<Face*, 6> order{};
    for (size_t i = 0; i < faces.size(); ++i) {
        Vec3 c{};
        for (int k : faces[i].idx) c = c + world[static_cast<size_t>(k)];
        c = c * 0.25f;
        faces[i].depth = dot(c - cam.pos, cam.f);
        order[i] = &faces[i];
    }
    std::sort(order.begin(), order.end(), [](const Face* a, const Face* b) { return a->depth > b->depth; });
    for (const Face* fc : order) {
        const Vec3 n = q.rotate(fc->normal);
        Vec3 c{};
        for (int k : fc->idx) c = c + world[static_cast<size_t>(k)];
        c = c * 0.25f;
        if (dot(n, c - cam.pos) >= 0) continue;  // cara de espaldas
        ImVec2 pts[4];
        for (int k = 0; k < 4; ++k) pts[k] = cam.project(world[static_cast<size_t>(fc->idx[static_cast<size_t>(k)])]);
        const float lambert = 0.55f + 0.45f * std::max(0.0f, dot(n, light * (1.0f / length(light))));
        const float alpha = live ? 1.0f : 0.35f;
        dl->AddConvexPolyFilled(pts, 4, shade(fc->color, lambert, alpha));
        dl->AddPolyline(pts, 4, col(theme::kBackground, 0.9f), ImDrawFlags_Closed, 1.5f);
    }

    // Ejes de la cabeza: adelante (−Z, acento), arriba (+Y) y derecha (+X).
    const ImVec2 o = cam.project({0, 0, 0});
    auto axis = [&](Vec3 v, unsigned c, float len, float w) {
        const Vec3 tip = q.rotate(v * len);
        dl->AddLine(o, cam.project(tip), col(c, live ? 1.0f : 0.4f), w);
        dl->AddCircleFilled(cam.project(tip), w + 1.5f, col(c, live ? 1.0f : 0.4f));
    };
    axis({0, 0, -1}, theme::kAccent, 1.6f, 3.0f);
    axis({0, 1, 0}, theme::kInfo, 0.9f, 2.0f);
    axis({1, 0, 0}, theme::kWarning, 0.9f, 2.0f);

    if (!live) {
        const char* msg = "Sin datos de tracking";
        const ImVec2 ts = ImGui::CalcTextSize(msg);
        dl->AddText(ImVec2((p0.x + p1.x - ts.x) * 0.5f, p1.y - ts.y - 14.0f), col(theme::kTextDim), msg);
    }
    dl->PopClipRect();
}

}  // namespace crvr::app
