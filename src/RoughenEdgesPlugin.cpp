// RoughenEdgesPlugin.cpp - OpenFX (C API) glue for DaVinci Resolve and other OFX hosts.
//
// Two effects are exported from one binary. They share every control and differ
// only in their defaults:
//   * "Roughen Edges"   - After Effects / Premiere defaults (Roughen, Border 8).
//   * "Rounded Corners" - clean rounded corners (Edge Type None, Corner Radius 50).

#include "RoughenCore.h"

#include "ofxCore.h"
#include "ofxImageEffect.h"
#include "ofxMultiThread.h"
#include "ofxParam.h"
#include "ofxProperty.h"

#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <new>
#include <string>

#if defined(_WIN32)
#define RE_EXPORT extern "C" __declspec(dllexport)
#else
#define RE_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace {

OfxHost* gHost = nullptr;
const OfxPropertySuiteV1* gProp = nullptr;
const OfxImageEffectSuiteV1* gEffect = nullptr;
const OfxParameterSuiteV1* gParam = nullptr;
const OfxMultiThreadSuiteV1* gThread = nullptr;

constexpr const char* kSource = kOfxImageEffectSimpleSourceClipName;
constexpr const char* kOutput = kOfxImageEffectOutputClipName;

// ---------------------------------------------------------------------------
// Parameter names (script names). Keep them stable: Resolve saves projects by name.
namespace pn {
const char* GroupShape = "shapeGroup";
const char* ShapeSource = "shapeSource";
const char* SizeX = "width";
const char* SizeY = "height";
const char* PosX = "positionX";
const char* PosY = "positionY";
const char* Radius = "cornerRadius";
const char* CornerStyle = "cornerStyle";
const char* Independent = "independentCorners";
const char* RadiusTL = "radiusTopLeft";
const char* RadiusTR = "radiusTopRight";
const char* RadiusBL = "radiusBottomLeft";
const char* RadiusBR = "radiusBottomRight";

const char* GroupRoughen = "roughenGroup";
const char* EdgeType = "edgeType";
const char* EdgeColor = "edgeColor";
const char* Border = "border";
const char* Sharpness = "edgeSharpness";
const char* Influence = "fractalInfluence";
const char* Scale = "scale";
const char* Stretch = "stretch";
const char* OffsetX = "offsetX";
const char* OffsetY = "offsetY";
const char* Complexity = "complexity";
const char* Evolution = "evolution";
const char* EvoSpeed = "evolutionSpeed";
const char* Cycle = "cycleEvolution";
const char* CycleRevs = "cycleRevolutions";
const char* Seed = "randomSeed";

const char* GroupStroke = "outerBorderGroup";
const char* StrokeEnable = "outerBorder";
const char* StrokeWidth = "outerBorderWidth";
const char* StrokeColor = "outerBorderColor";
const char* StrokeOpacity = "outerBorderOpacity";
const char* StrokePosition = "outerBorderPosition";
const char* StrokeTexture = "outerBorderTexture";
const char* StrokeRoughness = "outerBorderRoughness";

const char* GroupOutput = "outputGroup";
const char* Feather = "feather";
const char* Invert = "invert";
const char* Background = "background";
const char* BgColor = "backgroundColor";
const char* AlphaOutput = "alphaOutput";
const char* View = "view";
} // namespace pn

struct Variant {
    const char* id;
    const char* label;
    const char* description;
    int edgeType;
    double radius;
    double border;
    bool shapeOpen, roughenOpen;
};

const Variant kVariants[2] = {
    {"com.github.roughenedgesofx.RoughenEdges", "Roughen Edges",
     "Roughens the edges of a clip (or of its alpha) with fractal noise, like Roughen Edges in "
     "After Effects and Premiere Pro, with optional rounded corners.",
     rough::kEdgeRoughen, 0.0, 8.0, false, true},
    {"com.github.roughenedgesofx.RoundedCorners", "Rounded Corners",
     "Rounds the corners of a clip with full control over radius, size and position, and can "
     "optionally roughen the edge.",
     rough::kEdgeClean, 50.0, 8.0, true, false},
};

// ---------------------------------------------------------------------------
// describe helpers

OfxPropertySetHandle defineParam(OfxParamSetHandle ps, const char* type, const char* name, const char* label,
                                 const char* hint, const char* parent) {
    OfxPropertySetHandle p = nullptr;
    gParam->paramDefine(ps, type, name, &p);
    gProp->propSetString(p, kOfxPropLabel, 0, label);
    gProp->propSetString(p, kOfxParamPropScriptName, 0, name);
    if (hint) gProp->propSetString(p, kOfxParamPropHint, 0, hint);
    if (parent) gProp->propSetString(p, kOfxParamPropParent, 0, parent);
    return p;
}

