// mini_host.cpp - a tiny OpenFX host used to smoke-test the built plug-in without Resolve.
// Loads the .ofx, runs Load/Describe/DescribeInContext/CreateInstance/InstanceChanged/
// GetClipPreferences/GetRegionsOfInterest/Render for each exported effect and writes PPMs.
//
// usage: mini_host path/to/RoughenEdges.ofx outdir [byte|short|float]

#include "ofxCore.h"
#include "ofxImageEffect.h"
#include "ofxMultiThread.h"
#include "ofxParam.h"
#include "ofxProperty.h"

#include <dlfcn.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

struct Val { std::string s; double d = 0; int i = 0; void* p = nullptr; };
struct PropSet { std::map<std::string, std::vector<Val>> m; };

static Val& slot(PropSet* ps, const char* name, int idx) {
    auto& v = ps->m[name];
    if ((int)v.size() <= idx) v.resize(idx + 1);
    return v[idx];
}
static const Val* find(PropSet* ps, const char* name, int idx) {
    auto it = ps->m.find(name);
    if (it == ps->m.end() || (int)it->second.size() <= idx) return nullptr;
    return &it->second[idx];
}

#define PS(h) reinterpret_cast<PropSet*>(h)
static OfxStatus pSetPtr(OfxPropertySetHandle h, const char* n, int i, void* v) { slot(PS(h), n, i).p = v; return kOfxStatOK; }
static OfxStatus pSetStr(OfxPropertySetHandle h, const char* n, int i, const char* v) { slot(PS(h), n, i).s = v; return kOfxStatOK; }
static OfxStatus pSetDbl(OfxPropertySetHandle h, const char* n, int i, double v) { slot(PS(h), n, i).d = v; return kOfxStatOK; }
static OfxStatus pSetInt(OfxPropertySetHandle h, const char* n, int i, int v) { slot(PS(h), n, i).i = v; slot(PS(h), n, i).d = v; return kOfxStatOK; }
static OfxStatus pSetPtrN(OfxPropertySetHandle h, const char* n, int c, void* const* v) { for (int i = 0; i < c; ++i) pSetPtr(h, n, i, v[i]); return kOfxStatOK; }
static OfxStatus pSetStrN(OfxPropertySetHandle h, const char* n, int c, const char* const* v) { for (int i = 0; i < c; ++i) pSetStr(h, n, i, v[i]); return kOfxStatOK; }
static OfxStatus pSetDblN(OfxPropertySetHandle h, const char* n, int c, const double* v) { for (int i = 0; i < c; ++i) pSetDbl(h, n, i, v[i]); return kOfxStatOK; }
static OfxStatus pSetIntN(OfxPropertySetHandle h, const char* n, int c, const int* v) { for (int i = 0; i < c; ++i) pSetInt(h, n, i, v[i]); return kOfxStatOK; }
static OfxStatus pGetPtr(OfxPropertySetHandle h, const char* n, int i, void** v) { auto x = find(PS(h), n, i); if (!x) return kOfxStatErrUnknown; *v = x->p; return kOfxStatOK; }
static OfxStatus pGetStr(OfxPropertySetHandle h, const char* n, int i, char** v) { auto x = find(PS(h), n, i); if (!x) return kOfxStatErrUnknown; *v = const_cast<char*>(x->s.c_str()); return kOfxStatOK; }
static OfxStatus pGetDbl(OfxPropertySetHandle h, const char* n, int i, double* v) { auto x = find(PS(h), n, i); if (!x) return kOfxStatErrUnknown; *v = x->d; return kOfxStatOK; }
static OfxStatus pGetInt(OfxPropertySetHandle h, const char* n, int i, int* v) { auto x = find(PS(h), n, i); if (!x) return kOfxStatErrUnknown; *v = x->i; return kOfxStatOK; }
static OfxStatus pGetPtrN(OfxPropertySetHandle h, const char* n, int c, void** v) { for (int i = 0; i < c; ++i) if (pGetPtr(h, n, i, &v[i])) return kOfxStatErrUnknown; return kOfxStatOK; }
static OfxStatus pGetStrN(OfxPropertySetHandle h, const char* n, int c, char** v) { for (int i = 0; i < c; ++i) if (pGetStr(h, n, i, &v[i])) return kOfxStatErrUnknown; return kOfxStatOK; }
static OfxStatus pGetDblN(OfxPropertySetHandle h, const char* n, int c, double* v) { for (int i = 0; i < c; ++i) if (pGetDbl(h, n, i, &v[i])) return kOfxStatErrUnknown; return kOfxStatOK; }
static OfxStatus pGetIntN(OfxPropertySetHandle h, const char* n, int c, int* v) { for (int i = 0; i < c; ++i) if (pGetInt(h, n, i, &v[i])) return kOfxStatErrUnknown; return kOfxStatOK; }
static OfxStatus pReset(OfxPropertySetHandle, const char*) { return kOfxStatOK; }
static OfxStatus pDim(OfxPropertySetHandle h, const char* n, int* c) { auto it = PS(h)->m.find(n); *c = it == PS(h)->m.end() ? 0 : (int)it->second.size(); return kOfxStatOK; }

