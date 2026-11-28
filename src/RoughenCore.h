// RoughenCore.h - host-independent rendering core for the Roughen Edges OFX plugin.
//
// Everything here works in plain C++ so that it can be tested without a host.
// Coordinates follow OpenFX conventions: pixel space has its origin at the
// bottom-left, y points up, and "canonical" space is full-resolution pixels
// (pixel coordinates divided by the render scale, times the pixel aspect ratio).

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace rough {

enum ShapeSource { kShapeRoundedRect = 0, kShapeClipAlpha = 1 };
enum CornerStyle { kCornerCircular = 0, kCornerSmooth = 1 };
enum EdgeType {
    kEdgeClean = 0,       // no roughening, just the (rounded) shape
    kEdgeRoughen,
    kEdgeRoughenColor,
    kEdgeCut,
    kEdgeSpiky,
    kEdgeRusty,
    kEdgeRustyColor,
    kEdgePhotocopy,
    kEdgePhotocopyColor,
    kEdgeTypeCount
};
enum Background { kBgTransparent = 0, kBgSolid = 1 };
enum ViewMode { kViewResult = 0, kViewMatte = 1 };
enum StrokePosition { kStrokeOutside = 0, kStrokeCenter = 1, kStrokeInside = 2 };
enum StrokeTexture { kStrokeMatchEdge = 0, kStrokeSmooth = 1, kStrokeExtraRough = 2 };

// Width of the anti-aliasing filter in render pixels (linear box filter).
constexpr double kAAPixels = 1.25;

struct Params {
    // Shape
    int shapeSource = kShapeRoundedRect;
    double sizeX = 100.0, sizeY = 100.0;      // % of the frame
    double posX = 0.0, posY = 0.0;            // % of the frame, offset from centre
    double radius = 0.0;                      // px (full resolution)
    bool independentCorners = false;
    double radiusTL = 0.0, radiusTR = 0.0, radiusBL = 0.0, radiusBR = 0.0;
    int cornerStyle = kCornerCircular;

    // Roughen (mirrors After Effects / Premiere "Roughen Edges")
    int edgeType = kEdgeRoughen;
    double edgeColor[3] = {0.62, 0.30, 0.08};
    double border = 8.0;                      // px
    double edgeSharpness = 1.0;               // 0..10
    double fractalInfluence = 1.0;            // 0..1
    double scale = 100.0;                     // %
    double stretch = 0.0;                     // -5..5, + = wider
    double offsetX = 0.0, offsetY = 0.0;      // px, "Offset (Turbulence)"
    double complexity = 2.0;                  // 1..10 octaves
    double evolution = 0.0;                   // degrees
    double evolutionSpeed = 0.0;              // degrees / second (auto-animate)
    bool cycleEvolution = false;
    int cycleRevolutions = 1;
    int randomSeed = 0;

    // Outer border (stroke) - follows the same rounded, roughened contour
    bool strokeEnable = false;
    double strokeWidth = 12.0;                // px
    double strokeColor[3] = {1.0, 1.0, 1.0};
    double strokeOpacity = 1.0;               // 0..1
    int strokePosition = kStrokeOutside;
    int strokeTexture = kStrokeMatchEdge;
    double strokeRoughness = 6.0;             // px, for kStrokeExtraRough

    // Output
    double feather = 0.0;                     // px
    bool invert = false;
    int background = kBgTransparent;
    double backgroundColor[3] = {0.0, 0.0, 0.0};
    int view = kViewResult;
    bool premultipliedOutput = true;
};

// Per-render information supplied by the host.
struct FrameInfo {
    double rodX1 = 0, rodY1 = 0, rodX2 = 1920, rodY2 = 1080; // source region of definition, canonical
    double renderScaleX = 1.0, renderScaleY = 1.0;
    double pixelAspect = 1.0;
    double time = 0.0;                        // frames
    double frameRate = 24.0;
};

enum PixelDepth { kDepthByte = 0, kDepthShort = 1, kDepthFloat = 2 };

// A view onto an RGBA image in OFX layout (bounds in pixel coords, x2/y2 exclusive).
struct ImageView {
    void* data = nullptr;
    int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    std::ptrdiff_t rowBytes = 0;
    int depth = kDepthFloat;
    bool premultiplied = true;                // only meaningful for the source
};

// Runs fn(begin, end) over [0, count) possibly in parallel.
using ParallelFor = std::function<void(int count, const std::function<void(int, int)>& fn)>;

class Renderer {
public:
    Renderer(const Params& p, const FrameInfo& f, const ImageView& src, const ImageView& dst,
             int winX1, int winY1, int winX2, int winY2);

    // Precomputation (distance field for Clip Alpha mode). Call once before renderRows.
    void prepare(const ParallelFor& pf);
    // Render rows [y0, y1) of the render window (absolute pixel y). Thread safe.
    void renderRows(int y0, int y1) const;

    // How far (in canonical px) beyond the render window the source is needed.
    static double sourceMargin(const Params& p);

    // Fractal noise used for the edge, exposed for testing. Returns roughly [-1, 1].
    double fractal(double x, double y, double z, double w, int seed) const;

private:
    double shapeDistance(double cx, double cy, int px, int py) const; // canonical units
    void computeAlphaField(const ParallelFor& pf);

    Params P;
    FrameInfo F;
    ImageView src, dst;
    int wx1, wy1, wx2, wy2;

    // derived
    double kx, ky;             // pixel -> canonical scale
    double pixelCanon;         // one render pixel in canonical units
    double rcx, rcy, rbx, rby; // rect centre and half size (canonical)
    double rTL, rTR, rBL, rBR; // clamped corner radii
    double evoZ, evoW;         // evolution position in noise space
    double noiseInvX, noiseInvY;
    double softness;           // edge ramp width (canonical)
    double bandInside;         // how deep inside the edge anything can change
    double opening;            // rounding radius used in Clip Alpha mode (render px)
    double strokeInset = 0;    // how far the picture is shrunk for an Inside/Center border
    double aaWidth = 1;        // anti-aliasing filter width (canonical)
    double strokeLo = 0, strokeHi = 0; // stroke inner/outer offsets from the edge (canonical)
    double outsideReach = 0;   // beyond this distance outside the edge nothing is drawn

    // Clip Alpha distance field (render pixel units, negative inside)
    std::vector<float> field;
    int fx1 = 0, fy1 = 0, fw = 0, fh = 0;
};

// Exact 2D Euclidean distance transform helper (Felzenszwalb & Huttenlocher).
// in: grid of squared distances seeds (0 for features, large otherwise), in-place.
void distanceTransform2D(std::vector<float>& grid, int w, int h, const ParallelFor& pf);

} // namespace rough