void defineGroup(OfxParamSetHandle ps, const char* name, const char* label, bool open) {
    OfxPropertySetHandle p = nullptr;
    gParam->paramDefine(ps, kOfxParamTypeGroup, name, &p);
    gProp->propSetString(p, kOfxPropLabel, 0, label);
    gProp->propSetInt(p, kOfxParamPropGroupOpen, 0, open ? 1 : 0);
}

void defineDouble(OfxParamSetHandle ps, const char* name, const char* label, const char* hint, const char* parent,
                  double def, double mn, double mx, double dmn, double dmx, double inc = 1.0, int digits = 1) {
    OfxPropertySetHandle p = defineParam(ps, kOfxParamTypeDouble, name, label, hint, parent);
    gProp->propSetDouble(p, kOfxParamPropDefault, 0, def);
    gProp->propSetDouble(p, kOfxParamPropMin, 0, mn);
    gProp->propSetDouble(p, kOfxParamPropMax, 0, mx);
    gProp->propSetDouble(p, kOfxParamPropDisplayMin, 0, dmn);
    gProp->propSetDouble(p, kOfxParamPropDisplayMax, 0, dmx);
    gProp->propSetDouble(p, kOfxParamPropIncrement, 0, inc);
    gProp->propSetInt(p, kOfxParamPropDigits, 0, digits);
}

void defineInt(OfxParamSetHandle ps, const char* name, const char* label, const char* hint, const char* parent,
               int def, int mn, int mx, int dmn, int dmx) {
    OfxPropertySetHandle p = defineParam(ps, kOfxParamTypeInteger, name, label, hint, parent);
    gProp->propSetInt(p, kOfxParamPropDefault, 0, def);
    gProp->propSetInt(p, kOfxParamPropMin, 0, mn);
    gProp->propSetInt(p, kOfxParamPropMax, 0, mx);
    gProp->propSetInt(p, kOfxParamPropDisplayMin, 0, dmn);
    gProp->propSetInt(p, kOfxParamPropDisplayMax, 0, dmx);
}

void defineBool(OfxParamSetHandle ps, const char* name, const char* label, const char* hint, const char* parent,
                bool def) {
    OfxPropertySetHandle p = defineParam(ps, kOfxParamTypeBoolean, name, label, hint, parent);
    gProp->propSetInt(p, kOfxParamPropDefault, 0, def ? 1 : 0);
}

void defineChoice(OfxParamSetHandle ps, const char* name, const char* label, const char* hint, const char* parent,
                  int def, std::initializer_list<const char*> options) {
    OfxPropertySetHandle p = defineParam(ps, kOfxParamTypeChoice, name, label, hint, parent);
    int i = 0;
    for (const char* o : options) gProp->propSetString(p, kOfxParamPropChoiceOption, i++, o);
    gProp->propSetInt(p, kOfxParamPropDefault, 0, def);
    gProp->propSetInt(p, kOfxParamPropAnimates, 0, 0);
}

void defineRGB(OfxParamSetHandle ps, const char* name, const char* label, const char* hint, const char* parent,
               double r, double g, double b) {
    OfxPropertySetHandle p = defineParam(ps, kOfxParamTypeRGB, name, label, hint, parent);
    gProp->propSetDouble(p, kOfxParamPropDefault, 0, r);
    gProp->propSetDouble(p, kOfxParamPropDefault, 1, g);
    gProp->propSetDouble(p, kOfxParamPropDefault, 2, b);
}

OfxStatus describe(OfxImageEffectHandle effect, const Variant& v) {
    OfxPropertySetHandle props = nullptr;
    gEffect->getPropertySet(effect, &props);
    gProp->propSetString(props, kOfxPropLabel, 0, v.label);
    gProp->propSetString(props, kOfxPropShortLabel, 0, v.label);
    gProp->propSetString(props, kOfxPropLongLabel, 0, v.label);
    gProp->propSetString(props, kOfxPropPluginDescription, 0, v.description);
    gProp->propSetString(props, kOfxImageEffectPluginPropGrouping, 0, "Stylize");
    gProp->propSetString(props, kOfxImageEffectPropSupportedContexts, 0, kOfxImageEffectContextFilter);
    gProp->propSetString(props, kOfxImageEffectPropSupportedContexts, 1, kOfxImageEffectContextGeneral);
    gProp->propSetString(props, kOfxImageEffectPropSupportedPixelDepths, 0, kOfxBitDepthFloat);
    gProp->propSetString(props, kOfxImageEffectPropSupportedPixelDepths, 1, kOfxBitDepthShort);
    gProp->propSetString(props, kOfxImageEffectPropSupportedPixelDepths, 2, kOfxBitDepthByte);
    gProp->propSetInt(props, kOfxImageEffectPluginPropSingleInstance, 0, 0);
    gProp->propSetString(props, kOfxImageEffectPluginRenderThreadSafety, 0, kOfxImageEffectRenderFullySafe);
    gProp->propSetInt(props, kOfxImageEffectPluginPropHostFrameThreading, 0, 0);
    gProp->propSetInt(props, kOfxImageEffectPropSupportsMultiResolution, 0, 1);
    gProp->propSetInt(props, kOfxImageEffectPropSupportsTiles, 0, 1);
    gProp->propSetInt(props, kOfxImageEffectPropTemporalClipAccess, 0, 0);
    gProp->propSetInt(props, kOfxImageEffectPropSupportsMultipleClipDepths, 0, 0);
    return kOfxStatOK;
}

