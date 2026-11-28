// Host-free test harness: renders the core over synthetic frames and writes PPMs
// (composited over a checkerboard so the alpha is visible).
#include "../src/RoughenCore.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace rough;

static ParallelFor threads() {
    return [](int n, const std::function<void(int, int)>& fn) {
        unsigned nt = std::max(1u, std::thread::hardware_concurrency());
        std::vector<std::thread> ts;
        int chunk = (n + (int)nt - 1) / (int)nt;
        for (int b = 0; b < n; b += chunk) ts.emplace_back(fn, b, std::min(n, b + chunk));
        for (auto& t : ts) t.join();
    };
}

struct Img {
    int w, h;
    std::vector<float> px;
    Img(int w_, int h_) : w(w_), h(h_), px((size_t)w_ * h_ * 4, 0.f) {}
    ImageView view(bool premult = true) {
        ImageView v; v.data = px.data(); v.x1 = 0; v.y1 = 0; v.x2 = w; v.y2 = h;
        v.rowBytes = (std::ptrdiff_t)w * 4 * sizeof(float); v.depth = kDepthFloat; v.premultiplied = premult;
        return v;
    }
};

static Img footage(int w, int h) {
    Img im(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float* p = &im.px[((size_t)y * w + x) * 4];
            float u = x / (float)w, v = y / (float)h;
            bool chk = ((x / 60) + (y / 60)) & 1;
            p[0] = 0.15f + 0.7f * u; p[1] = 0.25f + 0.5f * v; p[2] = chk ? 0.75f : 0.45f; p[3] = 1.f;
        }
    return im;
}

// A title-like alpha shape: a box and a disc, anti-aliased, premultiplied white.
static Img alphaShape(int w, int h) {
    Img im(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float* p = &im.px[((size_t)y * w + x) * 4];
            double ss = 0;
            for (int sy = 0; sy < 4; ++sy)
                for (int sx = 0; sx < 4; ++sx) {
                    double fx = x + (sx + 0.5) / 4, fy = y + (sy + 0.5) / 4;
                    bool box = fx > w * 0.12 && fx < w * 0.55 && fy > h * 0.25 && fy < h * 0.75;
                    bool disc = std::hypot(fx - w * 0.72, fy - h * 0.5) < h * 0.28;
                    ss += (box || disc) ? 1 : 0;
                }
            float a = (float)(ss / 16);
            p[0] = 0.95f * a; p[1] = 0.9f * a; p[2] = 0.8f * a; p[3] = a;
        }
    return im;
}

static void writePPM(const Img& im, const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "wb");
    std::fprintf(f, "P6\n%d %d\n255\n", im.w, im.h);
    for (int y = im.h - 1; y >= 0; --y) // OFX is bottom-up
        for (int x = 0; x < im.w; ++x) {
            const float* p = &im.px[((size_t)y * im.w + x) * 4];
            float bg = (((x / 16) + (y / 16)) & 1) ? 0.35f : 0.22f; // checkerboard
            for (int c = 0; c < 3; ++c) {
                float v = p[c] + bg * (1.f - p[3]); // premultiplied over
                v = std::fmin(1.f, std::fmax(0.f, v));
                unsigned char b = (unsigned char)std::lround(std::pow(v, 1 / 2.2f) * 255);
                std::fputc(b, f);
            }
        }
    std::fclose(f);
}

static void run(const char* name, const Params& p, Img& src, double time = 0) {
    Img out(src.w, src.h);
    FrameInfo fi; fi.rodX2 = src.w; fi.rodY2 = src.h; fi.time = time; fi.frameRate = 24;
    auto t0 = std::chrono::steady_clock::now();
    Renderer r(p, fi, src.view(), out.view(), 0, 0, src.w, src.h);
    auto pf = threads();
    r.prepare(pf);
    pf(src.h, [&](int b, int e) { r.renderRows(b, e); });
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("%-28s %7.1f ms\n", name, ms);
    writePPM(out, std::string("out/") + name + ".ppm");
}