// ---- params
struct Param { std::string type, name; PropSet props; bool has = false; double v[3] = {0, 0, 0}; };
struct ParamSet { PropSet props; std::vector<std::unique_ptr<Param>> list; Param* get(const char* n) { for (auto& p : list) if (p->name == n) return p.get(); return nullptr; } };

static OfxStatus prDefine(OfxParamSetHandle ps, const char* type, const char* name, OfxPropertySetHandle* props) {
    auto* set = reinterpret_cast<ParamSet*>(ps);
    if (set->get(name)) { std::printf("  !! duplicate param %s\n", name); return kOfxStatErrExists; }
    auto p = std::make_unique<Param>(); p->type = type; p->name = name;
    if (props) *props = reinterpret_cast<OfxPropertySetHandle>(&p->props);
    set->list.push_back(std::move(p));
    return kOfxStatOK;
}
static OfxStatus prGetHandle(OfxParamSetHandle ps, const char* name, OfxParamHandle* h, OfxPropertySetHandle* props) {
    Param* p = reinterpret_cast<ParamSet*>(ps)->get(name);
    if (!p) { std::printf("  !! unknown param %s\n", name); return kOfxStatErrUnknown; }
    *h = reinterpret_cast<OfxParamHandle>(p);
    if (props) *props = reinterpret_cast<OfxPropertySetHandle>(&p->props);
    return kOfxStatOK;
}
static OfxStatus prSetProps(OfxParamSetHandle ps, OfxPropertySetHandle* props) { *props = reinterpret_cast<OfxPropertySetHandle>(&reinterpret_cast<ParamSet*>(ps)->props); return kOfxStatOK; }
static OfxStatus prGetProps(OfxParamHandle h, OfxPropertySetHandle* props) { *props = reinterpret_cast<OfxPropertySetHandle>(&reinterpret_cast<Param*>(h)->props); return kOfxStatOK; }
static double defOf(Param* p, int i) { const Val* v = find(&p->props, kOfxParamPropDefault, i); return v ? v->d : 0; }
static OfxStatus getValueV(Param* p, va_list ap) {
    if (p->type == kOfxParamTypeDouble) { *va_arg(ap, double*) = p->has ? p->v[0] : defOf(p, 0); }
    else if (p->type == kOfxParamTypeInteger || p->type == kOfxParamTypeBoolean || p->type == kOfxParamTypeChoice) { *va_arg(ap, int*) = (int)(p->has ? p->v[0] : defOf(p, 0)); }
    else if (p->type == kOfxParamTypeRGB) { for (int i = 0; i < 3; ++i) *va_arg(ap, double*) = p->has ? p->v[i] : defOf(p, i); }
    else return kOfxStatErrUnsupported;
    return kOfxStatOK;
}
static OfxStatus prGetValue(OfxParamHandle h, ...) { va_list ap; va_start(ap, h); OfxStatus s = getValueV(reinterpret_cast<Param*>(h), ap); va_end(ap); return s; }
static OfxStatus prGetValueAtTime(OfxParamHandle h, OfxTime t, ...) { va_list ap; va_start(ap, t); OfxStatus s = getValueV(reinterpret_cast<Param*>(h), ap); va_end(ap); return s; }
static OfxStatus prUnsupported() { return kOfxStatErrUnsupported; }

// ---- effect / clips
struct Image { PropSet props; std::vector<unsigned char> buf; };
struct Clip { PropSet props; std::string name; Image* img = nullptr; double rod[4] = {0, 0, 0, 0}; };
struct Effect { PropSet props; ParamSet params; std::map<std::string, std::unique_ptr<Clip>> clips; };