OfxStatus describeInContext(OfxImageEffectHandle effect, const Variant& v) {
    OfxPropertySetHandle clip = nullptr;
    gEffect->clipDefine(effect, kSource, &clip);
    gProp->propSetString(clip, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);
    gProp->propSetInt(clip, kOfxImageEffectPropSupportsTiles, 0, 1);
    gEffect->clipDefine(effect, kOutput, &clip);
    gProp->propSetString(clip, kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);
    gProp->propSetInt(clip, kOfxImageEffectPropSupportsTiles, 0, 1);

    OfxParamSetHandle ps = nullptr;
    gEffect->getParamSet(effect, &ps);

    // ---- Shape
    defineGroup(ps, pn::GroupShape, "Shape & Corners", v.shapeOpen);
    const char* G = pn::GroupShape;
    defineChoice(ps, pn::ShapeSource, "Shape", "Rounded Rectangle: a box you size and place with the controls below "
                 "(100% = the whole frame). Clip Alpha: use the clip's own alpha (titles, keyed or already-cropped "
                 "clips) and round its corners.", G, rough::kShapeRoundedRect,
                 {"Rounded Rectangle", "Clip Alpha"});
    defineDouble(ps, pn::Radius, "Corner Radius", "Corner radius in pixels (at full resolution). Large values make a "
                 "pill shape. In Clip Alpha mode this rounds every convex corner of the alpha.", G,
                 v.radius, 0, 5000, 0, 500, 1, 1);
    defineChoice(ps, pn::CornerStyle, "Corner Style", "Circular: classic arcs. Smooth: superellipse (\"squircle\") "
                 "corners that blend into the straight edges more gradually.", G, rough::kCornerCircular,
                 {"Circular", "Smooth"});
    defineDouble(ps, pn::SizeX, "Width", "Width of the rectangle as a % of the frame.", G, 100, 0, 400, 0, 100, 0.5, 2);
    defineDouble(ps, pn::SizeY, "Height", "Height of the rectangle as a % of the frame.", G, 100, 0, 400, 0, 100, 0.5, 2);
    defineDouble(ps, pn::PosX, "Position X", "Horizontal offset of the rectangle as a % of the frame width.", G,
                 0, -200, 200, -50, 50, 0.5, 2);
    defineDouble(ps, pn::PosY, "Position Y", "Vertical offset of the rectangle as a % of the frame height "
                 "(positive is up).", G, 0, -200, 200, -50, 50, 0.5, 2);
    defineBool(ps, pn::Independent, "Independent Corners", "Set each corner's radius separately.", G, false);
    defineDouble(ps, pn::RadiusTL, "Top Left", "Top-left corner radius in pixels.", G, v.radius, 0, 5000, 0, 500);
    defineDouble(ps, pn::RadiusTR, "Top Right", "Top-right corner radius in pixels.", G, v.radius, 0, 5000, 0, 500);
    defineDouble(ps, pn::RadiusBL, "Bottom Left", "Bottom-left corner radius in pixels.", G, v.radius, 0, 5000, 0, 500);
    defineDouble(ps, pn::RadiusBR, "Bottom Right", "Bottom-right corner radius in pixels.", G, v.radius, 0, 5000, 0, 500);

    // ---- Roughen (After Effects / Premiere names and ranges)
    defineGroup(ps, pn::GroupRoughen, "Roughen Edges", v.roughenOpen);
    G = pn::GroupRoughen;
    defineChoice(ps, pn::EdgeType, "Edge Type", "How the edge is roughened. None keeps a perfectly clean edge.", G,
                 v.edgeType,
                 {"None", "Roughen", "Roughen Color", "Cut", "Spiky", "Rusty", "Rusty Color", "Photocopy",
                  "Photocopy Color"});
    defineRGB(ps, pn::EdgeColor, "Edge Color", "Colour used by the Color edge types.", G, 0.62, 0.30, 0.08);
    defineDouble(ps, pn::Border, "Border", "How far (in pixels) the roughness eats into the edge.", G,
                 v.border, 0, 1000, 0, 100, 0.5, 2);
    defineDouble(ps, pn::Sharpness, "Edge Sharpness", "Low values give a soft, blurry edge; high values a crisp one.",
                 G, 1.0, 0, 10, 0, 10, 0.1, 2);
    defineDouble(ps, pn::Influence, "Fractal Influence", "How much the fractal shapes the edge. 0 gives a smooth "
                 "inset edge.", G, 1.0, 0, 1, 0, 1, 0.01, 2);
    defineDouble(ps, pn::Scale, "Scale", "Size of the roughness features, in %.", G, 100, 10, 2000, 10, 300, 1, 1);
    defineDouble(ps, pn::Stretch, "Stretch Width or Height", "Positive values stretch the roughness horizontally, "
                 "negative values vertically.", G, 0, -5, 5, -5, 5, 0.1, 2);
    defineDouble(ps, pn::OffsetX, "Offset (Turbulence) X", "Slides the fractal pattern horizontally (pixels).", G,
                 0, -100000, 100000, -1000, 1000, 1, 1);
    defineDouble(ps, pn::OffsetY, "Offset (Turbulence) Y", "Slides the fractal pattern vertically (pixels).", G,
                 0, -100000, 100000, -1000, 1000, 1, 1);
    defineDouble(ps, pn::Complexity, "Complexity", "Number of fractal layers: more detail at higher values.", G,
                 2, 1, 10, 1, 10, 0.1, 2);
    defineDouble(ps, pn::Evolution, "Evolution", "Changes the shape of the roughness. Keyframe it to animate, or use "
                 "Evolution Speed.", G, 0, -360000, 360000, -360, 360, 1, 1);
    {
        OfxParamHandle h; OfxPropertySetHandle p;
        if (gParam->paramGetHandle(ps, pn::Evolution, &h, &p) == kOfxStatOK)
            gProp->propSetString(p, kOfxParamPropDoubleType, 0, kOfxParamDoubleTypeAngle);
    }
    defineDouble(ps, pn::EvoSpeed, "Evolution Speed", "Automatically animates Evolution, in degrees per second "
                 "(no keyframes needed). 0 = static.", G, 0, -36000, 36000, -720, 720, 1, 1);
    defineBool(ps, pn::Cycle, "Cycle Evolution", "Makes the evolution loop seamlessly.", G, false);
    defineInt(ps, pn::CycleRevs, "Cycle (in Revolutions)", "Number of Evolution revolutions before the pattern "
              "repeats.", G, 1, 1, 1000, 1, 20);
    defineInt(ps, pn::Seed, "Random Seed", "Picks a different roughness pattern.", G, 0, 0, 100000, 0, 1000);

    // ---- Outer border (stroke)
    defineGroup(ps, pn::GroupStroke, "Outer Border", false);
    G = pn::GroupStroke;
    defineBool(ps, pn::StrokeEnable, "Enable Outer Border", "Draws a border around the shape. It follows the corner "
               "radius and the roughened edge.", G, false);
    defineDouble(ps, pn::StrokeWidth, "Width", "Thickness of the outer border in pixels (at full resolution).", G,
                 12, 0, 2000, 0, 100, 0.5, 2);
    defineRGB(ps, pn::StrokeColor, "Color", "Colour of the outer border.", G, 1, 1, 1);
    defineDouble(ps, pn::StrokeOpacity, "Opacity", "Opacity of the outer border, in %.", G, 100, 0, 100, 0, 100, 1, 1);
    defineChoice(ps, pn::StrokePosition, "Position", "Where the border sits relative to the shape set by Width/Height. "
                 "Outside: around it (needs room, e.g. Width/Height below 100%). Center: half in, half out. Inside: "
                 "within it, shrinking the picture - use this on full-frame clips. The picture always keeps the full "
                 "Corner Radius and the border wraps it with matching corners.", G, rough::kStrokeOutside, {"Outside", "Center", "Inside"});
    defineChoice(ps, pn::StrokeTexture, "Texture", "Match Edge: the border copies the roughened edge. Smooth: the "
                 "outer side of the border stays clean and rounded. Extra Rough: adds its own roughness to the outer "
                 "side.", G, rough::kStrokeMatchEdge, {"Match Edge", "Smooth", "Extra Rough"});
    defineDouble(ps, pn::StrokeRoughness, "Extra Roughness", "How far (in pixels) the extra roughness eats into the "
                 "outer side of the border. Uses the Scale, Complexity and Evolution settings from Roughen Edges.", G,
                 6, 0, 1000, 0, 50, 0.5, 2);

    // ---- Output
    defineGroup(ps, pn::GroupOutput, "Output", false);
    G = pn::GroupOutput;
    defineDouble(ps, pn::Feather, "Feather", "Softens the final edge (pixels).", G, 0, 0, 1000, 0, 50, 0.5, 2);
    defineBool(ps, pn::Invert, "Invert", "Keep the outside of the shape instead of the inside.", G, false);
    defineChoice(ps, pn::Background, "Background", "Transparent lets tracks below show through. Solid Color fills "
                 "the cut-away area.", G, rough::kBgTransparent, {"Transparent", "Solid Color"});
    defineRGB(ps, pn::BgColor, "Background Color", "Fill colour when Background is Solid Color.", G, 0, 0, 0);
    defineChoice(ps, pn::AlphaOutput, "Alpha Output", "Premultiplied is right for Resolve. Try Straight only if you "
                 "see dark or bright fringes on the edge.", G, 0, {"Premultiplied", "Straight"});
    defineChoice(ps, pn::View, "View", "Matte shows the generated alpha in black and white.", G, rough::kViewResult,
                 {"Result", "Matte"});
    return kOfxStatOK;
}

