// RoughenCore.cpp - see RoughenCore.h

#include "RoughenCore.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rough {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr float kInf = 1e20f;

inline double clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }
inline double smoothstep(double e0, double e1, double x) {
    if (e1 == e0) return x < e0 ? 0.0 : 1.0;
    double t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0 - 2.0 * t);
}
inline double lerp(double a, double b, double t) { return a + (b - a) * t; }
inline double fade(double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }

inline uint32_t mix32(uint32_t h) {
    h ^= h >> 16; h *= 0x7feb352dU;
    h ^= h >> 15; h *= 0x846ca68bU;
    h ^= h >> 16;
    return h;
}

inline uint32_t hash4(int x, int y, int z, int w, uint32_t seed) {
    uint32_t h = mix32(seed * 0x9E3779B9U + 0x632BE5ABU);
    h = mix32(h ^ (uint32_t)x * 0x85EBCA6BU);
    h = mix32(h ^ (uint32_t)y * 0xC2B2AE35U);
    h = mix32(h ^ (uint32_t)z * 0x27D4EB2FU);
    h = mix32(h ^ (uint32_t)w * 0x165667B1U);
    return h;
}

// 32 gradients: the edge midpoints of the 4D hypercube.
inline double grad4(uint32_t h, double x, double y, double z, double w) {
    int g = (int)(h & 31U);
    double a, b, c;
    switch (g >> 3) {
        case 0: a = y; b = z; c = w; break;
        case 1: a = x; b = z; c = w; break;
        case 2: a = x; b = y; c = w; break;
        default: a = x; b = y; c = z; break;
    }
    return ((g & 1) ? -a : a) + ((g & 2) ? -b : b) + ((g & 4) ? -c : c);
}

// Classic 4D gradient (Perlin) noise.
double noise4(double x, double y, double z, double w, uint32_t seed) {
    double fx = std::floor(x), fy = std::floor(y), fz = std::floor(z), fw = std::floor(w);
    int ix = (int)fx, iy = (int)fy, iz = (int)fz, iw = (int)fw;
    x -= fx; y -= fy; z -= fz; w -= fw;
    double u = fade(x), v = fade(y), s = fade(z), t = fade(w);

    double acc[2];
    for (int dw = 0; dw < 2; ++dw) {
        double accZ[2];
        for (int dz = 0; dz < 2; ++dz) {
            double accY[2];
            for (int dy = 0; dy < 2; ++dy) {
                double n0 = grad4(hash4(ix, iy + dy, iz + dz, iw + dw, seed), x, y - dy, z - dz, w - dw);
                double n1 = grad4(hash4(ix + 1, iy + dy, iz + dz, iw + dw, seed), x - 1, y - dy, z - dz, w - dw);
                accY[dy] = lerp(n0, n1, u);
            }
            accZ[dz] = lerp(accY[0], accY[1], v);
        }
        acc[dw] = lerp(accZ[0], accZ[1], s);
    }
    return lerp(acc[0], acc[1], t);
}

// 1D squared distance transform of a sampled function (Felzenszwalb & Huttenlocher).
void edt1d(const float* f, float* d, int n, int* v, double* z) {
    int k = 0;
    v[0] = 0;
    z[0] = -1e30;
    z[1] = 1e30;
    for (int q = 1; q < n; ++q) {
        auto meet = [&](int vk) {
            return (((double)f[q] + (double)q * q) - ((double)f[vk] + (double)vk * vk)) / (2.0 * q - 2.0 * vk);
        };
        double s = meet(v[k]);
        while (s <= z[k]) { --k; s = meet(v[k]); } // z[0] = -1e30 stops this at k = 0
        ++k;
        v[k] = q;
        z[k] = s;
        z[k + 1] = 1e30;
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < q) ++k;
        double dq = (double)(q - v[k]);
        d[q] = (float)std::min(dq * dq + (double)f[v[k]], (double)kInf);
    }
}

} // namespace

