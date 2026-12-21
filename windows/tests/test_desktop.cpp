// Modo escritorio: geometrÃ­a de la pantalla virtual y mapeo cabeza â†’ ratÃ³n (desktop_math.h).
#include <doctest.h>

#include "crvr/video/desktop_math.h"
#include "crvr/video/desktop_mode.h"

#include <cmath>

using namespace crvr::video;

namespace {
Quat headAt(float yawDeg, float pitchDeg) { return rotationOf({yawDeg, pitchDeg}); }

// DirecciÃ³n del centro de la vista en el espacio de la pantalla, desde el centro de los ojos.
ScreenGeometry::Hit centerHit(const DesktopViewState& v, const ScreenGeometry& g) {
    auto h = g.intersect({0, 0, 0}, qrot(v.render, {0, 0, -1}));
    REQUIRE(h.has_value());
    return *h;
}
}  // namespace

TEST_CASE("pantalla: (u, v) â†’ punto â†’ rayo â†’ (u, v) en plano y en curva") {
    for (float curv : {0.0f, 0.25f, 0.6f, 1.0f}) {
        ScreenGeometry g;
        g.curvature = curv;
        for (float u : {0.0f, 0.2f, 0.5f, 0.85f, 1.0f})
            for (float v : {0.0f, 0.3f, 0.5f, 1.0f}) {
                const Vec3 p = g.pointAt(u, v);
                auto h = g.intersect({0, 0, 0}, p);
                REQUIRE(h.has_value());
                CHECK(h->u == doctest::Approx(u).epsilon(1e-4));
                CHECK(h->v == doctest::Approx(v).epsilon(1e-4));
            }
    }
}

TEST_CASE("pantalla: el centro estÃ¡ a la distancia elegida y la curvatura acerca los bordes") {
    ScreenGeometry flat, curved;
    flat.curvature = 0.0f;
    curved.curvature = 1.0f;  // cilindro centrado en el ojo: todos los puntos a la misma distancia
    const Vec3 c = curved.pointAt(0.5f, 0.5f);
    CHECK(c.z == doctest::Approx(-1.5f));
    const Vec3 ef = flat.pointAt(1.0f, 0.5f), ec = curved.pointAt(1.0f, 0.5f);
    const float df = std::sqrt(ef.x * ef.x + ef.z * ef.z), dc = std::sqrt(ec.x * ec.x + ec.z * ec.z);
    CHECK(dc == doctest::Approx(1.5f));
    CHECK(df > dc);
    // La pantalla plana de 100Â° ocupa Â±50Â° desde el ojo.
    CHECK(flat.edges().yaw == doctest::Approx(50.0f).epsilon(1e-3));
}

TEST_CASE("ratÃ³n: ganancia 1 y dentro de lÃ­mites â†’ pantalla fija en el espacio y cursor en el centro de la vista") {
    ScreenGeometry g;
    HeadMouseConfig c;
    const Quat ref = headAt(0, 0);
    for (auto [yaw, pitch] : {std::pair{0.0f, 0.0f}, {20.0f, 5.0f}, {-30.0f, -10.0f}, {35.0f, 20.0f}}) {
        const DesktopViewState v = computeDesktopView(ref, headAt(yaw, pitch), true, c, g);
        // render = rel (sin desplazar la pantalla)
        const Quat rel = headAt(yaw, pitch);
        const Vec3 a = qrot(v.render, {0.3f, 0.2f, -1}), b = qrot(rel, {0.3f, 0.2f, -1});
        CHECK(a.x == doctest::Approx(b.x).epsilon(1e-3));
        CHECK(a.y == doctest::Approx(b.y).epsilon(1e-3));
        CHECK(a.z == doctest::Approx(b.z).epsilon(1e-3));
        const auto h = centerHit(v, g);
        CHECK(h.u == doctest::Approx(v.cursorU).epsilon(1e-3));
        CHECK(h.v == doctest::Approx(v.cursorV).epsilon(1e-3));
    }
}

TEST_CASE("ratÃ³n: ganancias y lÃ­mites por eje y lado") {
    ScreenGeometry g;
    g.curvature = 0.3f;
    HeadMouseConfig c;
    c.gainRight = 2.0f;
    c.gainLeft = 0.5f;
    c.limitUp = 10.0f;
    c.gainUp = 1.0f;
    const Quat ref = headAt(0, 0);

    const auto right = computeDesktopView(ref, headAt(10, 0), true, c, g);
    const auto left = computeDesktopView(ref, headAt(-10, 0), true, c, g);
    const float du = right.cursorU - 0.5f, dl = 0.5f - left.cursorU;
    CHECK(du > 3.0f * dl);  // 2 frente a 0,5 (no exactamente 4 por la curvatura)
    CHECK(du == doctest::Approx(uvOfAngles({20, 0}, g).u - 0.5f).epsilon(1e-3));

    // Pasado el lÃ­mite de arriba (10Â°), el cursor no sube mÃ¡s.
    const auto up15 = computeDesktopView(ref, headAt(0, 15), true, c, g);
    const auto up30 = computeDesktopView(ref, headAt(0, 30), true, c, g);
    CHECK(up15.cursorV == doctest::Approx(up30.cursorV));
    CHECK(up15.cursorV == doctest::Approx(uvOfAngles({0, 10}, g).v).epsilon(1e-3));
    // â€¦y la pantalla acompaÃ±a a la cabeza: el cursor sigue en el centro de la vista.
    const auto h = centerHit(up30, g);
    CHECK(h.v == doctest::Approx(up30.cursorV).epsilon(1e-3));
    CHECK(h.u == doctest::Approx(up30.cursorU).epsilon(1e-3));

    // Con ganancia distinta de 1 tambiÃ©n queda en el centro de la vista.
    const auto hr = centerHit(right, g);
    CHECK(hr.u == doctest::Approx(right.cursorU).epsilon(1e-3));
}