// ---------------------------------------------------------------------------
// instance helpers

double getD(OfxParamSetHandle ps, const char* name, OfxTime t, double def = 0) {
    OfxParamHandle h; double v = def;
    if (gParam->paramGetHandle(ps, name, &h, nullptr) == kOfxStatOK) gParam->paramGetValueAtTime(h, t, &v);
    return v;
}
int getI(OfxParamSetHandle ps, const char* name, OfxTime t, int def = 0) {
    OfxParamHandle h; int v = def;
    if (gParam->paramGetHandle(ps, name, &h, nullptr) == kOfxStatOK) gParam->paramGetValueAtTime(h, t, &v);
    return v;
}
void getRGB(OfxParamSetHandle ps, const char* name, OfxTime t, double* rgb) {
    OfxParamHandle h;
    if (gParam->paramGetHandle(ps, name, &h, nullptr) == kOfxStatOK)
        gParam->paramGetValueAtTime(h, t, &rgb[0], &rgb[1], &rgb[2]);
}

rough::Params readParams(OfxImageEffectHandle effect, OfxTime t) {
    OfxParamSetHandle ps = nullptr;
    gEffect->getParamSet(effect, &ps);
    rough::Params p;
    p.shapeSource = getI(ps, pn::ShapeSource, t);
    p.sizeX = getD(ps, pn::SizeX, t, 100);
    p.sizeY = getD(ps, pn::SizeY, t, 100);
    p.posX = getD(ps, pn::PosX, t);
    p.posY = getD(ps, pn::PosY, t);
    p.radius = getD(ps, pn::Radius, t);
    p.cornerStyle = getI(ps, pn::CornerStyle, t);
    p.independentCorners = getI(ps, pn::Independent, t) != 0;
    p.radiusTL = getD(ps, pn::RadiusTL, t);
    p.radiusTR = getD(ps, pn::RadiusTR, t);
    p.radiusBL = getD(ps, pn::RadiusBL, t);
    p.radiusBR = getD(ps, pn::RadiusBR, t);

    p.edgeType = std::clamp(getI(ps, pn::EdgeType, t), 0, (int)rough::kEdgeTypeCount - 1);
    getRGB(ps, pn::EdgeColor, t, p.edgeColor);
    p.border = getD(ps, pn::Border, t, 8);
    p.edgeSharpness = getD(ps, pn::Sharpness, t, 1);
    p.fractalInfluence = getD(ps, pn::Influence, t, 1);
    p.scale = getD(ps, pn::Scale, t, 100);
    p.stretch = getD(ps, pn::Stretch, t);
    p.offsetX = getD(ps, pn::OffsetX, t);
    p.offsetY = getD(ps, pn::OffsetY, t);
    p.complexity = getD(ps, pn::Complexity, t, 2);
    p.evolution = getD(ps, pn::Evolution, t);
    p.evolutionSpeed = getD(ps, pn::EvoSpeed, t);
    p.cycleEvolution = getI(ps, pn::Cycle, t) != 0;
    p.cycleRevolutions = getI(ps, pn::CycleRevs, t, 1);
    p.randomSeed = getI(ps, pn::Seed, t);

    p.strokeEnable = getI(ps, pn::StrokeEnable, t) != 0;
    p.strokeWidth = getD(ps, pn::StrokeWidth, t, 12);
    getRGB(ps, pn::StrokeColor, t, p.strokeColor);
    p.strokeOpacity = getD(ps, pn::StrokeOpacity, t, 100) / 100.0;
    p.strokePosition = getI(ps, pn::StrokePosition, t);
    p.strokeTexture = getI(ps, pn::StrokeTexture, t);
    p.strokeRoughness = getD(ps, pn::StrokeRoughness, t, 6);

    p.feather = getD(ps, pn::Feather, t);
    p.invert = getI(ps, pn::Invert, t) != 0;
    p.background = getI(ps, pn::Background, t);
    getRGB(ps, pn::BgColor, t, p.backgroundColor);
    p.premultipliedOutput = getI(ps, pn::AlphaOutput, t) == 0;
    p.view = getI(ps, pn::View, t);
    return p;
}