static OfxStatus eGetProps(OfxImageEffectHandle e, OfxPropertySetHandle* p) { *p = reinterpret_cast<OfxPropertySetHandle>(&reinterpret_cast<Effect*>(e)->props); return kOfxStatOK; }
static OfxStatus eGetParams(OfxImageEffectHandle e, OfxParamSetHandle* p) { *p = reinterpret_cast<OfxParamSetHandle>(&reinterpret_cast<Effect*>(e)->params); return kOfxStatOK; }
static OfxStatus eClipDefine(OfxImageEffectHandle e, const char* n, OfxPropertySetHandle* p) {
    auto& c = reinterpret_cast<Effect*>(e)->clips[n]; c = std::make_unique<Clip>(); c->name = n;
    *p = reinterpret_cast<OfxPropertySetHandle>(&c->props); return kOfxStatOK;
}
static OfxStatus eClipGetHandle(OfxImageEffectHandle e, const char* n, OfxImageClipHandle* c, OfxPropertySetHandle* p) {
    auto& m = reinterpret_cast<Effect*>(e)->clips; auto it = m.find(n); if (it == m.end()) return kOfxStatErrBadIndex;
    *c = reinterpret_cast<OfxImageClipHandle>(it->second.get()); if (p) *p = reinterpret_cast<OfxPropertySetHandle>(&it->second->props); return kOfxStatOK;
}
static OfxStatus eClipProps(OfxImageClipHandle c, OfxPropertySetHandle* p) { *p = reinterpret_cast<OfxPropertySetHandle>(&reinterpret_cast<Clip*>(c)->props); return kOfxStatOK; }
static OfxStatus eClipGetImage(OfxImageClipHandle c, OfxTime, const OfxRectD*, OfxPropertySetHandle* img) {
    Clip* clip = reinterpret_cast<Clip*>(c); if (!clip->img) return kOfxStatFailed;
    *img = reinterpret_cast<OfxPropertySetHandle>(&clip->img->props); return kOfxStatOK;
}
static OfxStatus eClipRelease(OfxPropertySetHandle) { return kOfxStatOK; }
static OfxStatus eClipRoD(OfxImageClipHandle c, OfxTime, OfxRectD* r) { Clip* clip = reinterpret_cast<Clip*>(c); *r = {clip->rod[0], clip->rod[1], clip->rod[2], clip->rod[3]}; return kOfxStatOK; }
static int eAbort(OfxImageEffectHandle) { return 0; }

// ---- threads
static OfxStatus tMulti(OfxThreadFunctionV1 fn, unsigned int n, void* arg) {
    std::vector<std::thread> ts; for (unsigned i = 0; i < n; ++i) ts.emplace_back([=] { fn(i, n, arg); });
    for (auto& t : ts) t.join(); return kOfxStatOK;
}
static OfxStatus tNum(unsigned int* n) { *n = std::max(1u, std::thread::hardware_concurrency()); return kOfxStatOK; }

static OfxPropertySuiteV1 gPropSuite;
static OfxParameterSuiteV1 gParamSuite;
static OfxImageEffectSuiteV1 gEffectSuite;
static OfxMultiThreadSuiteV1 gThreadSuite;
static PropSet gHostProps;

static const void* fetchSuite(OfxPropertySetHandle, const char* name, int ver) {
    if (ver != 1) return nullptr;
    if (!std::strcmp(name, kOfxPropertySuite)) return &gPropSuite;
    if (!std::strcmp(name, kOfxParameterSuite)) return &gParamSuite;
    if (!std::strcmp(name, kOfxImageEffectSuite)) return &gEffectSuite;
    if (!std::strcmp(name, kOfxMultiThreadSuite)) return &gThreadSuite;
    return nullptr;
}