int main() {
    const int W = 960, H = 540;
    Img foot = footage(W, H);
    Img title = alphaShape(W, H);

    // noise statistics
    {
        Params p; Img d(4, 4);
        FrameInfo fi; Renderer r(p, fi, d.view(), d.view(), 0, 0, 1, 1);
        double s = 0, s2 = 0, mn = 9, mx = -9; int n = 0, clipped = 0;
        for (int i = 0; i < 200000; ++i) {
            double v = r.fractal(i * 0.0137, i * 0.0071 + 3.1, 0.3, 0.0, 0);
            s += v; s2 += v * v; mn = std::fmin(mn, v); mx = std::fmax(mx, v); ++n;
            if (std::fabs(v) >= 1.0) ++clipped;
        }
        std::printf("fractal mean %.3f sd %.3f min %.3f max %.3f clipped %.2f%%\n", s / n,
                    std::sqrt(s2 / n - (s / n) * (s / n)), mn, mx, 100.0 * clipped / n);
    }

    Params p;
    p.edgeType = kEdgeClean; p.radius = 60;
    run("01_clean_rounded_full", p, foot);

    p = Params(); p.edgeType = kEdgeClean; p.sizeX = 60; p.sizeY = 60; p.posX = 12; p.posY = 10; p.radius = 40;
    run("02_clean_pip", p, foot);

    p.independentCorners = true; p.radiusTL = 0; p.radiusTR = 120; p.radiusBL = 120; p.radiusBR = 10;
    run("03_independent_corners", p, foot);

    p = Params(); p.edgeType = kEdgeClean; p.sizeX = 60; p.sizeY = 60; p.radius = 90; p.cornerStyle = kCornerSmooth;
    run("04_smooth_corners", p, foot);

    p = Params(); p.radius = 40; // AE defaults: Roughen, border 8
    run("05_roughen_default", p, foot);

    const char* names[] = {"", "06_roughen", "07_roughen_color", "08_cut", "09_spiky", "10_rusty", "11_rusty_color", "12_photocopy", "13_photocopy_color"};
    for (int t = 1; t < kEdgeTypeCount; ++t) {
        p = Params(); p.edgeType = t; p.border = 24; p.sizeX = 80; p.sizeY = 80; p.radius = 50;
        p.edgeColor[0] = 0.9; p.edgeColor[1] = 0.55; p.edgeColor[2] = 0.1;
        run(names[t], p, foot);
    }

    p = Params(); p.border = 20; p.edgeSharpness = 0; p.radius = 50; p.sizeX = 80; p.sizeY = 80; p.complexity = 5.5;
    run("14_soft_complex", p, foot);

    p = Params(); p.shapeSource = kShapeClipAlpha; p.edgeType = kEdgeClean; p.radius = 40;
    run("15_alpha_round_only", p, title);
    p.edgeType = kEdgeRoughen; p.border = 14;
    run("16_alpha_roughen", p, title);

    p = Params(); p.radius = 60; p.sizeX = 70; p.sizeY = 70; p.background = kBgSolid;
    p.backgroundColor[0] = 0.05; p.backgroundColor[1] = 0.05; p.backgroundColor[2] = 0.08;
    run("17_solid_background", p, foot);

    p = Params(); p.radius = 60; p.sizeX = 70; p.sizeY = 70; p.view = kViewMatte; p.border = 16;
    run("18_matte_view", p, foot);

    p = Params(); p.radius = 60; p.sizeX = 70; p.sizeY = 70; p.invert = true; p.edgeType = kEdgeClean;
    run("19_invert", p, foot);

    // evolution animation continuity + cycle seam check
    p = Params(); p.border = 24; p.sizeX = 80; p.sizeY = 80; p.radius = 50; p.evolutionSpeed = 90;
    run("20_evo_t0", p, foot, 0);
    run("21_evo_t12", p, foot, 12);
    p.cycleEvolution = true; p.cycleRevolutions = 1; p.evolutionSpeed = 0; p.evolution = 0;
    run("22_cycle_0", p, foot);
    p.evolution = 360;
    run("23_cycle_360", p, foot);

    // outer border
    p = Params(); p.edgeType = kEdgeClean; p.sizeX = 70; p.sizeY = 70; p.radius = 50;
    p.strokeEnable = true; p.strokeWidth = 14; p.strokeColor[0] = 1; p.strokeColor[1] = 0.95; p.strokeColor[2] = 0.85;
    run("30_border_clean_outside", p, foot);
    p.edgeType = kEdgeRoughen; p.border = 16;
    run("31_border_rough_match", p, foot);
    p.strokeTexture = kStrokeSmooth;
    run("32_border_rough_smooth", p, foot);
    p.strokeTexture = kStrokeExtraRough; p.strokeRoughness = 10;
    run("33_border_extra_rough", p, foot);
    p = Params(); p.radius = 60; p.border = 12; p.strokeEnable = true; p.strokeWidth = 18; p.strokePosition = kStrokeInside;
    p.strokeColor[0] = 0.1; p.strokeColor[1] = 0.1; p.strokeColor[2] = 0.1;
    run("34_border_inside_fullframe", p, foot);
    p.strokePosition = kStrokeCenter; p.strokeOpacity = 0.5; p.sizeX = 70; p.sizeY = 70;
    run("35_border_center_50pct", p, foot);
    p = Params(); p.shapeSource = kShapeClipAlpha; p.edgeType = kEdgeClean; p.radius = 30; p.strokeEnable = true;
    p.strokeWidth = 10; p.strokeColor[0] = 0.9; p.strokeColor[1] = 0.2; p.strokeColor[2] = 0.3;
    run("36_border_alpha_mode", p, title);
    p.edgeType = kEdgeSpiky; p.border = 12;
    run("37_border_alpha_spiky", p, title);

    // 4K timing
    Img big = footage(3840, 2160);
    p = Params(); p.radius = 80; p.border = 12; p.complexity = 4;
    run("24_4k_roughen", p, big);
    p.shapeSource = kShapeClipAlpha;
    run("25_4k_alpha_mode", p, big);
    return 0;
}