void setEnabled(OfxParamSetHandle ps, const char* name, bool on) {
    OfxParamHandle h; OfxPropertySetHandle p;
    if (gParam->paramGetHandle(ps, name, &h, &p) == kOfxStatOK) gProp->propSetInt(p, kOfxParamPropEnabled, 0, on ? 1 : 0);
}

int getIValue(OfxParamSetHandle ps, const char* name) {
    OfxParamHandle h; int v = 0;
    if (gParam->paramGetHandle(ps, name, &h, nullptr) == kOfxStatOK) gParam->paramGetValue(h, &v);
    return v;
}

// Greys out controls that do nothing with the current settings.
void updateEnabled(OfxImageEffectHandle effect) {
    OfxParamSetHandle ps = nullptr;
    gEffect->getParamSet(effect, &ps);
    const bool rect = getIValue(ps, pn::ShapeSource) == rough::kShapeRoundedRect;
    const bool indep = getIValue(ps, pn::Independent) != 0;
    const int et = getIValue(ps, pn::EdgeType);
    const bool rough_ = et != rough::kEdgeClean;
    const bool color = et == rough::kEdgeRoughenColor || et == rough::kEdgeRustyColor ||
                       et == rough::kEdgePhotocopyColor;
    const bool cycle = getIValue(ps, pn::Cycle) != 0;
    const bool solid = getIValue(ps, pn::Background) == rough::kBgSolid;

    for (const char* n : {pn::SizeX, pn::SizeY, pn::PosX, pn::PosY, pn::CornerStyle, pn::Independent})
        setEnabled(ps, n, rect);
    setEnabled(ps, pn::Radius, !(rect && indep));
    for (const char* n : {pn::RadiusTL, pn::RadiusTR, pn::RadiusBL, pn::RadiusBR}) setEnabled(ps, n, rect && indep);
    for (const char* n : {pn::Border, pn::Sharpness, pn::Influence, pn::Scale, pn::Stretch, pn::OffsetX, pn::OffsetY,
                          pn::Complexity, pn::Evolution, pn::EvoSpeed, pn::Cycle, pn::Seed})
        setEnabled(ps, n, rough_);
    setEnabled(ps, pn::CycleRevs, rough_ && cycle);
    setEnabled(ps, pn::EdgeColor, rough_ && color);
    setEnabled(ps, pn::BgColor, solid);
    const bool stroke = getIValue(ps, pn::StrokeEnable) != 0;
    for (const char* n : {pn::StrokeWidth, pn::StrokeColor, pn::StrokeOpacity, pn::StrokePosition, pn::StrokeTexture})
        setEnabled(ps, n, stroke);
    setEnabled(ps, pn::StrokeRoughness, stroke && getIValue(ps, pn::StrokeTexture) == rough::kStrokeExtraRough);
}