static void initSuites() {
    std::memset(&gPropSuite, 0, sizeof gPropSuite);
    gPropSuite.propSetPointer = pSetPtr; gPropSuite.propSetString = pSetStr; gPropSuite.propSetDouble = pSetDbl; gPropSuite.propSetInt = pSetInt;
    gPropSuite.propSetPointerN = pSetPtrN; gPropSuite.propSetStringN = pSetStrN; gPropSuite.propSetDoubleN = pSetDblN; gPropSuite.propSetIntN = pSetIntN;
    gPropSuite.propGetPointer = pGetPtr; gPropSuite.propGetString = pGetStr; gPropSuite.propGetDouble = pGetDbl; gPropSuite.propGetInt = pGetInt;
    gPropSuite.propGetPointerN = pGetPtrN; gPropSuite.propGetStringN = pGetStrN; gPropSuite.propGetDoubleN = pGetDblN; gPropSuite.propGetIntN = pGetIntN;
    gPropSuite.propReset = pReset; gPropSuite.propGetDimension = pDim;
    std::memset(&gParamSuite, 0, sizeof gParamSuite);
    gParamSuite.paramDefine = prDefine; gParamSuite.paramGetHandle = prGetHandle; gParamSuite.paramSetGetPropertySet = prSetProps;
    gParamSuite.paramGetPropertySet = prGetProps; gParamSuite.paramGetValue = prGetValue; gParamSuite.paramGetValueAtTime = prGetValueAtTime;
    std::memset(&gEffectSuite, 0, sizeof gEffectSuite);
    gEffectSuite.getPropertySet = eGetProps; gEffectSuite.getParamSet = eGetParams; gEffectSuite.clipDefine = eClipDefine;
    gEffectSuite.clipGetHandle = eClipGetHandle; gEffectSuite.clipGetPropertySet = eClipProps; gEffectSuite.clipGetImage = eClipGetImage;
    gEffectSuite.clipReleaseImage = eClipRelease; gEffectSuite.clipGetRegionOfDefinition = eClipRoD; gEffectSuite.abort = eAbort;
    std::memset(&gThreadSuite, 0, sizeof gThreadSuite);
    gThreadSuite.multiThread = tMulti; gThreadSuite.multiThreadNumCPUs = tNum;
    (void)prUnsupported;
}

static int bytesPer(const std::string& d) { return d == kOfxBitDepthFloat ? 4 : d == kOfxBitDepthShort ? 2 : 1; }

static void makeImage(Image& im, int w, int h, const std::string& depth, bool fill) {
    int bpc = bytesPer(depth);
    int rowBytes = w * 4 * bpc;
    im.buf.assign((size_t)rowBytes * h, 0);
    for (int y = 0; y < h && fill; ++y)
        for (int x = 0; x < w; ++x) {
            float c[4] = {0.15f + 0.7f * x / w, 0.25f + 0.5f * y / h, (((x / 60) + (y / 60)) & 1) ? 0.75f : 0.45f, 1.f};
            for (int k = 0; k < 4; ++k) {
                size_t o = (size_t)y * rowBytes + ((size_t)x * 4 + k) * bpc;
                if (bpc == 4) std::memcpy(&im.buf[o], &c[k], 4);
                else if (bpc == 2) { uint16_t v = (uint16_t)std::lround(c[k] * 65535); std::memcpy(&im.buf[o], &v, 2); }
                else im.buf[o] = (unsigned char)std::lround(c[k] * 255);
            }
        }
    PropSet* p = &im.props;
    pSetPtr((OfxPropertySetHandle)p, kOfxImagePropData, 0, im.buf.data());
    int b[4] = {0, 0, w, h};
    pSetIntN((OfxPropertySetHandle)p, kOfxImagePropBounds, 4, b);
    pSetIntN((OfxPropertySetHandle)p, kOfxImagePropRegionOfDefinition, 4, b);
    pSetInt((OfxPropertySetHandle)p, kOfxImagePropRowBytes, 0, rowBytes);
    pSetStr((OfxPropertySetHandle)p, kOfxImageEffectPropPixelDepth, 0, depth.c_str());
    pSetStr((OfxPropertySetHandle)p, kOfxImageEffectPropComponents, 0, kOfxImageComponentRGBA);
    pSetStr((OfxPropertySetHandle)p, kOfxImageEffectPropPreMultiplication, 0, kOfxImagePreMultiplied);
    pSetDbl((OfxPropertySetHandle)p, kOfxImagePropPixelAspectRatio, 0, 1.0);
}

static void writePPM(const Image& im, int w, int h, const std::string& depth, const std::string& path) {
    int bpc = bytesPer(depth); int rowBytes = w * 4 * bpc;
    FILE* f = std::fopen(path.c_str(), "wb"); std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = h - 1; y >= 0; --y)
        for (int x = 0; x < w; ++x) {
            float c[4];
            for (int k = 0; k < 4; ++k) {
                size_t o = (size_t)y * rowBytes + ((size_t)x * 4 + k) * bpc;
                if (bpc == 4) std::memcpy(&c[k], &im.buf[o], 4);
                else if (bpc == 2) { uint16_t v; std::memcpy(&v, &im.buf[o], 2); c[k] = v / 65535.f; }
                else c[k] = im.buf[o] / 255.f;
            }
            float bg = (((x / 16) + (y / 16)) & 1) ? 0.35f : 0.22f;
            for (int k = 0; k < 3; ++k) { float v = std::fmin(1.f, std::fmax(0.f, c[k] + bg * (1 - c[3]))); std::fputc((int)std::lround(std::pow(v, 1 / 2.2f) * 255), f); }
        }
    std::fclose(f);
}