TEST_CASE("ratÃ³n: el cursor nunca sale de la pantalla y la referencia ignora el alabeo") {
    ScreenGeometry g;
    HeadMouseConfig c;
    c.gainRight = 5.0f;
    c.limitRight = 90.0f;
    const auto v = computeDesktopView(headAt(0, 0), headAt(80, 40), true, c, g);
    CHECK(v.cursorU <= 1.0f);
    CHECK(v.cursorU >= 0.99f);
    CHECK(v.cursorV >= 0.0f);

    // Referencia tomada con la cabeza girada 30Â° a la izquierda, inclinada y con alabeo: al mirar a la referencia,
    // el cursor estÃ¡ en el centro de la pantalla.
    const Quat tilted = qmul(headAt(-30, 10), qaxis(0, 0, 1, 0.3f));
    const Quat ref = referenceFrom(tilted);
    const auto r = computeDesktopView(ref, headAt(-30, 10), true, c, g);
    CHECK(r.cursorU == doctest::Approx(0.5f).epsilon(1e-3));
    CHECK(r.cursorV == doctest::Approx(0.5f).epsilon(1e-3));
}

TEST_CASE("ratÃ³n por cabeza desactivado: el cursor real se dibuja donde estÃ¡ y la pantalla no se mueve") {
    ScreenGeometry g;
    HeadMouseConfig c;
    const auto v = computeDesktopView(headAt(0, 0), headAt(25, -5), false, c, g, 0.1f, 0.9f);
    CHECK(v.cursorU == doctest::Approx(0.1f));
    CHECK(v.cursorV == doctest::Approx(0.9f));
    const Vec3 a = qrot(v.render, {0, 0, -1}), b = qrot(headAt(25, -5), {0, 0, -1});
    CHECK(a.x == doctest::Approx(b.x).epsilon(1e-4));
}

namespace {
// Campo de visión típico de un visor Cardboard: 50° hacia fuera, 45° hacia la nariz, 50° arriba y abajo.
EyeFovTangents cardboardFov() {
    const float out = std::tan(50 * kDegToRad), in = std::tan(45 * kDegToRad), v = std::tan(50 * kDegToRad);
    return {{{out, in, v, v}, {in, out, v, v}}};
}
}  // namespace

TEST_CASE("modos de pantalla: layout del STREAM_CONFIG y geometría en eyeFov[0] solo cuando la dibuja el teléfono") {
    const ScreenGeometry g{75.0f, 0.1f, 2.5f};
    for (auto m : {DesktopMode::Room, DesktopMode::Fixed, DesktopMode::Ar}) {
        crvr::proto::StreamConfig sc;
        sc.eyeFov[0] = {0.9f, 0.8f, 0.85f, 0.85f};
        sc.eyeFov[1] = {0.8f, 0.9f, 0.85f, 0.85f};
        applyDesktopLayout(sc, m, g);
        CHECK(sc.layout == (m == DesktopMode::Room ? 0 : m == DesktopMode::Ar ? 1 : 2));
        CHECK(desktopFlat(m) == (m != DesktopMode::Room));
        if (m == DesktopMode::Room) {
            CHECK(sc.eyeFov[0] == crvr::proto::EyeFov{0.9f, 0.8f, 0.85f, 0.85f});
        } else {
            CHECK(sc.eyeFov[0].left == doctest::Approx(75.0f));
            CHECK(sc.eyeFov[0].right == doctest::Approx(0.1f));
            CHECK(sc.eyeFov[0].up == doctest::Approx(2.5f));
        }
        CHECK(sc.eyeFov[1] == crvr::proto::EyeFov{0.8f, 0.9f, 0.85f, 0.85f});  // el otro ojo no se toca
    }
}

TEST_CASE("pantalla fija delante: la de por defecto se ve entera y el tamaño máximo sale del lado de la nariz") {
    const auto fov = cardboardFov();
    ScreenGeometry g = defaultGeometry(DesktopMode::Fixed);
    g.aspect = 0.5625f;
    CHECK(g.curvature == 0.0f);
    CHECK(fitsInView(g, 0.063f, fov));
    // Plana a 2 m: manda el lado de la nariz (45°) visto desde un ojo a 31,5 mm del centro:
    // (w/2 + ipd/2) / d = tan 45° → w = 3,937 m → 2·atan(1,9685 / 2) = 89,09°.
    g.distanceM = 2.0f;
    CHECK(maxFittingWidthDeg(g, 0.063f, fov) == doctest::Approx(89.09f).epsilon(0.001));
    g.widthDeg = 89.0f;
    CHECK(fitsInView(g, 0.063f, fov));
    g.widthDeg = 89.2f;
    CHECK_FALSE(fitsInView(g, 0.063f, fov));
    // La curvatura lleva los bordes hacia los lados: con el mismo campo cabe bastante menos ancho (~75,7°).
    ScreenGeometry c = g;
    c.curvature = 1.0f;
    CHECK(maxFittingWidthDeg(c, 0.063f, fov) == doctest::Approx(75.7f).epsilon(0.005));
    // Un campo de 5° no deja ver entera ni la de 20°.
    const float t5 = std::tan(5 * kDegToRad);
    CHECK(maxFittingWidthDeg(g, 0.063f, {{{t5, t5, t5, t5}, {t5, t5, t5, t5}}}) == 0.0f);
    // La habitación y la realidad aumentada siguen con la pantalla de siempre.
    CHECK(defaultGeometry(DesktopMode::Room).widthDeg == ScreenGeometry{}.widthDeg);
    CHECK(defaultGeometry(DesktopMode::Ar).curvature == ScreenGeometry{}.curvature);
}