// ---------------------------------------------------------------------------
// threading

struct PFArgs {
    int count;
    const std::function<void(int, int)>* fn;
};

void pfThread(unsigned int index, unsigned int max, void* arg) {
    const PFArgs* a = static_cast<const PFArgs*>(arg);
    int chunk = (a->count + (int)max - 1) / (int)max;
    int b = (int)index * chunk;
    int e = std::min(a->count, b + chunk);
    if (b < e) (*a->fn)(b, e);
}

rough::ParallelFor hostParallelFor() {
    return [](int count, const std::function<void(int, int)>& fn) {
        if (count <= 0) return;
        unsigned int n = 1;
        if (gThread) gThread->multiThreadNumCPUs(&n);
        n = std::min<unsigned int>(n, (unsigned int)count);
        if (!gThread || n <= 1) { fn(0, count); return; }
        PFArgs args{count, &fn};
        if (gThread->multiThread(pfThread, n, &args) != kOfxStatOK) fn(0, count);
    };
}

// ---------------------------------------------------------------------------
// actions

bool imageView(OfxPropertySetHandle img, rough::ImageView& v, std::string& components) {
    void* data = nullptr;
    gProp->propGetPointer(img, kOfxImagePropData, 0, &data);
    int b[4] = {0, 0, 0, 0};
    gProp->propGetIntN(img, kOfxImagePropBounds, 4, b);
    int rowBytes = 0;
    gProp->propGetInt(img, kOfxImagePropRowBytes, 0, &rowBytes);
    char* depth = nullptr;
    gProp->propGetString(img, kOfxImageEffectPropPixelDepth, 0, &depth);
    char* comps = nullptr;
    gProp->propGetString(img, kOfxImageEffectPropComponents, 0, &comps);
    char* premult = nullptr;
    gProp->propGetString(img, kOfxImageEffectPropPreMultiplication, 0, &premult);

    v.data = data;
    v.x1 = b[0]; v.y1 = b[1]; v.x2 = b[2]; v.y2 = b[3];
    v.rowBytes = rowBytes;
    components = comps ? comps : "";
    if (!depth) return false;
    if (!std::strcmp(depth, kOfxBitDepthFloat)) v.depth = rough::kDepthFloat;
    else if (!std::strcmp(depth, kOfxBitDepthShort)) v.depth = rough::kDepthShort;
    else if (!std::strcmp(depth, kOfxBitDepthByte)) v.depth = rough::kDepthByte;
    else return false;
    v.premultiplied = !(premult && !std::strcmp(premult, kOfxImageUnPreMultiplied));
    return data != nullptr;
}