void distanceTransform2D(std::vector<float>& grid, int w, int h, const ParallelFor& pf) {
    // columns
    pf(w, [&](int b, int e) {
        std::vector<float> f(h), d(h);
        std::vector<int> v(h);
        std::vector<double> z(h + 1);
        for (int x = b; x < e; ++x) {
            for (int y = 0; y < h; ++y) f[y] = grid[(size_t)y * w + x];
            edt1d(f.data(), d.data(), h, v.data(), z.data());
            for (int y = 0; y < h; ++y) grid[(size_t)y * w + x] = d[y];
        }
    });
    // rows
    pf(h, [&](int b, int e) {
        std::vector<float> d(w);
        std::vector<int> v(w);
        std::vector<double> z(w + 1);
        for (int y = b; y < e; ++y) {
            float* row = &grid[(size_t)y * w];
            edt1d(row, d.data(), w, v.data(), z.data());
            std::memcpy(row, d.data(), sizeof(float) * w);
        }
    });
}

// ---------------------------------------------------------------------------

Renderer::Renderer(const Params& p, const FrameInfo& f, const ImageView& s, const ImageView& d,
                   int winX1, int winY1, int winX2, int winY2)
    : P(p), F(f), src(s), dst(d), wx1(winX1), wy1(winY1), wx2(winX2), wy2(winY2) {
    const double rsx = F.renderScaleX > 0 ? F.renderScaleX : 1.0;
    const double rsy = F.renderScaleY > 0 ? F.renderScaleY : 1.0;
    const double par = F.pixelAspect > 0 ? F.pixelAspect : 1.0;
    kx = par / rsx;
    ky = 1.0 / rsy;
    pixelCanon = 1.0 / std::min(rsx, rsy);

    // rounded rectangle geometry
    const double rodW = F.rodX2 - F.rodX1, rodH = F.rodY2 - F.rodY1;
    rcx = 0.5 * (F.rodX1 + F.rodX2) + P.posX * 0.01 * rodW;
    rcy = 0.5 * (F.rodY1 + F.rodY2) + P.posY * 0.01 * rodH;
    // With an Inside / Center outer border the picture is shrunk by the part of the border that
    // sits inside the shape, so the picture keeps its full corner radius and the border wraps
    // around it with concentric corners (radius + border width).
    strokeInset = 0.0;
    if (P.strokeEnable && P.strokeWidth > 0.0 && !P.invert) {
        if (P.strokePosition == kStrokeInside) strokeInset = P.strokeWidth;
        else if (P.strokePosition == kStrokeCenter) strokeInset = 0.5 * P.strokeWidth;
    }
    rbx = std::max(0.0, 0.5 * P.sizeX * 0.01 * rodW - strokeInset);
    rby = std::max(0.0, 0.5 * P.sizeY * 0.01 * rodH - strokeInset);
    const double rmax = std::min(rbx, rby);
    auto cr = [&](double r) { return std::clamp(r, 0.0, rmax); };
    if (P.independentCorners) {
        rTL = cr(P.radiusTL); rTR = cr(P.radiusTR); rBL = cr(P.radiusBL); rBR = cr(P.radiusBR);
    } else {
        rTL = rTR = rBL = rBR = cr(P.radius);
    }

    // evolution: revolutions -> position in noise space (z, w)
    double revs = (P.evolution + P.evolutionSpeed * (F.frameRate > 0 ? F.time / F.frameRate : 0.0)) / 360.0;
    if (P.cycleEvolution) {
        double period = std::max(1, P.cycleRevolutions);
        double phi = 2.0 * kPi * revs / period;
        double R = period / (2.0 * kPi); // keeps the evolution speed the same as when not cycling
        evoZ = R * std::cos(phi);
        evoW = R * std::sin(phi);
    } else {
        evoZ = revs;
        evoW = 0.0;
    }

    // noise frequency: Scale 100% => ~40 px features, Stretch widens/heightens
    double feature = 40.0 * std::max(1.0, P.scale) / 100.0;
    double st = std::pow(2.0, 0.5 * P.stretch);
    noiseInvX = 1.0 / (feature * st);
    noiseInvY = st / feature;

    const bool hardEdge = (P.edgeType == kEdgeClean || P.edgeType == kEdgeCut);
    softness = hardEdge ? 0.0 : P.border * 0.6 / (1.0 + 2.0 * std::max(0.0, P.edgeSharpness));
    aaWidth = kAAPixels * pixelCanon;
    double ramp = aaWidth + softness + 2.0 * std::max(0.0, P.feather);

    double extra = 0.0;
    switch (P.edgeType) {
        case kEdgeRoughenColor: extra = 0.5 * P.border + ramp; break;
        case kEdgeRusty: extra = 3.0 * P.border; break;
        case kEdgeRustyColor: extra = 3.0 * P.border + 0.5 * P.border; break;
        case kEdgePhotocopy:
        case kEdgePhotocopyColor: extra = 2.0 * P.border; break;
        default: break;
    }
    double border = (P.edgeType == kEdgeClean) ? 0.0 : std::max(0.0, P.border);
    bandInside = border + ramp + extra;
    opening = 0.0;

    outsideReach = ramp;
    if (P.strokeEnable && P.strokeWidth > 0.0 && !P.invert) {
        // The border always runs from the (inset) picture edge outward by its width.
        strokeLo = 0.0;
        strokeHi = P.strokeWidth;
        bandInside += border + ramp;
        if (P.strokeTexture == kStrokeExtraRough) bandInside += std::max(0.0, P.strokeRoughness);
        outsideReach = ramp + strokeHi;
    }
}