static void setParam(Effect& e, const char* name, double a, double b = 0, double c = 0) {
    Param* p = e.params.get(name);
    if (!p) { std::printf("  !! cannot set unknown param %s\n", name); return; }
    p->has = true; p->v[0] = a; p->v[1] = b; p->v[2] = c;
}

int main(int argc, char** argv) {
    if (argc < 3) { std::printf("usage: %s plugin.ofx outdir [byte|short|float]\n", argv[0]); return 2; }
    std::string depth = kOfxBitDepthFloat;
    if (argc > 3) depth = !std::strcmp(argv[3], "byte") ? kOfxBitDepthByte : !std::strcmp(argv[3], "short") ? kOfxBitDepthShort : kOfxBitDepthFloat;
    initSuites();
    void* lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!lib) { std::printf("dlopen failed: %s\n", dlerror()); return 1; }
    auto getN = (int (*)())dlsym(lib, "OfxGetNumberOfPlugins");
    auto getP = (OfxPlugin * (*)(int)) dlsym(lib, "OfxGetPlugin");
    if (!getN || !getP) { std::printf("missing OFX entry points\n"); return 1; }
    OfxHost host{reinterpret_cast<OfxPropertySetHandle>(&gHostProps), fetchSuite};
    int n = getN();
    std::printf("plug-ins exported: %d\n", n);
    int failures = 0;
    for (int i = 0; i < n; ++i) {
        OfxPlugin* pl = getP(i);
        std::printf("[%d] %s v%u.%u api=%s\n", i, pl->pluginIdentifier, pl->pluginVersionMajor, pl->pluginVersionMinor, pl->pluginApi);
        pl->setHost(&host);
        auto call = [&](const char* action, Effect* e, PropSet* in, PropSet* out) {
            OfxStatus s = pl->mainEntry(action, e, (OfxPropertySetHandle)in, (OfxPropertySetHandle)out);
            bool ok = s == kOfxStatOK || s == kOfxStatReplyDefault;
            std::printf("  %-44s -> %d%s\n", action, s, ok ? "" : "  FAIL");
            if (!ok) ++failures;
            return s;
        };
        Effect e;
        call(kOfxActionLoad, nullptr, nullptr, nullptr);
        call(kOfxActionDescribe, &e, nullptr, nullptr);
        char* label = nullptr; pGetStr((OfxPropertySetHandle)&e.props, kOfxPropLabel, 0, &label);
        char* group = nullptr; pGetStr((OfxPropertySetHandle)&e.props, kOfxImageEffectPluginPropGrouping, 0, &group);
        std::printf("  label='%s' group='%s'\n", label, group);
        PropSet ctx; pSetStr((OfxPropertySetHandle)&ctx, kOfxImageEffectPropContext, 0, kOfxImageEffectContextFilter);
        call(kOfxImageEffectActionDescribeInContext, &e, &ctx, nullptr);
        std::printf("  clips: "); for (auto& c : e.clips) std::printf("%s ", c.first.c_str()); std::printf("\n");
        std::printf("  %zu params:\n", e.params.list.size());
        for (auto& p : e.params.list) {
            const Val* lab = find(&p->props, kOfxPropLabel, 0);
            const Val* par = find(&p->props, kOfxParamPropParent, 0);
            std::string opts;
            if (p->type == kOfxParamTypeChoice) { auto it = p->props.m.find(kOfxParamPropChoiceOption); if (it != p->props.m.end()) for (auto& o : it->second) opts += o.s + "|"; }
            std::printf("    %-20s %-18s %-24s parent=%-13s def=%g %s\n", p->name.c_str(), p->type.c_str() + 12,
                        lab ? lab->s.c_str() : "?", par ? par->s.c_str() : "-", defOf(p.get(), 0), opts.c_str());
        }

        const int W = 1280, H = 720;
        Image src, dst; makeImage(src, W, H, depth, true); makeImage(dst, W, H, depth, false);
        for (auto& c : e.clips) { c.second->rod[2] = W; c.second->rod[3] = H; }
        e.clips[kOfxImageEffectSimpleSourceClipName]->img = &src;
        e.clips[kOfxImageEffectOutputClipName]->img = &dst;
        pSetDbl((OfxPropertySetHandle)&e.props, kOfxImageEffectPropFrameRate, 0, 25.0);
        double ps[2] = {W, H}; pSetDblN((OfxPropertySetHandle)&e.props, kOfxImageEffectPropProjectSize, 2, ps);

        call(kOfxActionCreateInstance, &e, nullptr, nullptr);
        PropSet ic; pSetStr((OfxPropertySetHandle)&ic, kOfxPropName, 0, "edgeType"); pSetStr((OfxPropertySetHandle)&ic, kOfxPropType, 0, kOfxTypeParameter);
        pSetStr((OfxPropertySetHandle)&ic, kOfxPropChangeReason, 0, kOfxChangeUserEdited);
        call(kOfxActionInstanceChanged, &e, &ic, nullptr);
        auto enabled = [&](const char* nm) { const Val* v = find(&e.params.get(nm)->props, kOfxParamPropEnabled, 0); return v ? v->i : -1; };
        std::printf("  enabled: cornerRadius=%d radiusTopLeft=%d border=%d edgeColor=%d backgroundColor=%d\n",
                    enabled("cornerRadius"), enabled("radiusTopLeft"), enabled("border"), enabled("edgeColor"), enabled("backgroundColor"));

        PropSet cpOut; call(kOfxImageEffectActionGetClipPreferences, &e, nullptr, &cpOut);
        const Val* pm = find(&cpOut, kOfxImageEffectPropPreMultiplication, 0);
        std::printf("  output premultiplication: %s\n", pm ? pm->s.c_str() : "(unset)");

        // Render the defaults, then a tweaked configuration.
        auto renderTo = [&](const std::string& tag) {
            PropSet in;
            pSetDbl((OfxPropertySetHandle)&in, kOfxPropTime, 0, 10);
            int win[4] = {0, 0, W, H}; pSetIntN((OfxPropertySetHandle)&in, kOfxImageEffectPropRenderWindow, 4, win);
            double rs[2] = {1, 1}; pSetDblN((OfxPropertySetHandle)&in, kOfxImageEffectPropRenderScale, 2, rs);
            pSetStr((OfxPropertySetHandle)&in, kOfxImageEffectPropFieldToRender, 0, kOfxImageFieldNone);
            call(kOfxImageEffectActionRender, &e, &in, nullptr);
            std::string path = std::string(argv[2]) + "/host_" + std::to_string(i) + "_" + tag + ".ppm";
            writePPM(dst, W, H, depth, path);
        };
        renderTo("defaults");
        setParam(e, "cornerRadius", 70); setParam(e, "width", 70); setParam(e, "height", 75); setParam(e, "positionX", -8);
        setParam(e, "edgeType", 2); setParam(e, "border", 18); setParam(e, "edgeColor", 0.95, 0.75, 0.2);
        setParam(e, "evolutionSpeed", 45);
        renderTo("tweaked");

        // Clip Alpha mode needs an expanded region of interest.
        setParam(e, "shapeSource", 1); setParam(e, "cornerRadius", 40);
        PropSet roiIn, roiOut;
        pSetDbl((OfxPropertySetHandle)&roiIn, kOfxPropTime, 0, 0);
        double r[4] = {0, 0, W, H}; pSetDblN((OfxPropertySetHandle)&roiIn, kOfxImageEffectPropRegionOfInterest, 4, r);
        double rs[2] = {1, 1}; pSetDblN((OfxPropertySetHandle)&roiIn, kOfxImageEffectPropRenderScale, 2, rs);
        call(kOfxImageEffectActionGetRegionsOfInterest, &e, &roiIn, &roiOut);
        double got[4] = {0, 0, 0, 0}; pGetDblN((OfxPropertySetHandle)&roiOut, "OfxImageClipPropRoI_Source", 4, got);
        std::printf("  RoI in Clip Alpha mode: %g %g %g %g\n", got[0], got[1], got[2], got[3]);
        renderTo("clipalpha");

        call(kOfxActionDestroyInstance, &e, nullptr, nullptr);
        call(kOfxActionUnload, nullptr, nullptr, nullptr);
    }
    std::printf(failures ? "FAILURES: %d\n" : "all actions OK\n", failures);
    return failures ? 1 : 0;
}