OfxStatus render(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs) {
    OfxTime time = 0;
    gProp->propGetDouble(inArgs, kOfxPropTime, 0, &time);
    int win[4] = {0, 0, 0, 0};
    gProp->propGetIntN(inArgs, kOfxImageEffectPropRenderWindow, 4, win);
    double rs[2] = {1, 1};
    gProp->propGetDoubleN(inArgs, kOfxImageEffectPropRenderScale, 2, rs);

    OfxImageClipHandle srcClip = nullptr, dstClip = nullptr;
    gEffect->clipGetHandle(effect, kSource, &srcClip, nullptr);
    gEffect->clipGetHandle(effect, kOutput, &dstClip, nullptr);

    OfxPropertySetHandle srcImg = nullptr, dstImg = nullptr;
    if (gEffect->clipGetImage(dstClip, time, nullptr, &dstImg) != kOfxStatOK) return kOfxStatFailed;
    gEffect->clipGetImage(srcClip, time, nullptr, &srcImg); // may legitimately fail (unconnected)

    OfxStatus status = kOfxStatOK;
    try {
        rough::ImageView dst, src;
        std::string dComps, sComps;
        if (!imageView(dstImg, dst, dComps) || dComps != kOfxImageComponentRGBA) {
            status = kOfxStatErrImageFormat;
        } else {
            if (srcImg) {
                if (!imageView(srcImg, src, sComps) || sComps != kOfxImageComponentRGBA || src.depth != dst.depth)
                    status = kOfxStatErrImageFormat;
            }
            if (status == kOfxStatOK) {
                rough::Params P = readParams(effect, time);
                rough::FrameInfo F;
                OfxRectD rod{0, 0, 1920, 1080};
                if (gEffect->clipGetRegionOfDefinition(srcClip, time, &rod) != kOfxStatOK) {
                    double sz[2] = {1920, 1080};
                    OfxPropertySetHandle ep = nullptr;
                    gEffect->getPropertySet(effect, &ep);
                    gProp->propGetDoubleN(ep, kOfxImageEffectPropProjectSize, 2, sz);
                    rod = OfxRectD{0, 0, sz[0], sz[1]};
                }
                F.rodX1 = rod.x1; F.rodY1 = rod.y1; F.rodX2 = rod.x2; F.rodY2 = rod.y2;
                F.renderScaleX = rs[0]; F.renderScaleY = rs[1];
                double par = 1.0;
                gProp->propGetDouble(dstImg, kOfxImagePropPixelAspectRatio, 0, &par);
                F.pixelAspect = par > 0 ? par : 1.0;
                F.time = time;
                double fps = 0;
                OfxPropertySetHandle ep = nullptr;
                gEffect->getPropertySet(effect, &ep);
                if (gProp->propGetDouble(ep, kOfxImageEffectPropFrameRate, 0, &fps) != kOfxStatOK || fps <= 0) {
                    OfxPropertySetHandle cp = nullptr;
                    gEffect->clipGetPropertySet(srcClip, &cp);
                    if (gProp->propGetDouble(cp, kOfxImageEffectPropFrameRate, 0, &fps) != kOfxStatOK || fps <= 0)
                        fps = 24.0;
                }
                F.frameRate = fps;

                rough::Renderer r(P, F, src, dst, win[0], win[1], win[2], win[3]);
                rough::ParallelFor pf = hostParallelFor();
                r.prepare(pf);
                pf(win[3] - win[1], [&](int b, int e) { r.renderRows(win[1] + b, win[1] + e); });
            }
        }
    } catch (const std::bad_alloc&) {
        status = kOfxStatErrMemory;
    } catch (...) {
        status = kOfxStatFailed;
    }

    if (srcImg) gEffect->clipReleaseImage(srcImg);
    if (dstImg) gEffect->clipReleaseImage(dstImg);
    return status;
}