double Renderer::sourceMargin(const Params& p) {
    if (p.shapeSource != kShapeClipAlpha) return 0.0;
    double stroke = p.strokeEnable ? std::max(0.0, p.strokeWidth) + std::max(0.0, p.strokeRoughness) : 0.0;
    return 2.0 * std::max(0.0, p.radius) + 4.0 * std::max(0.0, p.border) + 2.0 * std::max(0.0, p.feather) +
           2.0 * stroke + 8.0;
}

double Renderer::fractal(double x, double y, double z, double w, int seed) const {
    double c = std::clamp(P.complexity, 1.0, 10.0);
    int full = (int)std::floor(c);
    double frac = c - full;
    int octaves = full + (frac > 1e-6 ? 1 : 0);
    double sum = 0.0, ampSum = 0.0, amp = 1.0, freq = 1.0;
    for (int i = 0; i < octaves; ++i) {
        double weight = (i < full) ? 1.0 : frac;
        // rotate each octave so the lattice does not line up
        double a = 0.62 * i;
        double ca = std::cos(a), sa = std::sin(a);
        double rx = (x * ca - y * sa) * freq + 17.31 * i;
        double ry = (x * sa + y * ca) * freq - 9.73 * i;
        sum += amp * weight * noise4(rx, ry, z, w, (uint32_t)(seed * 1013 + i));
        ampSum += amp * weight;
        amp *= 0.5;
        freq *= 2.0;
    }
    double n = (ampSum > 0 ? sum / ampSum : 0.0) * 2.0; // normalise to roughly [-1, 1]
    return std::clamp(n, -1.0, 1.0);
}

void Renderer::prepare(const ParallelFor& pf) {
    if (P.shapeSource == kShapeClipAlpha) computeAlphaField(pf);
}

namespace {
inline float loadAlpha(const ImageView& im, int x, int y) {
    if (x < im.x1 || x >= im.x2 || y < im.y1 || y >= im.y2 || !im.data) return 0.0f;
    const char* row = (const char*)im.data + (std::ptrdiff_t)(y - im.y1) * im.rowBytes;
    int i = (x - im.x1) * 4 + 3;
    switch (im.depth) {
        case kDepthByte: return ((const uint8_t*)row)[i] / 255.0f;
        case kDepthShort: return ((const uint16_t*)row)[i] / 65535.0f;
        default: return ((const float*)row)[i];
    }
}
} // namespace