OfxStatus regionsOfInterest(OfxImageEffectHandle effect, OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
    OfxTime time = 0;
    gProp->propGetDouble(inArgs, kOfxPropTime, 0, &time);
    rough::Params P = readParams(effect, time);
    double m = rough::Renderer::sourceMargin(P);
    if (m <= 0) return kOfxStatReplyDefault;
    double roi[4];
    gProp->propGetDoubleN(inArgs, kOfxImageEffectPropRegionOfInterest, 4, roi);
    roi[0] -= m; roi[1] -= m; roi[2] += m; roi[3] += m;
    gProp->propSetDoubleN(outArgs, "OfxImageClipPropRoI_Source", 4, roi);
    return kOfxStatOK;
}

OfxStatus clipPreferences(OfxImageEffectHandle effect, OfxPropertySetHandle outArgs) {
    rough::Params P = readParams(effect, 0);
    const char* pm = kOfxImagePreMultiplied;
    if (P.view == rough::kViewMatte || P.background == rough::kBgSolid) pm = kOfxImageOpaque;
    else if (!P.premultipliedOutput) pm = kOfxImageUnPreMultiplied;
    gProp->propSetString(outArgs, kOfxImageEffectPropPreMultiplication, 0, pm);
    return kOfxStatOK;
}

OfxStatus onLoad() {
    if (!gHost) return kOfxStatErrMissingHostFeature;
    gProp = (const OfxPropertySuiteV1*)gHost->fetchSuite(gHost->host, kOfxPropertySuite, 1);
    gEffect = (const OfxImageEffectSuiteV1*)gHost->fetchSuite(gHost->host, kOfxImageEffectSuite, 1);
    gParam = (const OfxParameterSuiteV1*)gHost->fetchSuite(gHost->host, kOfxParameterSuite, 1);
    gThread = (const OfxMultiThreadSuiteV1*)gHost->fetchSuite(gHost->host, kOfxMultiThreadSuite, 1);
    if (!gProp || !gEffect || !gParam) return kOfxStatErrMissingHostFeature;
    return kOfxStatOK;
}

OfxStatus mainEntry(const Variant& v, const char* action, const void* handle, OfxPropertySetHandle inArgs,
                    OfxPropertySetHandle outArgs) {
    try {
        OfxImageEffectHandle effect = (OfxImageEffectHandle)handle;
        if (!std::strcmp(action, kOfxActionLoad)) return onLoad();
        if (!gProp || !gEffect || !gParam) return kOfxStatErrMissingHostFeature;
        if (!std::strcmp(action, kOfxActionDescribe)) return describe(effect, v);
        if (!std::strcmp(action, kOfxImageEffectActionDescribeInContext)) return describeInContext(effect, v);
        if (!std::strcmp(action, kOfxImageEffectActionRender)) return render(effect, inArgs);
        if (!std::strcmp(action, kOfxImageEffectActionGetRegionsOfInterest))
            return regionsOfInterest(effect, inArgs, outArgs);
        if (!std::strcmp(action, kOfxImageEffectActionGetClipPreferences)) return clipPreferences(effect, outArgs);
        if (!std::strcmp(action, kOfxActionCreateInstance)) { updateEnabled(effect); return kOfxStatOK; }
        if (!std::strcmp(action, kOfxActionInstanceChanged)) { updateEnabled(effect); return kOfxStatOK; }
        if (!std::strcmp(action, kOfxActionUnload) || !std::strcmp(action, kOfxActionDestroyInstance))
            return kOfxStatOK;
    } catch (const std::bad_alloc&) {
        return kOfxStatErrMemory;
    } catch (...) {
        return kOfxStatFailed;
    }
    return kOfxStatReplyDefault;
}

OfxStatus mainRoughen(const char* a, const void* h, OfxPropertySetHandle i, OfxPropertySetHandle o) {
    return mainEntry(kVariants[0], a, h, i, o);
}
OfxStatus mainRounded(const char* a, const void* h, OfxPropertySetHandle i, OfxPropertySetHandle o) {
    return mainEntry(kVariants[1], a, h, i, o);
}

void setHost(OfxHost* host) { gHost = host; }

OfxPlugin gPlugins[2] = {
    {kOfxImageEffectPluginApi, 1, kVariants[0].id, 1, 0, setHost, mainRoughen},
    {kOfxImageEffectPluginApi, 1, kVariants[1].id, 1, 0, setHost, mainRounded},
};

} // namespace

RE_EXPORT int OfxGetNumberOfPlugins(void) { return 2; }

RE_EXPORT OfxPlugin* OfxGetPlugin(int nth) {
    if (nth < 0 || nth >= 2) return nullptr;
    return &gPlugins[nth];
}