void Renderer::computeAlphaField(const ParallelFor& pf) {
    const double rs = 1.0 / pixelCanon;
    const int M = (int)std::ceil(sourceMargin(P) * rs) + 2;
    fx1 = wx1 - M;
    fy1 = wy1 - M;
    fw = (wx2 - wx1) + 2 * M;
    fh = (wy2 - wy1) + 2 * M;
    const size_t N = (size_t)fw * fh;

    std::vector<float> alpha(N);
    pf(fh, [&](int b, int e) {
        for (int j = b; j < e; ++j)
            for (int i = 0; i < fw; ++i) alpha[(size_t)j * fw + i] = loadAlpha(src, fx1 + i, fy1 + j);
    });

    std::vector<float> gOut(N), gIn(N);
    auto rowsDo = [&](auto&& body) {
        pf(fh, [&](int b, int e) {
            for (size_t k = (size_t)b * fw; k < (size_t)e * fw; ++k) body(k);
        });
    };
    rowsDo([&](size_t k) {
        bool in = alpha[k] >= 0.5f;
        gOut[k] = in ? 0.0f : kInf; // distance to nearest inside pixel
        gIn[k] = in ? kInf : 0.0f;  // distance to nearest outside pixel
    });
    distanceTransform2D(gOut, fw, fh, pf);
    distanceTransform2D(gIn, fw, fh, pf);

    field.resize(N);
    rowsDo([&](size_t k) {
        bool in = alpha[k] >= 0.5f;
        float sd = in ? -(std::sqrt(gIn[k]) - 0.5f) : (std::sqrt(gOut[k]) - 0.5f);
        float a = alpha[k];
        if (std::fabs(sd) <= 1.0f && a > 0.0f && a < 1.0f) sd = 0.5f - a; // sub-pixel edge
        field[k] = sd;
    });

    // Round convex corners with a morphological opening of radius r.
    if (strokeInset > 0.0) {
        const float inset = (float)(strokeInset * rs);
        rowsDo([&](size_t k) { field[k] += inset; });
    }

    const double r = std::max(0.0, P.radius) * rs;
    if (r >= 0.5) {
        std::vector<float>& g = gOut; // reuse
        rowsDo([&](size_t k) { g[k] = (field[k] < -r) ? 0.0f : kInf; });
        distanceTransform2D(g, fw, fh, pf);
        rowsDo([&](size_t k) {
            if (field[k] < -r) return;
            float opened = std::sqrt(g[k]) - (float)r;
            field[k] = std::max(field[k], opened);
        });
    }
}

double Renderer::shapeDistance(double cx, double cy, int px, int py) const {
    if (P.shapeSource == kShapeClipAlpha) {
        int i = px - fx1, j = py - fy1;
        if (i < 0 || j < 0 || i >= fw || j >= fh || field.empty()) return 1e9;
        return field[(size_t)j * fw + i] * pixelCanon;
    }
    double x = cx - rcx, y = cy - rcy;
    double r = (y >= 0) ? (x >= 0 ? rTR : rTL) : (x >= 0 ? rBR : rBL);
    double qx = std::fabs(x) - rbx + r;
    double qy = std::fabs(y) - rby + r;
    double mx = std::max(qx, 0.0), my = std::max(qy, 0.0);
    double outside;
    if (P.cornerStyle == kCornerSmooth) {
        double mx2 = mx * mx, my2 = my * my;
        outside = std::pow(mx2 * mx2 + my2 * my2, 0.25); // superellipse (n = 4) corner
    } else {
        outside = std::sqrt(mx * mx + my * my);
    }
    double inside = std::min(std::max(qx, qy), 0.0);
    return outside + inside - r;
}

void Renderer::renderRows(int y0, int y1) const {
    const int W = wx2 - wx1;
    if (W <= 0) return;
    std::vector<float> row(4 * (size_t)W);

    const double ramp = aaWidth + softness + 2.0 * std::max(0.0, P.feather);
    const double softFrac = ramp > 0 ? 1.0 - aaWidth / ramp : 0.0;
    const bool roughen = P.edgeType != kEdgeClean && P.border > 0.0;
    const double border = std::max(0.0, P.border);
    const double infl = clamp01(P.fractalInfluence);
    const bool colorType = P.edgeType == kEdgeRoughenColor || P.edgeType == kEdgeRustyColor ||
                           P.edgeType == kEdgePhotocopyColor;
    const bool rusty = P.edgeType == kEdgeRusty || P.edgeType == kEdgeRustyColor;
    const bool photocopy = P.edgeType == kEdgePhotocopy || P.edgeType == kEdgePhotocopyColor;
    const bool alphaMode = P.shapeSource == kShapeClipAlpha;
    const bool stroke = P.strokeEnable && P.strokeWidth > 0.0 && !P.invert;

    for (int y = y0; y < y1; ++y) {
        // ---- load source row into straight float RGBA
        const bool rowIn = src.data && y >= src.y1 && y < src.y2;
        const char* srow = rowIn ? (const char*)src.data + (std::ptrdiff_t)(y - src.y1) * src.rowBytes : nullptr;
        for (int x = wx1; x < wx2; ++x) {
            float* o = &row[4 * (size_t)(x - wx1)];
            if (!rowIn || x < src.x1 || x >= src.x2) { o[0] = o[1] = o[2] = o[3] = 0.0f; continue; }
            int i = (x - src.x1) * 4;
            switch (src.depth) {
                case kDepthByte: for (int c = 0; c < 4; ++c) o[c] = ((const uint8_t*)srow)[i + c] / 255.0f; break;
                case kDepthShort: for (int c = 0; c < 4; ++c) o[c] = ((const uint16_t*)srow)[i + c] / 65535.0f; break;
                default: for (int c = 0; c < 4; ++c) o[c] = ((const float*)srow)[i + c]; break;
            }
        }

        const double cy = (y + 0.5) * ky;
        for (int x = wx1; x < wx2; ++x) {
            float* o = &row[4 * (size_t)(x - wx1)];
            double r = o[0], g = o[1], b = o[2], a = o[3];
            if (src.premultiplied) {
                if (a > 1e-6) { r /= a; g /= a; b /= a; } else { r = g = b = 0.0; }
            }
            const double cx = (x + 0.5) * kx;
            const double d = shapeDistance(cx, cy, x, y);

            auto cov = [&](double dist) { // anti-aliased coverage of "dist < 0"
                double t = clamp01(0.5 - dist / ramp);
                return lerp(t, t * t * (3.0 - 2.0 * t), softFrac);
            };
            double mask, tint = 0.0, darken = 0.0;
            double cI = 1.0, cO = 1.0; // stroke inner / outer coverage
            if (d > outsideReach) {
                mask = 0.0; cI = 0.0; cO = 0.0;
            } else if (d < -bandInside) {
                mask = 1.0;
            } else {
                double dEff = d;
                const double nx = (cx + P.offsetX) * noiseInvX;
                const double ny = (cy + P.offsetY) * noiseInvY;
                if (roughen) {
                    double n = fractal(nx, ny, evoZ, evoW, P.randomSeed);
                    if (P.edgeType == kEdgeSpiky) {
                        // V-shaped zero crossings become sharp spikes pointing outward
                        double t = std::min(1.0, std::fabs(n) * 2.0);
                        n = 2.0 * std::pow(t, 0.7) - 1.0;
                    } else if (P.edgeType == kEdgeCut) {
                        n = (n < 0 ? -1.0 : 1.0) * std::sqrt(std::fabs(n)); // chunkier, torn look
                    }
                    double disp = border * (infl * (0.5 + 0.5 * n) + (1.0 - infl) * 0.5);
                    dEff = d + disp;
                }
                mask = cov(dEff);

                const double e = -dEff; // depth inside the roughened edge
                if (roughen && rusty && border > 0) {
                    double depthF = clamp01(1.0 - e / (3.0 * border));
                    if (depthF > 0) {
                        double h = 0.5 + 0.5 * fractal(nx * 1.8 + 31.7, ny * 1.8 - 12.1, evoZ, evoW, P.randomSeed + 57);
                        double thr = 1.0 - 0.55 * depthF;
                        mask *= 1.0 - smoothstep(thr, thr + 0.06, h);
                    }
                }
                if (roughen && colorType && !photocopy) {
                    double width = 0.5 * border + ramp;
                    tint = 1.0 - smoothstep(0.0, width, e);
                }
                if (roughen && photocopy && border > 0) {
                    double k = 1.0 - smoothstep(0.0, border, e);
                    double s = fractal(nx * 5.0 + 3.3, ny * 5.0 + 7.7, evoZ, evoW, P.randomSeed + 101);
                    double toner = smoothstep(0.15, 0.45, s) * (1.0 - smoothstep(0.0, 2.0 * border, e));
                    double amt = std::max(0.9 * k, 0.8 * toner);
                    if (colorType) tint = amt; else darken = amt;
                }
                if (stroke) {
                    double dOuter = (P.strokeTexture == kStrokeSmooth ? d : dEff) - strokeHi;
                    if (P.strokeTexture == kStrokeExtraRough && P.strokeRoughness > 0) {
                        double n2 = fractal(nx * 1.3 + 71.1, ny * 1.3 - 5.3, evoZ, evoW, P.randomSeed + 211);
                        dOuter += P.strokeRoughness * (0.5 + 0.5 * n2);
                    }
                    cO = cov(dOuter);
                    cI = cov(dEff - strokeLo);
                }
            }

            if (tint > 0) {
                r = lerp(r, P.edgeColor[0], tint);
                g = lerp(g, P.edgeColor[1], tint);
                b = lerp(b, P.edgeColor[2], tint);
            }
            if (darken > 0) { r *= 1.0 - darken; g *= 1.0 - darken; b *= 1.0 - darken; }

            auto fillAlpha = [&](double c) { return alphaMode ? std::min(a, c) : a * c; };
            double outA;
            if (P.invert) {
                outA = alphaMode ? std::max(0.0, a - mask) : a * (1.0 - mask);
            } else if (stroke) {
                // Regions, from the inside out: visible fill | stroke over fill | stroke only.
                const double op = clamp01(P.strokeOpacity);
                const double cOut = std::max(cO, mask);
                const double fillVis = std::min(mask, cI);
                const double strokeArea = std::max(0.0, cOut - fillVis);
                const double aVis = fillAlpha(fillVis);
                const double aUnder = std::max(0.0, fillAlpha(mask) - aVis);
                const double fillW = aVis + aUnder * (1.0 - op);
                const double strokeW = strokeArea * op;
                outA = fillW + strokeW;
                if (outA > 1e-9) {
                    r = (fillW * r + strokeW * P.strokeColor[0]) / outA;
                    g = (fillW * g + strokeW * P.strokeColor[1]) / outA;
                    b = (fillW * b + strokeW * P.strokeColor[2]) / outA;
                }
                outA = std::min(1.0, outA);
            } else {
                outA = fillAlpha(mask);
            }

            if (P.view == kViewMatte) {
                r = g = b = outA; outA = 1.0;
            } else if (P.background == kBgSolid) {
                r = lerp(P.backgroundColor[0], r, outA);
                g = lerp(P.backgroundColor[1], g, outA);
                b = lerp(P.backgroundColor[2], b, outA);
                outA = 1.0;
            } else if (P.premultipliedOutput) {
                r *= outA; g *= outA; b *= outA;
            }
            o[0] = (float)r; o[1] = (float)g; o[2] = (float)b; o[3] = (float)outA;
        }

        // ---- store
        if (y < dst.y1 || y >= dst.y2 || !dst.data) continue;
        char* drow = (char*)dst.data + (std::ptrdiff_t)(y - dst.y1) * dst.rowBytes;
        for (int x = std::max(wx1, dst.x1); x < std::min(wx2, dst.x2); ++x) {
            const float* o = &row[4 * (size_t)(x - wx1)];
            int i = (x - dst.x1) * 4;
            switch (dst.depth) {
                case kDepthByte:
                    for (int c = 0; c < 4; ++c)
                        ((uint8_t*)drow)[i + c] = (uint8_t)std::lround(clamp01(o[c]) * 255.0);
                    break;
                case kDepthShort:
                    for (int c = 0; c < 4; ++c)
                        ((uint16_t*)drow)[i + c] = (uint16_t)std::lround(clamp01(o[c]) * 65535.0);
                    break;
                default:
                    for (int c = 0; c < 4; ++c) ((float*)drow)[i + c] = o[c];
                    break;
            }
        }
    }
}

} // namespace rough
