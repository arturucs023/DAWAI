// DAWAI Studio GUI - rediseno completo (vista Session / Arrangement / Piano Roll /
// Mixer / Learn) sobre un ??nico lienzo owner-drawn. Toda accion pasa por el
// Dispatcher: esta GUI es un cliente mas de la misma API que MCP/API/SDK.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>
#include "audio/Wasapi.hpp"
#include "audio/Wav.hpp"
#include "core/Commands.hpp"

#pragma comment(linker, "/SUBSYSTEM:WINDOWS")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "avrt.lib")
#pragma comment(lib, "uuid.lib")

using namespace daw::core;
namespace json = daw::json;
namespace fs = std::filesystem;

// ---------------------------------------------------------------- estado
static Dispatcher g_d;
static std::unique_ptr<daw::audio::WasapiEngine> g_engine;
static std::unique_ptr<daw::audio::WasapiEngine> g_previewEngine;
static HWND g_main = nullptr;
static HFONT g_font = nullptr, g_fontBold = nullptr, g_fontBig = nullptr, g_fontMono = nullptr;
static bool g_themeDark = true;
static int g_view = 0; // 0 Session 1 Arrangement 2 Piano 3 Mixer 4 Learn
static const char* kViews[] = {"SESSION", "ARRANGEMENT", "PIANO ROLL", "MIXER", "RACK", "AUTOMATION", "LIBRARY", "AI PRODUCER", "LEARN"};
static int64_t g_selTrack = 0, g_selClip = 0, g_selNote = 0;
static int g_browserCat = 0; // 0 instruments 1 drums 2 fx 3 samples 4 favorites
static bool g_showSettings = false;
static int g_deviceIdx = -1;
static std::vector<std::string> g_devices;
static int g_rackSteps = 16;
static int g_autoSelLane = -1;
static std::vector<json::Value> g_autoLanes;
static std::vector<json::Value> g_libraries;
static std::vector<json::Value> g_collections;
static std::string g_aiInput;
static bool g_aiFocus = false;
static std::vector<std::string> g_aiLog;
static int g_keyH = 12;
static int g_pianoTool = 0; // 0 draw 1 erase
static std::vector<json::Value> g_fxList;
static int64_t g_rollScrollTick = 0;
static double g_zoom = 0.5; // ticks por pixel en Arrangement
static bool g_searchFocus = false;
static std::string g_search;
static std::string g_status = "Listo - todos los comandos pasan por el dispatcher";
static std::string g_deviceName = "sin dispositivo";
static bool g_dragging = false;
static int g_dragKind = 0; // 1 fader, 2 pan, 3 playhead
static int g_dragTrackIdx = -1;
static int g_dragY0 = 0;
static double g_dragVal0 = 0;
static std::string g_hover = ""; // id estable del control bajo el cursor
struct Toast { std::string msg; COLORREF c; int ttl; };
static std::vector<Toast> g_toasts;

static const int kTopH = 62, kTabsH = 36, kSideW = 238, kStatusH = 30;
static const int kTrackRowH = 62, kTrackHeadW = 196, kSlotW = 132;

struct Palette {
    COLORREF bg, panel, panel2, text, dim, accent, grid, line, green, blue, red, sel;
};
static const Palette kDark{
    RGB(24,25,29), RGB(35,36,43), RGB(44,46,55), RGB(233,235,241), RGB(145,150,165),
    RGB(255,143,42), RGB(53,55,66), RGB(70,73,88), RGB(88,205,130), RGB(82,162,240),
    RGB(240,86,86), RGB(255,178,70)};
static const Palette kLight{
    RGB(238,239,243), RGB(250,250,252), RGB(226,228,235), RGB(34,36,44), RGB(110,114,128),
    RGB(232,120,26), RGB(206,210,220), RGB(180,185,198), RGB(40,170,95), RGB(40,120,215),
    RGB(210,60,60), RGB(230,145,20)};
static const Palette& P() { return g_themeDark ? kDark : kLight; }
static const COLORREF kColors[] = {
    RGB(255,143,42), RGB(62,196,196), RGB(163,112,224), RGB(96,205,120),
    RGB(86,148,245), RGB(235,120,165), RGB(238,198,78), RGB(110,220,205)};
static COLORREF trackColor(size_t i) { return kColors[i % 8]; }
static COLORREF blend(COLORREF a, COLORREF b, double t) {
    auto ch = [](BYTE x, BYTE y, double u) { return static_cast<BYTE>(x + (y - x) * u); };
    return RGB(ch(GetRValue(a), GetRValue(b), t), ch(GetGValue(a), GetGValue(b), t),
               ch(GetBValue(a), GetBValue(b), t));
}

struct Tr {
    int64_t id = 0;
    std::string name, kind, inst;
    double gain = 0, pan = 0;
    bool mute = false, solo = false;
};
struct Cl {
    int64_t trackId = 0, id = 0, start = 0, len = 0;
    bool audio = false;
    std::string name;
};
struct Mini { int64_t start = 0, len = 0; int pitch = 60; };
static std::map<int64_t, std::vector<float>> g_clipPeaks;
static std::map<int64_t, std::vector<Mini>> g_clipMinis;
struct UiMarker { int64_t id = 0, tick = 0; std::string name; };
static std::vector<UiMarker> g_markers;
struct Nt { int64_t id = 0, start = 0, len = 0; int pitch = 60, vel = 100; };
struct BItem {
    std::string kind, id, label, sub, path;
    bool loadable = false;
};
static std::vector<Tr> g_tracks;
static std::vector<Cl> g_clips;
static std::vector<Nt> g_notes;
static std::vector<BItem> g_browser;
static int g_browserSel = -1;
static std::vector<json::Value> g_lessons;

static CallContext ctx() {
    CallContext c;
    c.permissions = {"read", "edit", "delete", "export", "file"};
    c.confirm = true;
    c.actor = "studio-gui";
    return c;
}
static ExecResult ex(const std::string& cmd, json::Value p = json::Value::object()) {
    return g_d.execute(cmd, p, ctx());
}

static void allowParentDir(const std::string& filePath) {
    std::error_code ec;
    fs::path p = fs::absolute(fs::path(filePath), ec);
    if (ec) p = fs::path(filePath);
    if (p.has_parent_path()) g_d.allowDir(p.parent_path().string());
}
static std::string sOf(const json::Value* v, const char* def = "") {
    return v && v->isString() ? v->asString() : std::string(def);
}
static double dOf(const json::Value* v, double def = 0) {
    return v && v->isNumber() ? v->asDouble() : def;
}
static int64_t iOf(const json::Value* v, int64_t def = 0) {
    return v && v->isNumber() ? v->asInt() : def;
}
static bool bOf(const json::Value* v, bool def = false) {
    return v && v->isBool() ? v->asBool() : def;
}
static json::Value obj(std::initializer_list<std::pair<const char*, json::Value>> kv = {}) {
    json::Value j = json::Value::object();
    for (const auto& kvp : kv) j.set(kvp.first, kvp.second);
    return j;
}
static void setStatus(const std::string& s) { g_status = s; InvalidateRect(g_main, nullptr, FALSE); }
static void toast(const std::string& m, COLORREF c) {
    g_toasts.push_back({m, c, 32});
    if (g_toasts.size() > 4) g_toasts.erase(g_toasts.begin());
}
static void setStatusToast(const std::string& s, bool ok) {
    setStatus(s);
    toast(s, ok ? P().green : P().red);
}

static void refreshTracks() {
    g_tracks.clear();
    auto r = ex("track.list");
    if (!r.ok || !r.result.isArray()) return;
    for (const auto& t : r.result.asArray()) {
        Tr x;
        x.id = iOf(t.find("id"));
        x.name = sOf(t.find("name"), "Pista");
        x.kind = sOf(t.find("kind"));
        x.gain = dOf(t.find("gainDb"));
        x.pan = dOf(t.find("pan"));
        x.mute = bOf(t.find("mute"));
        x.solo = bOf(t.find("solo"));
        if (const json::Value* ins = t.find("instrument")) {
            if (!ins->isNull()) {
                std::string k = sOf(ins->find("kind"));
                std::string pr = sOf(ins->find("preset"));
                if (k.rfind("dawai.sampler:", 0) == 0) x.inst = fs::path(k.substr(14)).filename().string();
                else if (!pr.empty()) x.inst = pr;
                else if (!k.empty()) x.inst = k.substr(k.find(':') == std::string::npos ? 0 : k.find(':') + 1);
            }
        }
        g_tracks.push_back(std::move(x));
    }
}
static void refreshClips() {
    g_clips.clear();
    for (const auto& t : g_tracks) {
        auto r = ex("clip.list", obj({{"trackId", json::Value::integer(t.id)}}));
        if (!r.ok || !r.result.isArray()) continue;
        for (const auto& c : r.result.asArray()) {
            Cl x;
            x.trackId = t.id;
            x.id = iOf(c.find("id"));
            x.start = iOf(c.find("startTick"));
            x.len = iOf(c.find("lengthTicks"));
            x.name = sOf(c.find("name"), "Clip");
            x.audio = sOf(c.find("kind")) == "audio";
            g_clips.push_back(std::move(x));
        }
    }
    std::sort(g_clips.begin(), g_clips.end(), [](const Cl& a, const Cl& b) {
        return a.start < b.start || (a.start == b.start && a.trackId < b.trackId);
    });
}
static void refreshNotes() {
    g_notes.clear();
    if (!g_selClip) return;
    int64_t tid = 0;
    for (const auto& c : g_clips) if (c.id == g_selClip) { tid = c.trackId; break; }
    if (!tid) return;
    auto p = json::Value::object();
    p.set("trackId", json::Value::integer(tid));
    p.set("clipId", json::Value::integer(g_selClip));
    auto r = ex("midi.get_clip", p);
    if (!r.ok || !r.result.find("notes") || !r.result.find("notes")->isArray()) return;
    for (const auto& n : r.result.find("notes")->asArray()) {
        Nt x;
        x.id = iOf(n.find("id"));
        x.pitch = static_cast<int>(iOf(n.find("pitch"), 60));
        x.start = iOf(n.find("startTick"));
        x.len = iOf(n.find("lengthTicks"));
        x.vel = static_cast<int>(iOf(n.find("velocity"), 100));
        g_notes.push_back(std::move(x));
    }
}
static void refreshBrowser() {
    g_browser.clear();
    auto instR = ex("instruments.list");
    if (instR.ok && instR.result.isArray()) {
        for (const auto& e : instR.result.asArray()) {
            BItem it;
            std::string id = sOf(e.find("id"));
            if (id == "dawai.sampler") continue;
            it.kind = "native";
            it.id = id;
            it.label = sOf(e.find("name"), id.c_str());
            it.sub = sOf(e.find("category"), "Instrumento nativo");
            it.loadable = true;
            g_browser.push_back(std::move(it));
        }
    }
    auto libR = ex("library.search", obj({{"limit", json::Value::integer(300)}}));
    if (libR.ok && libR.result.isArray()) {
        for (const auto& e : libR.result.asArray()) {
            BItem it;
            it.kind = "sample";
            it.path = sOf(e.find("path"));
            it.id = it.path;
            it.label = sOf(e.find("name"), fs::path(it.path).filename().string().c_str());
            char sub[128];
            std::snprintf(sub, sizeof(sub), "%.1fs | %s", dOf(e.find("durationSeconds")),
                          sOf(e.find("format"), "audio"));
            it.sub = sub;
            it.loadable = bOf(e.find("readable"), true);
            g_browser.push_back(std::move(it));
        }
    }
    auto les = ex("learn.list");
    if (les.ok && les.result.isArray()) g_lessons = les.result.asArray();
    if (g_browserSel >= static_cast<int>(g_browser.size())) g_browserSel = -1;
}
static void refreshClipContent() {
    g_clipPeaks.clear();
    g_clipMinis.clear();
    int budget = 120;
    for (const auto& c : g_clips) {
        if (budget-- <= 0) break;
        if (c.audio) {
            auto p = obj();
            p.set("trackId", json::Value::integer(c.trackId));
            p.set("clipId", json::Value::integer(c.id));
            p.set("buckets", json::Value::integer(48));
            auto r = ex("clip.waveform", p);
            if (r.ok && r.result.find("peaks") && r.result.find("peaks")->isArray()) {
                std::vector<float> v;
                for (const auto& x : r.result.find("peaks")->asArray())
                    v.push_back(static_cast<float>(x.asDouble()));
                g_clipPeaks[c.id] = std::move(v);
            }
        } else {
            auto p = obj();
            p.set("trackId", json::Value::integer(c.trackId));
            p.set("clipId", json::Value::integer(c.id));
            auto r = ex("midi.get_clip", p);
            if (r.ok && r.result.find("notes") && r.result.find("notes")->isArray()) {
                std::vector<Mini> v;
                int n = 0;
                for (const auto& x : r.result.find("notes")->asArray()) {
                    if (++n > 300) break;
                    Mini m;
                    m.start = iOf(x.find("startTick"));
                    m.len = iOf(x.find("lengthTicks"));
                    m.pitch = static_cast<int>(iOf(x.find("pitch"), 60));
                    v.push_back(m);
                }
                g_clipMinis[c.id] = std::move(v);
            }
        }
    }
    g_markers.clear();
    auto mr = ex("marker.list");
    if (mr.ok && mr.result.isArray()) {
        for (const auto& m : mr.result.asArray()) {
            UiMarker mk;
            mk.id = iOf(m.find("id"));
            mk.tick = iOf(m.find("tick"));
            mk.name = sOf(m.find("name"), "M");
            g_markers.push_back(std::move(mk));
        }
    }
}
static void refreshAll() {
    refreshTracks();
    refreshClips();
    if (g_selClip) refreshNotes();
    refreshClipContent();
    InvalidateRect(g_main, nullptr, FALSE);
}

// ---------------------------------------------------------------- dibujo
struct DB {
    HDC dc = nullptr; HBITMAP bmp = nullptr; HGDIOBJ old = nullptr; bool on = false;
    void begin(HDC scr, const RECT& rc) {
        int w = std::max(1, static_cast<int>(rc.right - rc.left));
        int h = std::max(1, static_cast<int>(rc.bottom - rc.top));
        dc = CreateCompatibleDC(scr);
        if (!dc) return;
        bmp = CreateCompatibleBitmap(scr, w, h);
        if (!bmp) { DeleteDC(dc); dc = nullptr; return; }
        old = SelectObject(dc, bmp);
        on = true;
    }
    void end(HDC scr) {
        if (!on) return;
        BitBlt(scr, 0, 0, 1920, 1200, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old); DeleteObject(bmp); DeleteDC(dc);
        on = false;
    }
};
static void fill(HDC h, int x, int y, int w, int ht, COLORREF c) {
    RECT r{x, y, x + w, y + ht}; HBRUSH b = CreateSolidBrush(c);
    FillRect(h, &r, b); DeleteObject(b);
}
static void line(HDC h, int x1, int y1, int x2, int y2, COLORREF c, int w = 1) {
    HPEN p = CreatePen(PS_SOLID, w, c), op = (HPEN)SelectObject(h, p);
    MoveToEx(h, x1, y1, nullptr); LineTo(h, x2, y2);
    SelectObject(h, op); DeleteObject(p);
}
static void roundBox(HDC h, int x, int y, int w, int ht, int rad, COLORREF fillC, COLORREF edge) {
    RECT r{x, y, x + w, y + ht};
    HBRUSH b = CreateSolidBrush(fillC); HPEN p = CreatePen(PS_SOLID, 1, edge);
    HBRUSH ob = (HBRUSH)SelectObject(h, b); HPEN op = (HPEN)SelectObject(h, p);
    RoundRect(h, r.left, r.top, r.right, r.bottom, rad, rad);
    SelectObject(h, ob); SelectObject(h, op); DeleteObject(b); DeleteObject(p);
}
static void text(HDC h, int x, int y, const std::string& s, COLORREF c, HFONT f = nullptr, bool center = false, int w = 0) {
    HFONT use = f ? f : g_font;
    HFONT of = (HFONT)SelectObject(h, use);
    SetBkMode(h, TRANSPARENT); SetTextColor(h, c);
    if (center) {
        RECT r{x, y, x + w, y + 24};
        DrawTextA(h, s.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        TextOutA(h, x, y, s.c_str(), static_cast<int>(s.size()));
    }
    SelectObject(h, of);
}
static RECT buttonRect(int idx) {
    // 0 play, 1 stop, 2 rec, 3 test, 4 render, 5 save, 6 load, 7 theme, 8 tempo-, 9 tempo+, 10 ajustes
    int xs[] = {158, 206, 254, 316, 430, 530, 618, 706, 0, 0, 756};
    int ws[] = {42, 42, 42, 100, 88, 80, 80, 44, 0, 0, 70};
    if (idx == 8) return RECT{832, 14, 866, 48};
    if (idx == 9) return RECT{968, 14, 1002, 48};
    return RECT{xs[idx], 14, xs[idx] + ws[idx], 48};
}
static void drawGlyph(HDC h, int cx, int cy, char kind, COLORREF c) {
    HPEN p = CreatePen(PS_SOLID, 2, c), op = (HPEN)SelectObject(h, p);
    HBRUSH b = CreateSolidBrush(c), ob = (HBRUSH)SelectObject(h, b);
    if (kind == '>') { POINT t[]{{cx - 4, cy - 5}, {cx - 4, cy + 5}, {cx + 5, cy}}; Polygon(h, t, 3); }
    else if (kind == '#') Rectangle(h, cx - 4, cy - 4, cx + 5, cy + 5);
    else if (kind == 'o') Ellipse(h, cx - 4, cy - 4, cx + 5, cy + 5);
    else if (kind == 's') { MoveToEx(h, cx - 5, cy + 3, nullptr); LineTo(h, cx - 2, cy - 3); LineTo(h, cx + 1, cy + 1); LineTo(h, cx + 5, cy - 4); }
    else if (kind == 'd') { MoveToEx(h, cx - 4, cy - 4, nullptr); LineTo(h, cx - 4, cy + 4); LineTo(h, cx + 4, cy + 4); MoveToEx(h, cx - 4, cy, nullptr); LineTo(h, cx + 2, cy); }
    else if (kind == 'g') { Ellipse(h, cx - 5, cy - 5, cx + 5, cy + 5); MoveToEx(h, cx, cy, nullptr); LineTo(h, cx + 3, cy - 3); }
    SelectObject(h, ob); SelectObject(h, op); DeleteObject(b); DeleteObject(p);
}
static void drawButton(HDC h, RECT r, const char* label, bool hot, COLORREF c, HFONT f = nullptr, char glyph = 0) {
    bool hov = g_hover == std::string("btn:") + label;
    roundBox(h, r.left, r.top, r.right - r.left, r.bottom - r.top, 4,
             hot ? blend(c, P().text, 0.18) : (hov ? blend(c, P().sel, 0.25) : c),
             hov ? P().sel : blend(c, P().bg, 0.25));
    int cx = (r.left + r.right) / 2;
    if (glyph) {
        drawGlyph(h, label && *label ? cx - 22 : cx, (r.top + r.bottom) / 2, glyph, P().bg);
        if (label && *label) text(h, r.left + 4, r.top + 1, label, P().bg, f ? f : g_fontBold, true, r.right - r.left - 8);
    } else {
        text(h, r.left + 4, r.top + 1, label, P().bg, f ? f : g_fontBold, true, r.right - r.left - 8);
    }
}
static bool inRect(int x, int y, RECT r) { return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom; }

static void drawMeter(HDC h, int x, int y, int w, int ht, float peak, bool vertical) {
    int segs = vertical ? 16 : 10;
    for (int i = 0; i < segs; ++i) {
        double level = static_cast<double>(i + 1) / segs;
        bool on = peak >= static_cast<float>(level * 0.9);
        COLORREF c = on ? (i >= segs - 2 ? P().red : (i >= segs - 5 ? P().sel : P().green))
                        : blend(P().panel, P().bg, 0.5);
        if (vertical) {
            int sh = ht / segs;
            fill(h, x, y + ht - (i + 1) * sh, w, sh - 2, c);
        } else {
            int sw = w / segs;
            fill(h, x + i * sw, y, sw - 2, ht, c);
        }
    }
}
static void drawKnob(HDC h, int cx, int cy, int rad, double val, COLORREF c) {
    HBRUSH b = CreateSolidBrush(P().panel2), ob = (HBRUSH)SelectObject(h, b);
    Ellipse(h, cx - rad, cy - rad, cx + rad, cy + rad);
    SelectObject(h, ob); DeleteObject(b);
    double ang = 3.14159 * (0.75 + (val + 1.0) / 2.0 * 1.5);
    line(h, cx, cy, cx + static_cast<int>(std::cos(ang) * (rad - 3)),
         cy + static_cast<int>(std::sin(ang) * (rad - 3)), c, 2);
}
static std::string fmtDb(double db) {
    char b[32];
    std::snprintf(b, sizeof(b), "%+.1f dB", db);
    return b;
}
static int64_t barTicks() { return 960LL * g_d.project().timeSigNumerator * 4 / std::max(1, g_d.project().timeSigDenominator); }
static void zoomFit(int W) {
    int64_t end = 0;
    for (const auto& c : g_clips) end = std::max(end, c.start + c.len);
    if (end <= 0) end = barTicks() * 8;
    int avail = std::max(200, W - kSideW - 40);
    g_zoom = std::max(0.05, std::min(4.0, static_cast<double>(end) / avail));
}
static int posTick() {
    int sr = g_engine ? g_engine->sampleRate() : 0;
    return sr > 0 ? daw::audio::samplesToTicks(g_d.project(), g_engine->positionSamples(), sr) : 0;
}

static void drawTop(HDC h, int W) {
    fill(h, 0, 0, W, kTopH, P().panel);
    line(h, 0, kTopH - 1, W, kTopH - 1, P().line);
    fill(h, 0, 0, 8, kTopH, P().accent);
    text(h, 20, 8, "DAWAI", P().text, g_fontBig);
    text(h, 22, 34, "STUDIO | AI-NATIVE", P().dim, g_fontMono);
    bool playing = g_engine && g_engine->isPlaying();
    drawButton(h, buttonRect(0), playing ? "STOP" : "PLAY", true, playing ? P().accent : P().green, g_fontBold, playing ? '#' : '>');
    drawButton(h, buttonRect(1), "S", true, P().panel2, nullptr, '#');
    drawButton(h, buttonRect(2), "REC", false, P().panel2);
    drawButton(h, buttonRect(3), "TEST SALIDA", false, P().panel2, g_fontMono);
    char tempo[32];
    std::snprintf(tempo, sizeof(tempo), "%.0f BPM", g_d.project().tempoBpm);
    roundBox(h, 870, 13, 94, 36, 6, P().panel2, P().line);
    text(h, 876, 17, tempo, P().sel, g_fontMono, true, 82);
    drawButton(h, buttonRect(8), "-", false, P().panel2);
    drawButton(h, buttonRect(9), "+", false, P().panel2);
    drawButton(h, buttonRect(4), "RENDER", false, P().panel2, g_fontMono);
    drawButton(h, buttonRect(5), "SAVE", false, P().panel2, g_fontMono);
    drawButton(h, buttonRect(6), "LOAD", false, P().panel2, g_fontMono);
    drawButton(h, buttonRect(7), g_themeDark ? "D" : "L", false, P().panel2, g_fontMono);
    drawButton(h, buttonRect(10), "AJUSTES", false, P().panel2, g_fontMono, 'g');
    // Master: medidor REAL del stream + nombre de dispositivo
    int mx = W - 300;
    text(h, mx, 8, g_deviceName.substr(0, 32), P().dim, g_fontMono);
    float op = g_engine ? g_engine->outputPeak() : 0.0f;
    float pp = g_previewEngine && g_previewEngine->isPlaying() ? g_previewEngine->outputPeak() : 0.0f;
    drawMeter(h, mx, 28, 210, 16, std::max(op, pp), false);
    char db[32];
    std::snprintf(db, sizeof(db), "OUT %.1f dB", 20.0 * std::log10(std::max(1e-5f, std::max(op, pp))));
    text(h, W - 82, 26, db, P().sel, g_fontMono);
}
static void drawTabs(HDC h, int W) {
    fill(h, 0, kTopH, W, kTabsH, P().bg);
    int x = 12;
    for (int i = 0; i < 9; ++i) {
        int w = i < 5 ? 118 : 104;
        if (x + w > W - 8) break;
        bool on = i == g_view;
        std::string hovId = std::string("tab:") + kViews[i];
        if (on) {
            roundBox(h, x, kTopH + 5, w, kTabsH - 8, 4, P().panel2, P().line);
            fill(h, x + 8, kTopH + kTabsH - 4, w - 16, 3, P().accent);
        } else if (g_hover == hovId) {
            roundBox(h, x, kTopH + 5, w, kTabsH - 8, 4, P().panel, P().sel);
        }
        std::string label = kViews[i];
        if (i == 0 && !g_tracks.empty()) { char b[16]; std::snprintf(b, sizeof(b), " (%zu)", g_tracks.size()); label += b; }
        if (i == 1 && !g_clips.empty()) { char b[16]; std::snprintf(b, sizeof(b), " (%zu)", g_clips.size()); label += b; }
        text(h, x + 8, kTopH + 10, label, on ? P().accent : (g_hover == hovId ? P().text : P().dim), g_fontBold);
        x += w + 6;
    }
    line(h, 0, kTopH + kTabsH - 1, W, kTopH + kTabsH - 1, P().line);
}
static void drawSidebar(HDC h, int H) {
    int y0 = kTopH + kTabsH;
    fill(h, 0, y0, kSideW, H - y0, P().panel);
    line(h, kSideW - 1, y0, kSideW - 1, H, P().line);
    text(h, 12, y0 + 10, "BROWSER", P().accent, g_fontBold);
    const char* cats[] = {"INST", "DRUMS", "FX", "SAMPLES", "FAV"};
    for (int i = 0; i < 5; ++i) {
        int x = 10 + i * 44;
        bool on = i == g_browserCat;
        roundBox(h, x, y0 + 34, 41, 24, 4, on ? P().accent : P().panel2, P().line);
        text(h, x, y0 + 37, cats[i], on ? P().bg : P().dim, g_fontMono, true, 41);
    }
    //buscador
    roundBox(h, 10, y0 + 66, kSideW - 20, 28, 5, P().bg, g_searchFocus ? P().accent : P().line);
    std::string sh = g_search.empty() ? "buscar..." : g_search;
    text(h, 18, y0 + 73, sh, g_search.empty() ? P().dim : P().text, g_fontMono);
    // items
    int ly = y0 + 104;
    int maxItems = std::max(1, (H - kStatusH - ly - 40) / 44);
    std::string q = g_search;
    std::transform(q.begin(), q.end(), q.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    int shown = 0;
    for (size_t i = 0; i < g_browser.size() && shown < maxItems; ++i) {
        const BItem& b = g_browser[i];
        if (g_browserCat == 4) continue; // favoritos (a implementar con library.set_favorite)
        if (g_browserCat == 1 && !(b.sub.find("drum") != std::string::npos || b.sub.find("kick") != std::string::npos ||
                                   b.sub.find("snare") != std::string::npos || b.sub.find("clap") != std::string::npos ||
                                   b.label.find("Kick") != std::string::npos || b.label.find("Snare") != std::string::npos ||
                                   b.label.find("Clap") != std::string::npos || b.label.find("Hat") != std::string::npos)) continue;
        if (g_browserCat == 2 && b.sub.find("FX") == std::string::npos && b.kind != "native") continue;
        if (!q.empty()) {
            std::string lb = b.label;
            std::transform(lb.begin(), lb.end(), lb.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (lb.find(q) == std::string::npos) continue;
        }
        int yy = ly + shown * 44;
        bool sel = shown == g_browserSel;
        roundBox(h, 8, yy, kSideW - 16, 40, 4, sel ? blend(P().accent, P().panel, 0.78) : P().bg,
                 sel ? P().accent : P().line);
        fill(h, 12, yy + 6, 4, 28, b.kind == "sample" ? P().green : P().blue);
        text(h, 24, yy + 4, b.label.substr(0, 25), sel ? P().accent : P().text, g_fontBold);
        text(h, 24, yy + 21, b.sub.substr(0, 30), P().dim, g_fontMono);
        ++shown;
    }
    if (shown == 0) text(h, 16, ly + 12, "sin resultados", P().dim, g_fontMono);
    // acciones
    int ay = H - kStatusH - 34;
    roundBox(h, 10, ay, kSideW - 20, 28, 5, P().panel2, P().line);
    text(h, 16, ay + 6, "doble clic: insertar  |  Enter: preview", P().dim, g_fontMono);
}
static void drawSession(HDC h, int W, int H) {
    int x0 = kSideW, y0 = kTopH + kTabsH;
    int scenes = std::max(4, (W - kSideW - kTrackHeadW) / kSlotW);
    // cabecera de escenas
    for (int s = 0; s < scenes; ++s) {
        int x = x0 + kTrackHeadW + s * kSlotW;
        roundBox(h, x + 3, y0 + 6, kSlotW - 6, 24, 4, P().panel2, P().line);
        char lb[16]; std::snprintf(lb, sizeof(lb), "ESCENA %d", s + 1);
        text(h, x + 8, y0 + 10, lb, P().dim, g_fontMono);
    }
    for (size_t i = 0; i < g_tracks.size(); ++i) {
        const Tr& t = g_tracks[i];
        int y = y0 + 38 + static_cast<int>(i) * kTrackRowH;
        if (y + kTrackRowH > H - kStatusH) break;
        bool sel = t.id == g_selTrack;
        fill(h, x0, y, W - x0, kTrackRowH - 2, sel ? blend(P().panel, P().accent, 0.10) : P().bg);
        line(h, x0, y + kTrackRowH - 2, W, y + kTrackRowH - 2, P().grid);
        fill(h, x0, y, 6, kTrackRowH - 2, trackColor(i));
        text(h, x0 + 14, y + 6, t.name.substr(0, 14), sel ? P().accent : P().text, g_fontBold);
        text(h, x0 + 14, y + 23, t.inst.substr(0, 15), P().dim, g_fontMono);
        // M/S
        for (int k = 0; k < 2; ++k) {
            int bx = x0 + 14 + k * 26;
            bool on = k == 0 ? t.mute : t.solo;
            roundBox(h, bx, y + 40, 22, 17, 3, on ? (k == 0 ? P().red : P().sel) : P().panel2, P().line);
            text(h, bx, y + 41, k == 0 ? "M" : "S", on ? P().bg : P().dim, g_fontBold, true, 22);
        }
        // fader de ganancia (drag)
        int fx = x0 + 76, fw = 86;
        fill(h, fx, y + 47, fw, 5, P().grid);
        double frac = std::max(0.0, std::min(1.0, (t.gain + 60.0) / 66.0));
        fill(h, fx, y + 45, static_cast<int>(fw * frac), 9, trackColor(i));
        // pan
        drawKnob(h, x0 + 182, y + 50, 10, t.pan, trackColor(i));
        // celdas
        for (int s = 0; s < scenes; ++s) {
            int sx = x0 + kTrackHeadW + s * kSlotW;
            roundBox(h, sx + 3, y + 6, kSlotW - 6, kTrackRowH - 14, 5, P().panel2, P().line);
            for (const auto& c : g_clips) {
                if (c.trackId != t.id) continue;
                int64_t slotTicks = s * barTicks() * 2;
                if (c.start >= slotTicks && c.start < slotTicks + barTicks() * 2) {
                    COLORREF cc = c.audio ? P().blue : trackColor(i);
                    int cw = kSlotW - 14, chh = kTrackRowH - 22;
                    roundBox(h, sx + 7, y + 10, cw, chh, 4, blend(cc, P().panel2, 0.45), cc);
                    if (c.audio) {
                        auto it = g_clipPeaks.find(c.id);
                        if (it != g_clipPeaks.end() && !it->second.empty()) {
                            const auto& pk = it->second;
                            int n = static_cast<int>(pk.size());
                            for (int b = 0; b < n; ++b) {
                                int bx = sx + 9 + b * (cw - 4) / n;
                                int bh = std::max(1, static_cast<int>(pk[static_cast<size_t>(b)] * (chh - 18)));
                                int by = y + 10 + (chh - bh) / 2 + 8;
                                fill(h, bx, by, std::max(1, (cw - 4) / n - 1), bh, blend(P().green, P().bg, 0.15));
                            }
                        }
                    } else {
                        auto it = g_clipMinis.find(c.id);
                        if (it != g_clipMinis.end() && !it->second.empty() && c.len > 0) {
                            for (const auto& m : it->second) {
                                int mx2 = sx + 9 + static_cast<int>(static_cast<double>(m.start) / c.len * (cw - 4));
                                int mw = std::max(2, static_cast<int>(static_cast<double>(std::max<int64_t>(60, m.len)) / c.len * (cw - 4)));
                                int my = y + 34 - std::max(0, std::min(24, (m.pitch - 48)));
                                fill(h, mx2, my, mw, 3, blend(cc, P().text, 0.35));
                            }
                        }
                    }
                    text(h, sx + 12, y + 14, c.name.substr(0, 13), P().text, g_fontBold);
                    if (c.id == g_selClip) line(h, sx + 7, y + 9, sx + kSlotW - 7, y + 9, P().sel, 2);
                }
            }
        }
    }
}
static void drawArrangement(HDC h, int W, int H) {
    int x0 = kSideW, y0 = kTopH + kTabsH, rulerH = 28;
    fill(h, x0, y0, W - x0, rulerH, P().panel);
    int tickPx = std::max(1, static_cast<int>(g_zoom));
    for (int64_t t = 0; t / g_zoom < (W - x0 - 20); t += barTicks()) {
        int x = x0 + 12 + static_cast<int>(t / g_zoom);
        line(h, x, y0, x, y0 + rulerH, P().line);
        char lb[16]; std::snprintf(lb, sizeof(lb), "%lld", static_cast<long long>(t / barTicks()) + 1);
        text(h, x + 4, y0 + 6, lb, P().dim, g_fontMono);
    }
    for (const auto& m : g_markers) {
        int mx = x0 + 12 + static_cast<int>(m.tick / tickPx);
        if (mx < x0 || mx > W) continue;
        fill(h, mx - 1, y0 + 2, 7, 12, P().sel);
        text(h, mx + 7, y0 + 2, m.name.substr(0, 12), P().sel, g_fontMono);
    }
    int ly0 = y0 + rulerH;
    for (size_t i = 0; i < g_tracks.size(); ++i) {
        const Tr& t = g_tracks[i];
        int y = ly0 + static_cast<int>(i) * 52;
        if (y > H - kStatusH) break;
        fill(h, x0, y, W - x0, 50, (i % 2) ? P().bg : blend(P().bg, P().panel, 0.35));
        line(h, x0, y + 50, W, y + 50, P().grid);
        fill(h, x0, y, 6, 50, trackColor(i));
        text(h, x0 + 12, y + 16, t.name.substr(0, 14), P().text, g_fontBold);
        for (const auto& c : g_clips) {
            if (c.trackId != t.id) continue;
            int cx = x0 + 12 + static_cast<int>(c.start / tickPx);
            int cw = std::max(10, static_cast<int>(c.len / tickPx));
            if (cx > W || cx + cw < x0 + kTrackHeadW) continue;
            COLORREF cc = c.audio ? P().blue : trackColor(i);
            roundBox(h, cx, y + 6, cw, 38, 4, blend(cc, P().panel, 0.42), cc);
            if (c.audio) {
                auto it = g_clipPeaks.find(c.id);
                if (it != g_clipPeaks.end() && !it->second.empty() && cw > 24) {
                    const auto& pk = it->second;
                    int n = static_cast<int>(pk.size());
                    for (int b = 0; b < n; ++b) {
                        int bx = cx + 3 + b * (cw - 6) / n;
                        int bh = std::max(1, static_cast<int>(pk[static_cast<size_t>(b)] * 30));
                        fill(h, bx, y + 25 - bh / 2, std::max(1, (cw - 6) / n - 1), bh, blend(P().green, P().bg, 0.1));
                    }
                }
            } else {
                auto it = g_clipMinis.find(c.id);
                if (it != g_clipMinis.end() && !it->second.empty() && c.len > 0 && cw > 24) {
                    for (const auto& m : it->second) {
                        int mx2 = cx + 3 + static_cast<int>(static_cast<double>(m.start) / c.len * (cw - 6));
                        int mw = std::max(2, static_cast<int>(static_cast<double>(std::max<int64_t>(120, m.len)) / c.len * (cw - 6)));
                        int my = y + 34 - std::max(0, std::min(26, (m.pitch - 48) * 2));
                        fill(h, mx2, my, mw, 3, blend(cc, P().text, 0.4));
                    }
                }
            }
            if (cw > 60) text(h, cx + 6, y + 10, c.name.substr(0, static_cast<size_t>(cw / 9)), P().text, g_fontMono);
            if (c.id == g_selClip) line(h, cx, y + 5, cx + cw, y + 5, P().sel, 2);
        }
    }
    int px = x0 + 12 + static_cast<int>(posTick() / tickPx);
    if (px < W) {
        line(h, px, y0, px, H - kStatusH, P().accent, 2);
        fill(h, px - 5, y0, 11, 8, P().accent);
    }
}
static void drawPiano(HDC h, int W, int H) {
    int x0 = kSideW, y0 = kTopH + kTabsH;
    const Cl* cl = nullptr;
    for (const auto& c : g_clips) if (c.id == g_selClip) { cl = &c; break; }
    if (!cl) {
        text(h, x0 + 30, y0 + 40, "Selecciona un clip MIDI en Session/Arrangement", P().dim, g_fontMono);
        return;
    }
    int stepW = 16, keyH = g_keyH;
    int keys = 36; // C2..C5
    int basePitch = 36;
    int velH = 64;
    int gridBot = H - kStatusH - velH;
    const char* toolLb = g_pianoTool == 0 ? "Dibujar" : "Borrar";
    roundBox(h, x0 + 64, y0 + 4, 90, 22, 4, P().panel2, P().line);
    text(h, x0 + 70, y0 + 8, toolLb, P().text, g_fontMono);
    text(h, x0 + 160, y0 + 8, "T: herramienta  Ctrl+rueda: zoom vertical", P().dim, g_fontMono);
    fill(h, x0, y0, 58, H - y0 - kStatusH, P().panel);
    for (int p = 0; p < keys; ++p) {
        int pitch = basePitch + p;
        int y = y0 + 24 + (keys - 1 - p) * keyH;
        if (y < y0 + 20 || y > gridBot - 4) continue;
        bool black = ((pitch % 12) == 1 || (pitch % 12) == 3 || (pitch % 12) == 6 ||
                      (pitch % 12) == 8 || (pitch % 12) == 10);
        fill(h, x0, y, 58, keyH - 1, black ? P().panel2 : P().bg);
        if (!black) {
            char lb[8]; std::snprintf(lb, sizeof(lb), "%d", pitch);
            text(h, x0 + 6, y, lb, P().dim, g_fontMono);
        }
        line(h, x0 + 58, y, W, y, P().grid);
    }
    int sx = x0 + 58;
    for (int st = 0; st * stepW < (W - sx); ++st) {
        int64_t tk = g_rollScrollTick + st * 240;
        if (tk % 960 == 0) line(h, sx + st * stepW, y0 + 20, sx + st * stepW, gridBot, P().line);
        else line(h, sx + st * stepW, y0 + 20, sx + st * stepW, gridBot, P().grid);
    }
    for (const auto& n : g_notes) {
        int nx = sx + static_cast<int>((n.start - g_rollScrollTick) / 240.0 * stepW);
        int ny = y0 + 24 + (keys - 1 - (n.pitch - basePitch)) * keyH;
        int nw = std::max(6, static_cast<int>(n.len / 240.0 * stepW));
        if (nx + nw < sx || nx > W) continue;
        COLORREF cc = blend(P().accent, P().panel, 0.25);
        roundBox(h, nx, ny, nw, keyH - 2, 3, n.id == g_selNote ? P().sel : cc, P().accent);
        if (nw > 22) text(h, nx + 3, ny, std::to_string(n.vel).c_str(), P().bg, g_fontMono);
    }
    // playhead del clip
    int64_t rel = posTick() - cl->start;
    if (rel >= 0) {
        int px = sx + static_cast<int>(rel / 240.0 * stepW);
        if (px < W) line(h, px, y0 + 20, px, gridBot, P().accent, 2);
    }
    // lane de velocities
    fill(h, sx, gridBot + 2, W - sx, velH - 4, P().panel);
    line(h, sx, gridBot + 2, W, gridBot + 2, P().line);
    text(h, sx + 6, gridBot + 6, "VEL", P().dim, g_fontMono);
    for (const auto& n : g_notes) {
        int nx = sx + static_cast<int>((n.start - g_rollScrollTick) / 240.0 * stepW);
        if (nx < sx || nx > W - 4) continue;
        int bh = std::max(3, n.vel * (velH - 18) / 127);
        fill(h, nx, gridBot + velH - 6 - bh, 3, bh, n.id == g_selNote ? P().sel : P().dim);
    }
}
static void drawMixer(HDC h, int W, int H) {
    int x0 = kSideW, y0 = kTopH + kTabsH;
    int sw = 116;
    if (!g_tracks.empty())
        sw = std::max(84, std::min(116, (W - x0 - 230) / static_cast<int>(g_tracks.size() + 1)));
    auto peaks = g_engine ? g_engine->trackPeaksSnapshot() : std::vector<float>{};
    for (size_t i = 0; i < g_tracks.size(); ++i) {
        const Tr& t = g_tracks[i];
        int x = x0 + 10 + static_cast<int>(i) * sw;
        if (x + sw > W) break;
        int top = y0 + 12, bot = H - kStatusH - 14;
        roundBox(h, x, top, sw - 8, bot - top, 7, P().panel, P().line);
        fill(h, x + 4, top + 4, sw - 16, 5, trackColor(i));
        text(h, x + 8, top + 14, t.name.substr(0, 12), P().text, g_fontBold);
        text(h, x + 8, top + 30, t.inst.substr(0, 13), P().dim, g_fontMono);
        // medidor de pista real del renderer
        float pk = i < peaks.size() ? peaks[i] : 0.0f;
        drawMeter(h, x + 12, top + 60, 14, bot - top - 150, pk, true);
        // fader
        int fy = top + 60, fh = bot - top - 150;
        double frac = std::max(0.0, std::min(1.0, (t.gain + 60.0) / 66.0));
        int fpos = fy + static_cast<int>((1 - frac) * (fh - 12));
        fill(h, x + 44, fy, 5, fh, P().grid);
        roundBox(h, x + 34, fpos, 26, 12, 3, trackColor(i), P().text);
        text(h, x + 70, fy + 4, fmtDb(t.gain).c_str(), P().dim, g_fontMono);
        drawKnob(h, x + 52, bot - 74, 12, t.pan, trackColor(i));
        for (int k = 0; k < 2; ++k) {
            int bx = x + 12 + k * 26;
            bool on = k == 0 ? t.mute : t.solo;
            roundBox(h, bx, bot - 48, 22, 18, 3, on ? (k == 0 ? P().red : P().sel) : P().panel2, P().line);
            text(h, bx, bot - 47, k == 0 ? "M" : "S", on ? P().bg : P().dim, g_fontBold, true, 22);
        }
        text(h, x + 8, bot - 24, t.inst.substr(0, 13), P().dim, g_fontMono);
    }
    // panel FX de la pista seleccionada
    {
        int fx = x0 + 10 + static_cast<int>(g_tracks.size()) * sw + sw;
        if (g_selTrack && fx + 200 < W + 40) {
            roundBox(h, fx, y0 + 12, 200, H - kStatusH - y0 - 26, 6, P().panel, P().line);
            text(h, fx + 10, y0 + 22, "FX | pista sel.", P().accent, g_fontBold);
            int fy2 = y0 + 46;
            for (size_t i = 0; i < g_fxList.size() && fy2 < H - kStatusH - 90; ++i) {
                std::string kn = sOf(g_fxList[i].find("kind"), "?");
                bool en = bOf(g_fxList[i].find("enabled"), true);
                roundBox(h, fx + 10, fy2, 130, 20, 4, en ? P().panel2 : P().bg, en ? P().line : P().red);
                text(h, fx + 16, fy2 + 4, kn.substr(0, 16), en ? P().text : P().dim, g_fontMono);
                roundBox(h, fx + 146, fy2, 18, 20, 4, P().panel2, P().line);
                text(h, fx + 146, fy2 + 4, "x", P().dim, g_fontMono, true, 18);
                fy2 += 24;
            }
            const char* adds[] = {"+EQ", "+Comp", "+Rev"};
            const char* kinds[] = {"eq", "compressor", "reverb"};
            for (int i = 0; i < 3; ++i) {
                int bx = fx + 10 + i * 62;
                roundBox(h, bx, H - kStatusH - 66, 56, 22, 4, P().panel2, P().line);
                text(h, bx, H - kStatusH - 61, adds[i], P().text, g_fontMono, true, 56);
            }
            (void)kinds;
        }
    }
    // master
    int mx = x0 + 10 + static_cast<int>(g_tracks.size()) * sw;
    if (mx + sw < W) {
        roundBox(h, mx, y0 + 12, sw - 8, H - kStatusH - y0 - 26, 7, P().panel, P().accent);
        text(h, mx + 8, y0 + 24, "MASTER", P().accent, g_fontBold);
        float op = g_engine ? g_engine->outputPeak() : 0.0f;
        drawMeter(h, mx + 14, y0 + 60, 20, H - kStatusH - y0 - 150, op, true);
    }
}
static void aiLog(const std::string& s) {
    g_aiLog.push_back(s);
    if (g_aiLog.size() > 200) g_aiLog.erase(g_aiLog.begin());
}
static void refreshAutomation() {
    g_autoLanes.clear();
    auto r = ex("automation.list");
    if (r.ok && r.result.isArray()) g_autoLanes = r.result.asArray();
}
static void refreshLibraries() {
    g_libraries.clear(); g_collections.clear();
    auto r = ex("library.list");
    if (r.ok) {
        if (r.result.find("libraries") && r.result.find("libraries")->isArray())
            g_libraries = r.result.find("libraries")->asArray();
        if (r.result.find("collections") && r.result.find("collections")->isArray())
            g_collections = r.result.find("collections")->asArray();
    }
}
static void refreshFx() {
    g_fxList.clear();
    if (!g_selTrack) return;
    auto p = obj(); p.set("trackId", json::Value::integer(g_selTrack));
    auto r = ex("effects.list", p);
    if (r.ok) {
        if (r.result.find("effects") && r.result.find("effects")->isArray()) g_fxList = r.result.find("effects")->asArray();
        else if (r.result.isArray()) g_fxList = r.result.asArray();
    }
}
static void drawRack(HDC h, int W, int H) {
    int x0 = kSideW, y0 = kTopH + kTabsH;
    text(h, x0 + 16, y0 + 10, "CHANNEL RACK  |  clic: paso on/off  |  boton derecho: borrar fila  |  pasos por compas", P().accent, g_fontBold);
    int y = y0 + 36;
    for (size_t i = 0; i < g_tracks.size() && y < H - kStatusH - 30; ++i) {
        const Tr& t = g_tracks[i];
        if (t.kind != "midi") continue;
        text(h, x0 + 16, y + 4, t.name.substr(0, 16), P().text, g_fontBold);
        auto it = g_clipMinis.end();
        int64_t cid = 0;
        for (const auto& c : g_clips) if (c.trackId == t.id && !c.audio) { cid = c.id; it = g_clipMinis.find(c.id); break; }
        for (int s = 0; s < g_rackSteps; ++s) {
            int cx = x0 + 170 + s * 30;
            if (cx + 26 > W) break;
            bool on = false; int vel = 0;
            if (it != g_clipMinis.end()) {
                int64_t bt = barTicks();
                if (bt <= 0) bt = 3840;
                for (const auto& m : it->second) {
                    int st = static_cast<int>((m.start % bt) / 240);
                    if (st == s) { on = true; vel = 100; break; }
                }
            }
            bool hov = g_hover == "rack:" + std::to_string(t.id) + ":" + std::to_string(s);
            roundBox(h, cx, y, 26, 22, 3, on ? trackColor(i) : (hov ? P().panel : P().panel2), on ? trackColor(i) : P().line);
            if (on) { char vb[8]; std::snprintf(vb, sizeof(vb), "%d", vel); }
        }
        y += 30;
    }
    if (y == y0 + 36) text(h, x0 + 16, y, "Sin pistas MIDI: crea una con Session (doble clic en escena vacia no; usa + pista)", P().dim, g_fontMono);
}
static void drawAutomation(HDC h, int W, int H) {
    int x0 = kSideW, y0 = kTopH + kTabsH;
    text(h, x0 + 16, y0 + 10, "AUTOMATION  |  clic: anadir punto  |  arrastrar: mover  |  Supr: borrar lane", P().accent, g_fontBold);
    int ly = y0 + 34;
    int maxL = std::max(1, (H - kStatusH - ly - 20) / 26);
    for (size_t i = 0; i < g_autoLanes.size() && i < static_cast<size_t>(maxL); ++i) {
        const auto& l = g_autoLanes[i];
        bool sel = static_cast<int>(i) == g_autoSelLane;
        roundBox(h, x0 + 12, ly + static_cast<int>(i) * 26, 300, 22, 4, sel ? blend(P().accent, P().panel, 0.8) : P().panel2, sel ? P().accent : P().line);
        std::string lb = sOf(l.find("target"), "?") + "  t" + std::to_string(iOf(l.find("trackId")));
        text(h, x0 + 20, ly + static_cast<int>(i) * 26 + 4, lb.substr(0, 36), sel ? P().accent : P().text, g_fontMono);
    }
    if (g_autoLanes.empty()) text(h, x0 + 16, ly + 8, "Sin lanes: usa +Master / +Gain para crear", P().dim, g_fontMono);
    roundBox(h, x0 + 330, ly, 90, 24, 4, P().panel2, P().line);
    text(h, x0 + 338, ly + 5, "+Master", P().text, g_fontMono);
    roundBox(h, x0 + 426, ly, 80, 24, 4, P().panel2, P().line);
    text(h, x0 + 434, ly + 5, "+Gain", P().text, g_fontMono);
    // lienzo de la lane seleccionada
    if (g_autoSelLane >= 0 && g_autoSelLane < static_cast<int>(g_autoLanes.size())) {
        const auto& l = g_autoLanes[static_cast<size_t>(g_autoSelLane)];
        int gx = x0 + 330, gw = W - gx - 20, gy = ly + 34, gh = H - kStatusH - gy - 12;
        roundBox(h, gx, gy, gw, gh, 6, P().bg, P().line);
        if (l.find("points") && l.find("points")->isArray()) {
            for (const auto& pt : l.find("points")->asArray()) {
                int px = gx + 8 + static_cast<int>(iOf(pt.find("tick")) / 64) % std::max(1, gw - 16);
                int py = gy + gh - 10 - static_cast<int>((dOf(pt.find("value")) + 60) / 84.0 * (gh - 20));
                py = std::max(gy + 4, std::min(gy + gh - 4, py));
                fill(h, px - 3, py - 3, 7, 7, P().sel);
            }
        }
    }
}
static void drawLibrary(HDC h, int W, int H) {
    int x0 = kSideW, y0 = kTopH + kTabsH;
    text(h, x0 + 16, y0 + 10, "SAMPLE LIBRARY  |  doble clic: cargar en pista  |  Enter: preview", P().accent, g_fontBold);
    roundBox(h, x0 + 16, y0 + 34, 170, 24, 4, P().panel2, P().line);
    text(h, x0 + 24, y0 + 39, "+ Registrar carpeta", P().text, g_fontMono);
    int y = y0 + 66;
    text(h, x0 + 16, y, "BIBLIOTECAS (" + std::to_string(g_libraries.size()) + ")", P().dim, g_fontMono);
    y += 18;
    for (size_t i = 0; i < g_libraries.size() && y < H - kStatusH - 120; ++i) {
        std::string nm = sOf(g_libraries[i].find("name"), "?");
        text(h, x0 + 24, y, nm.substr(0, 60), P().text, g_fontMono);
        y += 16;
    }
    y += 6;
    text(h, x0 + 16, y, "COLECCIONES (" + std::to_string(g_collections.size()) + ")", P().dim, g_fontMono);
    y += 18;
    for (size_t i = 0; i < g_collections.size() && y < H - kStatusH - 60; ++i) {
        std::string nm = sOf(g_collections[i].find("name"), "?");
        text(h, x0 + 24, y, nm.substr(0, 60), P().text, g_fontMono);
        y += 16;
    }
    text(h, x0 + 16, H - kStatusH - 44, "Usa el Browser lateral para buscar/insertar; aqui ves el registro persistente.", P().dim, g_fontMono);
}
static void drawAI(HDC h, int W, int H) {
    int x0 = kSideW, y0 = kTopH + kTabsH;
    text(h, x0 + 16, y0 + 10, "AI PRODUCER  |  ejecuta comandos reales y registra cada decision", P().accent, g_fontBold);
    int logH = H - kStatusH - y0 - 130;
    roundBox(h, x0 + 12, y0 + 34, W - x0 - 24, logH, 6, P().bg, P().line);
    int yy = y0 + 42 + logH - 20;
    int n = static_cast<int>(g_aiLog.size());
    for (int i = n - 1; i >= 0 && yy > y0 + 44; --i) {
        text(h, x0 + 22, yy, g_aiLog[static_cast<size_t>(i)].substr(0, 130), P().dim, g_fontMono);
        yy -= 16;
    }
    if (g_aiLog.empty()) text(h, x0 + 22, y0 + 50, "Sin acciones todavia. Prueba: Evaluar | Dembow | Groove | Master.", P().dim, g_fontMono);
    int by = H - kStatusH - 84;
    const char* btns[] = {"Evaluar", "Dembow", "Groove", "Master"};
    for (int i = 0; i < 4; ++i) {
        int bx = x0 + 12 + i * 110;
        roundBox(h, bx, by, 100, 26, 4, P().panel2, g_hover == std::string("ai:") + btns[i] ? P().sel : P().line);
        text(h, bx, by + 5, btns[i], P().text, g_fontMono, true, 100);
    }
    roundBox(h, x0 + 12, by + 32, W - x0 - 24, 26, 4, P().bg, g_aiFocus ? P().accent : P().line);
    text(h, x0 + 20, by + 38, g_aiInput.empty() ? "nota para el informe (Enter: guardar)" : g_aiInput.substr(0, 100), g_aiInput.empty() ? P().dim : P().text, g_fontMono);
}
static void drawSettings(HDC h, int W, int H) {
    int w = 460, ht = 300, x = (W - w) / 2, y = (H - ht) / 2;
    fill(h, 0, 0, W, H, RGB(0, 0, 0));
    roundBox(h, x, y, w, ht, 6, P().panel, P().accent);
    text(h, x + 16, y + 12, "AJUSTES", P().accent, g_fontBold);
    text(h, x + 16, y + 40, "Dispositivo de salida:", P().dim, g_fontMono);
    for (size_t i = 0; i < g_devices.size() && i < 6; ++i) {
        int yy = y + 60 + static_cast<int>(i) * 24;
        bool sel = static_cast<int>(i) == g_deviceIdx;
        roundBox(h, x + 16, yy, w - 32, 20, 4, sel ? blend(P().accent, P().panel, 0.8) : P().panel2, sel ? P().accent : P().line);
        text(h, x + 24, yy + 3, g_devices[i].substr(0, 52), sel ? P().accent : P().text, g_fontMono);
    }
    roundBox(h, x + 16, y + ht - 70, 200, 26, 4, P().panel2, P().line);
    text(h, x + 16, y + ht - 65, g_themeDark ? "Tema: oscuro" : "Tema: claro", P().text, g_fontMono, true, 200);
    roundBox(h, x + 228, y + ht - 70, 100, 26, 4, P().accent, P().accent);
    text(h, x + 228, y + ht - 65, "Cerrar", P().bg, g_fontBold, true, 100);
    text(h, x + 16, y + ht - 36, "El cambio de dispositivo reinicia el motor.", P().dim, g_fontMono);
}
static void drawLearn(HDC h, int W, int H) {
    int x0 = kSideW, y0 = kTopH + kTabsH;
    text(h, x0 + 24, y0 + 20, "LEARNING SYSTEM - lecciones reales sobre el proyecto", P().accent, g_fontBold);
    for (size_t i = 0; i < g_lessons.size() && i < 12; ++i) {
        int y = y0 + 60 + static_cast<int>(i) * 30;
        if (y > H - kStatusH - 20) break;
        std::string lb = sOf(g_lessons[i].find("title"), sOf(g_lessons[i].find("name"), "Leccion").c_str());
        std::string lv = sOf(g_lessons[i].find("level"), "");
        char idx[8]; std::snprintf(idx, sizeof(idx), "%zu.", i + 1);
        roundBox(h, x0 + 24, y, W - x0 - 48, 26, 4, P().panel, P().line);
        text(h, x0 + 32, y + 5, idx, P().accent, g_fontMono);
        text(h, x0 + 60, y + 5, (lb + (lv.empty() ? "" : "  [" + lv + "]")).substr(0, 100), P().text, g_fontMono);
    }
    if (g_lessons.empty()) text(h, x0 + 24, y0 + 60, "sin lecciones disponibles", P().dim, g_fontMono);
}
static void drawToasts(HDC h, int W, int H) {
    int ty = kTopH + kTabsH + 12;
    for (size_t i = 0; i < g_toasts.size(); ++i) {
        const auto& t = g_toasts[i];
        int tw = std::min(520, W - kSideW - 40);
        int tx = W - tw - 16;
        roundBox(h, tx, ty, tw, 26, 4, P().panel, t.c);
        fill(h, tx + 4, ty + 4, 4, 18, t.c);
        text(h, tx + 14, ty + 6, t.msg.substr(0, 90), P().text, g_fontMono);
        ty += 30;
    }
}
static void drawStatus(HDC h, int W, int H) {
    int y = H - kStatusH;
    fill(h, 0, y, W, kStatusH, P().panel);
    line(h, 0, y, W, y, P().accent);
    int64_t tp = posTick();
    int bar = static_cast<int>(tp / barTicks()) + 1;
    int bt = static_cast<int>((tp % barTicks()) / (barTicks() / 4)) + 1;
    float op = g_engine ? g_engine->outputPeak() : 0.0f;
    char st[512];
    std::snprintf(st, sizeof(st), "  v%d | BAR %d.%d | %.0f BPM | %s | OUT %.0f dB   |   %s",
                  g_d.stateVersion(), bar, bt, g_d.project().tempoBpm,
                  g_engine && g_engine->isPlaying() ? "PLAYING" : "STOPPED",
                  20.0 * std::log10(std::max(1e-5f, op)), g_status.c_str());
    text(h, 8, y + 7, st, P().dim, g_fontMono);
}

// ---------------------------------------------------------------- interaccion
static void refreshBrowserList() { InvalidateRect(g_main, nullptr, FALSE); }
static int browserItemAt(int x, int y, int H) {
    if (x < 8 || x > kSideW - 8) return -1;
    int ly = kTopH + kTabsH + 104;
    int rel = y - ly;
    if (rel < 0) return -1;
    int idx = rel / 44;
    // mismatch con filtros: devolver ??ndice visual re-calculado
    std::string q = g_search;
    std::transform(q.begin(), q.end(), q.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    int shown = 0;
    for (size_t i = 0; i < g_browser.size(); ++i) {
        const BItem& b = g_browser[i];
        if (g_browserCat == 4) continue;
        if (g_browserCat == 1 && !(b.label.find("Kick") != std::string::npos || b.label.find("Snare") != std::string::npos ||
                                   b.label.find("Clap") != std::string::npos || b.label.find("Hat") != std::string::npos)) continue;
        if (g_browserCat == 2 && b.sub.find("FX") == std::string::npos && b.kind != "native") continue;
        if (!q.empty()) {
            std::string lb = b.label;
            std::transform(lb.begin(), lb.end(), lb.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (lb.find(q) == std::string::npos) continue;
        }
        if (shown == idx) return static_cast<int>(i);
        ++shown;
    }
    return -1;
}
static void insertBrowserItem(int i) {
    if (i < 0 || i >= static_cast<int>(g_browser.size())) return;
    const BItem& b = g_browser[i];
    if (b.kind == "native") {
        if (!g_selTrack) { setStatus("Selecciona una pista MIDI antes de insertar el instrumento"); return; }
        auto p = json::Value::object();
        p.set("trackId", json::Value::integer(g_selTrack));
        p.set("instrumentId", json::Value::str(b.id));
        auto r = ex("instrument.set_native", p);
        setStatus(r.ok ? ("Instrumento insertado: " + b.label) : std::string("Error: ") + r.error.code);
        if (r.ok) refreshAll();
    } else {
        if (!b.loadable) { setStatus("Este formato solo tiene metadatos; no se puede cargar"); return; }
        int64_t tid = g_selTrack;
        Tr* tr = nullptr;
        for (auto& t : g_tracks) if (t.id == tid) { tr = &t; break; }
        if (!tr || tr->kind != "audio") {
            tid = 0;
            for (const auto& t : g_tracks) if (t.kind == "audio") { tid = t.id; break; }
        }
        if (!tid) {
            auto cp = obj();
            cp.set("kind", json::Value::str("audio"));
            cp.set("name", json::Value::str(fs::path(b.path).stem().string()));
            auto r = ex("track.create", cp);
            if (r.ok) tid = iOf(r.result.find("id"));
        }
        if (!tid) { setStatus("No se pudo crear la pista de audio"); return; }
        auto p = json::Value::object();
        p.set("trackId", json::Value::integer(tid));
        p.set("sourcePath", json::Value::str(b.path));
        p.set("startTick", json::Value::integer(posTick()));
        auto r = ex("audio.create_clip", p);
        setStatus(r.ok ? ("Sample insertado: " + b.label) : std::string("Error: ") + r.error.code);
        if (r.ok) refreshAll();
    }
}
static void previewBrowserItem(int i) {
    if (i < 0 || i >= static_cast<int>(g_browser.size())) return;
    const BItem& b = g_browser[i];
    if (b.kind != "sample") { setStatus("La preview es solo para samples"); return; }
    auto r = ex("audio.preview", obj({{"path", json::Value::str(b.path)}}));
    setStatus(r.ok ? ("Preview: " + b.label) : std::string("Preview: ") + r.error.code);
}
static void outputTest() {
    // Genera un tono real y lo reproduce por el motor de preview (no toca el proyecto).
    static const char* name = "dawai_output_test.wav";
    std::string path = (fs::path(".") / name).string();
    const int sr = 48000;
    std::vector<float> s(static_cast<size_t>(sr));
    for (int i = 0; i < sr; ++i) s[static_cast<size_t>(i)] = 0.35f * std::sin(2 * 3.141592653589793 * 440.0 * i / sr);
    std::string err;
    if (!daw::audio::writeWav(path, s.data(), sr, 1, sr, daw::audio::BitDepth::Pcm16, err)) {
        setStatus("TEST: no se pudo generar el tono - " + err);
        return;
    }
    allowParentDir(path);
    auto r = ex("audio.preview", obj({{"path", json::Value::str(path)}}));
    setStatus(r.ok ? "TEST DE SALIDA: tono 440 Hz reproducido - mira el medidor OUT"
                   : std::string("TEST: ") + r.error.code + " " + r.error.message);
}
static void renderWav() {
    char path[MAX_PATH];
    OPENFILENAMEA of{};
    of.lStructSize = sizeof(of);
    of.hwndOwner = g_main;
    of.lpstrFilter = "WAV\0*.wav\0";
    of.lpstrFile = path;
    of.nMaxFile = MAX_PATH;
    of.Flags = OFN_OVERWRITEPROMPT;
    of.lpstrDefExt = "wav";
    if (!GetSaveFileNameA(&of)) return;
    allowParentDir(path);
    auto rp = obj();
    rp.set("outputPath", json::Value::str(path));
    rp.set("targetLufs", json::Value::number(-14.0));
    rp.set("ceilingDbTp", json::Value::number(-1.0));
    auto r = ex("render.master", rp);
    if (!r.ok) { setStatus("Render error: " + r.error.code + " " + r.error.message); return; }
    char msg[256];
    std::snprintf(msg, sizeof(msg), "Render OK | LUFS %.1f | TP %.1f dBTP",
                  dOf(r.result.find("lufsAfter")), dOf(r.result.find("truePeakAfterDbTp")));
    setStatus(msg);
}
static void saveProject() {
    char path[MAX_PATH];
    OPENFILENAMEA of{};
    of.lStructSize = sizeof(of); of.hwndOwner = g_main; of.lpstrFilter = "DAWAI\0*.daw.json\0";
    of.lpstrFile = path; of.nMaxFile = MAX_PATH; of.Flags = OFN_OVERWRITEPROMPT; of.lpstrDefExt = "daw.json";
    if (!GetSaveFileNameA(&of)) return;
    allowParentDir(path);
    auto r = ex("project.save", obj({{"path", json::Value::str(path)}}));
    setStatus(r.ok ? ("Guardado: " + std::string(path)) : std::string("Error: ") + r.error.code);
}
static void loadProject() {
    char path[MAX_PATH];
    OPENFILENAMEA of{};
    of.lStructSize = sizeof(of); of.hwndOwner = g_main; of.lpstrFilter = "DAWAI\0*.daw.json\0";
    of.lpstrFile = path; of.nMaxFile = MAX_PATH; of.Flags = OFN_FILEMUSTEXIST;
    if (!GetOpenFileNameA(&of)) return;
    allowParentDir(path);
    auto r = ex("project.load", obj({{"path", json::Value::str(path)}}));
    if (!r.ok) { setStatus("Error: " + r.error.code); return; }
    if (g_engine) { std::string e; g_engine->publish(g_d.project(), ".", e); }
    g_selClip = 0; g_selNote = 0;
    refreshAll();
    for (const auto& c : g_clips) if (!c.audio) { g_selClip = c.id; refreshNotes(); break; }
    if (!g_selTrack && !g_tracks.empty()) { g_selTrack = g_tracks[0].id; refreshFx(); }
    { RECT rc; GetClientRect(g_main, &rc); zoomFit(rc.right); }
    setStatus("Proyecto cargado: " + std::string(path));
}
static void attachHooks() {
    g_engine = std::make_unique<daw::audio::WasapiEngine>();
    auto* eng = g_engine.get();
    g_d.transport.publish = [eng](const Project& p) -> std::optional<std::string> {
        std::string e;
        if (!eng->publish(p, ".", e)) return e;
        return std::nullopt;
    };
    g_d.transport.play = [eng]() -> std::optional<std::string> {
        std::string e;
        if (!eng->play(e)) return e;
        return std::nullopt;
    };
    g_d.transport.stop = [eng]() { eng->stopPlayback(); };
    g_d.transport.isPlaying = [eng]() { return eng->isPlaying(); };
    g_d.transport.positionTicks = []() -> int64_t { return posTick(); };
    g_d.transport.seekTicks = [](int64_t tick) {
        int sr = g_engine ? g_engine->sampleRate() : 0;
        if (sr > 0) g_engine->seekSamples(daw::audio::ticksToSamples(g_d.project(), tick, sr));
    };
    g_d.transport.deviceName = [eng]() { return eng->deviceName(); };
    g_d.transport.sampleRate = [eng]() { return eng->sampleRate(); };
    g_d.transport.previewPlay = [](const std::string& path) -> std::optional<std::string> {
        daw::audio::WavData wav; std::string werr;
        if (!daw::audio::readWav(path, wav, werr)) return werr;
        if (!g_previewEngine) g_previewEngine = std::make_unique<daw::audio::WasapiEngine>();
        Project pr; pr.sampleRate = wav.sampleRate > 0 ? wav.sampleRate : 48000;
        Track t; t.kind = TrackKind::Audio; t.name = "Preview";
        AudioClip c; c.id = 1000000; c.name = fs::path(path).filename().string();
        c.sourcePath = path; c.lengthTicks = std::max<int64_t>(1, pr.secondsToTicks(wav.durationSeconds()));
        t.audioClips.push_back(c); pr.tracks.push_back(std::move(t));
        std::string err;
        if (!g_previewEngine->publish(pr, ".", err)) return err;
        if (!g_previewEngine->play(err)) return err;
        return std::nullopt;
    };
    g_d.transport.previewStop = []() { if (g_previewEngine) g_previewEngine->stopPlayback(); };
    g_d.transport.previewIsPlaying = []() { return g_previewEngine && g_previewEngine->isPlaying(); };
    std::string err;
    if (eng->start(-1, err)) g_deviceName = eng->deviceName();
    else g_status = "WASAPI: " + err;
}

static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);

    if (msg == WM_CREATE) {
        SetTimer(hwnd, 1, 80, nullptr);
        return 0;
    }
    if (msg == WM_TIMER) {
        for (auto it = g_toasts.begin(); it != g_toasts.end();) {
            if (--it->ttl <= 0) it = g_toasts.erase(it);
            else ++it;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_SIZE) { InvalidateRect(hwnd, nullptr, FALSE); return 0; }
    if (msg == WM_DESTROY) {
        KillTimer(hwnd, 1);
        if (g_engine) g_engine->stop();
        if (g_previewEngine) g_previewEngine->stop();
        PostQuitMessage(0);
        return 0;
    }
    if (msg == WM_MOUSEWHEEL) {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (x > kSideW && y > kTopH + kTabsH && g_view == 1)
            g_zoom = std::max(0.05, std::min(200.0, g_zoom * (delta > 0 ? 0.87 : 1.15)));
        else if (g_view == 2) {
            if (wp & MK_CONTROL) g_keyH = std::max(8, std::min(22, g_keyH + (delta > 0 ? 2 : -2)));
            else g_rollScrollTick = std::max<int64_t>(0, g_rollScrollTick + (delta > 0 ? -960 : 960));
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK || msg == WM_MOUSEMOVE) {
        bool down = msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK;
        bool up = msg == WM_LBUTTONUP;
        bool dbl = msg == WM_LBUTTONDBLCLK;
        bool move = msg == WM_MOUSEMOVE;
        if (up && g_dragging) {
            g_dragging = false;
            refreshAll();
            return 0;
        }
        if (move && !g_dragging) {
            std::string nh = "";
            if (y < kTopH) {
                int ids[] = {0,1,2,3,4,5,6,7,8,9};
                const char* lbs[] = {"", "", "", "TEST SALIDA", "RENDER", "SAVE", "LOAD", "", "", ""};
                for (int k = 0; k < 10; ++k)
                    if (inRect(x, y, buttonRect(ids[k]))) { nh = std::string("btn:") + lbs[k]; break; }
            } else if (y >= kTopH && y < kTopH + kTabsH) {
                for (int i = 0; i < 9; ++i) {
                    int tx = 12;
                    for (int j = 0; j < i; ++j) tx += (j < 5 ? 118 : 104) + 6;
                    int w = i < 5 ? 118 : 104;
                    if (x >= tx && x < tx + w) { nh = std::string("tab:") + kViews[i]; break; }
                }
            }
            if (nh != g_hover) {
                g_hover = nh;
                SetCursor(LoadCursorA(nullptr, nh.empty() ? IDC_ARROW : IDC_HAND));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        if (move && g_dragging) {
            if (g_dragKind == 1 && g_dragTrackIdx >= 0 && g_dragTrackIdx < static_cast<int>(g_tracks.size())) {
                int64_t tid = g_tracks[static_cast<size_t>(g_dragTrackIdx)].id;
                double newDb = g_dragVal0 + (g_dragY0 - y) * 0.25;
                newDb = std::max(-60.0, std::min(24.0, newDb));
                auto p = json::Value::object();
                p.set("trackId", json::Value::integer(tid));
                p.set("gainDb", json::Value::number(newDb));
                ex("mixer.set_gain_db", p);
                g_tracks[static_cast<size_t>(g_dragTrackIdx)].gain = newDb;
            } else if (g_dragKind == 3) {
                int tickPx = std::max(1, static_cast<int>(g_zoom));
                int64_t tk = std::max<int64_t>(0, static_cast<int64_t>((x - kSideW - 12) * tickPx));
                ex("transport.set_position", obj({{"tick", json::Value::integer(tk)}}));
                if (g_engine) {
                    int sr = g_engine->sampleRate();
                    if (sr > 0) g_engine->seekSamples(daw::audio::ticksToSamples(g_d.project(), tk, sr));
                }
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (!down && !dbl) return 0;

        // barra superior
        if (y < kTopH) {
            if (g_showSettings) {
                RECT cr{0,0,0,0};
                int w = 460, ht = 300;
                int sx = (W - w) / 2, sy = (H - ht) / 2;
                if (x >= sx + 228 && x < sx + 328 && y >= sy + ht - 70 && y < sy + ht - 44) { g_showSettings = false; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
                if (x >= sx + 16 && x < sx + 216 && y >= sy + ht - 70 && y < sy + ht - 44) { g_themeDark = !g_themeDark; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
                for (size_t i = 0; i < g_devices.size() && i < 6; ++i) {
                    int yy = sy + 60 + static_cast<int>(i) * 24;
                    if (x >= sx + 16 && x < sx + w - 16 && y >= yy && y < yy + 20) {
                        g_deviceIdx = static_cast<int>(i);
                        if (g_engine) {
                            g_engine->stop();
                            std::string e;
                            if (g_engine->start(g_deviceIdx, e)) {
                                g_deviceName = g_engine->deviceName();
                                std::string pe;
                                g_engine->publish(g_d.project(), ".", pe);
                                setStatusToast("Dispositivo: " + g_deviceName, true);
                            } else setStatusToast("No se pudo abrir: " + e, false);
                        }
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                }
                return 0;
            }
            int ids[] = {0,1,2,3,4,5,6,7,8,9,10};
            for (int id : ids) {
                if (!inRect(x, y, buttonRect(id))) continue;
                if (id == 0) {
                    std::string e;
                    bool ok = g_engine && g_engine->isPlaying() ? (g_engine->stopPlayback(), true) : g_engine->play(e);
                    setStatus(ok ? (g_engine->isPlaying() ? "Play" : "Stop") : ("Play: " + e));
                } else if (id == 1) {
                    if (g_engine) g_engine->stopPlayback();
                    setStatus("Stop");
                } else if (id == 2) setStatus("Grabacion: usa el comando transport.record por API/MCP");
                else if (id == 3) outputTest();
                else if (id == 4) renderWav();
                else if (id == 5) saveProject();
                else if (id == 6) loadProject();
                else if (id == 7) { g_themeDark = !g_themeDark; }
                else if (id == 10) {
                    g_devices = daw::audio::enumerateOutputDevices();
                    g_showSettings = true;
                }
                else if (id == 8 || id == 9) {
                    double bpm = std::max(20.0, std::min(300.0, g_d.project().tempoBpm + (id == 9 ? 1 : -1)));
                    auto r = ex("transport.set_tempo", obj({{"bpm", json::Value::number(bpm)}}));
                    if (r.ok && g_engine) { std::string e; g_engine->publish(g_d.project(), ".", e); }
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }
        // pestanas
        if (y >= kTopH && y < kTopH + kTabsH) {
            int tx = 12;
            for (int i = 0; i < 9; ++i) {
                int w = i < 5 ? 118 : 104;
                if (x >= tx && x < tx + w) {
                    g_view = i;
                    if (i == 2 && !g_selClip) {
                        for (const auto& c : g_clips) if (!c.audio) { g_selClip = c.id; refreshNotes(); break; }
                    }
                    if (i == 5) refreshAutomation();
                    if (i == 6) refreshLibraries();
                    if (i == 3) refreshFx();
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                tx += w + 6;
            }
        }
        // sidebar
        if (x < kSideW && y >= kTopH + kTabsH) {
            int y0 = kTopH + kTabsH;
            if (y >= y0 + 34 && y < y0 + 58) {
                g_browserCat = std::max(0, std::min(4, (x - 10) / 44));
                g_browserSel = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (y >= y0 + 66 && y < y0 + 94) { g_searchFocus = true; return 0; }
            g_searchFocus = false;
            if (y >= y0 + 94 && y < H - kStatusH - 40) {
                int idx = browserItemAt(x, y, H);
                if (idx >= 0) {
                    g_browserSel = idx;
                    if (dbl) insertBrowserItem(idx);
                    else previewBrowserItem(idx);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            return 0;
        }

        // vistas
        if (g_view == 0 || g_view == 1) {
            int y0 = kTopH + kTabsH;
            int idx = -1;
            if (g_view == 0) {
                int yy = y0 + 38;
                if (y >= yy) idx = (y - yy) / kTrackRowH;
            } else {
                int yy = y0 + 28;
                if (y >= yy) idx = (y - yy) / 52;
            }
            if (idx >= 0 && idx < static_cast<int>(g_tracks.size())) {
                const Tr& t = g_tracks[static_cast<size_t>(idx)];
                g_selTrack = t.id;
                if (g_view == 0) {
                    // M/S y fader
                    int rowY = y0 + 38 + idx * kTrackRowH;
                    for (int k = 0; k < 2; ++k) {
                        RECT br{kSideW + 14 + k * 26, rowY + 40, kSideW + 36 + k * 26, rowY + 57};
                        if (inRect(x, y, br)) {
                            if (k == 0) ex("mixer.set_mute", obj({{"trackId", json::Value::integer(t.id)}, {"mute", json::Value::boolean(!t.mute)}}));
                            else ex("mixer.set_solo", obj({{"trackId", json::Value::integer(t.id)}, {"solo", json::Value::boolean(!t.solo)}}));
                            refreshAll();
                            return 0;
                        }
                    }
                    if (y >= rowY + 40 && y <= rowY + 58 && x >= kSideW + 76 && x <= kSideW + 162) {
                        g_dragging = true; g_dragKind = 1; g_dragTrackIdx = idx;
                        g_dragY0 = y; g_dragVal0 = t.gain;
                        SetCapture(hwnd);
                        return 0;
                    }
                    // celdas: seleccionar clip o crear uno nuevo
                    if (x > kSideW + kTrackHeadW) {
                        Cl* found = nullptr;
                        for (auto& c : g_clips) {
                            if (c.trackId != t.id) continue;
                            int cx = kSideW + kTrackHeadW + static_cast<int>(c.start / (barTicks() * 2.0)) * kSlotW;
                            if (x >= cx && x < cx + kSlotW) { found = &c; break; }
                        }
                        if (found) {
                            g_selClip = found->id;
                            if (g_view == 2) refreshNotes();
                            setStatusToast("Clip seleccionado: " + found->name, true);
                        } else if (dbl && t.kind == "midi") {
                            auto p = json::Value::object();
                            p.set("trackId", json::Value::integer(t.id));
                            p.set("startTick", json::Value::integer(posTick()));
                            p.set("lengthTicks", json::Value::integer(barTicks()));
                            auto r = ex("midi.create_clip", p);
                            setStatus(r.ok ? "Clip MIDI creado" : std::string("Error: ") + r.error.code);
                            refreshAll();
                        }
                    }
                } else if (y < y0 + 28) {
                    int tickPx = std::max(1, static_cast<int>(g_zoom));
                    auto pp = obj();
                    pp.set("tick", json::Value::integer(std::max<int64_t>(0, static_cast<int64_t>(x - kSideW - 12) * tickPx)));
                    ex("transport.set_position", pp);
                } else {
                    for (auto& c : g_clips)
                        if (c.trackId == t.id && x >= kSideW + 12 + c.start / g_zoom &&
                            x <= kSideW + 12 + (c.start + c.len) / g_zoom) {
                            g_selClip = c.id;
                            setStatus("Clip seleccionado: " + c.name);
                            break;
                        }
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }
        if (g_view == 2) {
            int sx = kSideW + 58, sy = kTopH + kTabsH + 24;
            int velTop = H - kStatusH - 64;
            if (x > sx && y >= velTop && y < H - kStatusH) {
                int step = (x - sx) / 16;
                Nt* cand = nullptr;
                int bestD = 1000000;
                for (auto& n : g_notes) {
                    int nx = static_cast<int>((n.start - g_rollScrollTick) / 240.0 * 16);
                    int d = std::abs(nx - step * 16);
                    if (d < bestD) { bestD = d; cand = &n; }
                }
                if (cand && bestD < 24) {
                    int64_t tid = 0;
                    for (const auto& c : g_clips) if (c.id == g_selClip) { tid = c.trackId; break; }
                    if (tid) {
                        int vel = std::max(1, std::min(127, (velTop + 58 - y) * 127 / 52));
                        auto p = obj(); p.set("trackId", json::Value::integer(tid));
                        p.set("clipId", json::Value::integer(g_selClip));
                        p.set("noteId", json::Value::integer(cand->id));
                        p.set("velocity", json::Value::integer(vel));
                        auto r = ex("midi.update_note", p);
                        if (r.ok) { cand->vel = vel; setStatusToast("Velocity " + std::to_string(vel), true); }
                        else setStatusToast(std::string("Error: ") + r.error.code, false);
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                }
                return 0;
            }
            if (x > kSideW + 64 && x < kSideW + 154 && y > sy - 20 && y < sy + 2) {
                g_pianoTool = 1 - g_pianoTool;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (x > sx && y > sy) {
                int step = (x - sx) / 16;
                int pitch = 36 + (H - kStatusH - 12 - y) / g_keyH;
                if (step >= 0 && pitch >= 36 && pitch <= 71) {
                    // borrar si hay nota bajo el cursor
                    Nt* hit = nullptr;
                    for (auto& n : g_notes) {
                        int nx = static_cast<int>((n.start - g_rollScrollTick) / 240.0 * 16);
                        int ny = H - kStatusH - 12 - (n.pitch - 36) * g_keyH;
                        if (std::abs(nx - step * 16) < 12 && std::abs(ny - y) < std::max(7, g_keyH / 2)) { hit = &n; break; }
                    }
                    bool erase = (g_pianoTool == 1) || (wp & MK_RBUTTON);
                    int64_t tid = 0;
                    for (const auto& c : g_clips) if (c.id == g_selClip) { tid = c.trackId; break; }
                    if (hit && tid && erase) {
                        auto p = json::Value::object();
                        p.set("trackId", json::Value::integer(tid));
                        p.set("clipId", json::Value::integer(g_selClip));
                        p.set("noteId", json::Value::integer(hit->id));
                        auto r = ex("midi.delete_note", p);
                        setStatus(r.ok ? "Nota eliminada" : std::string("Error: ") + r.error.code);
                    } else if (tid && !erase && !hit) {
                        auto p = json::Value::object();
                        p.set("trackId", json::Value::integer(tid));
                        p.set("clipId", json::Value::integer(g_selClip));
                        p.set("pitch", json::Value::integer(pitch));
                        p.set("startTick", json::Value::integer(g_rollScrollTick + step * 240));
                        p.set("lengthTicks", json::Value::integer(220));
                        p.set("velocity", json::Value::integer(100));
                        auto r = ex("midi.add_note", p);
                        setStatus(r.ok ? "Nota creada" : std::string("Error: ") + r.error.code + " " + r.error.message);
                    } else if (hit && !erase) { g_selNote = hit->id; }
                    refreshNotes();
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
        }
        if (g_view == 3) {
            int sw = 116;
            for (size_t i = 0; i < g_tracks.size(); ++i) {
                int x0 = kSideW + 10 + static_cast<int>(i) * sw;
                if (x < x0 || x > x0 + sw - 8) continue;
                const Tr& t = g_tracks[i];
                int top = kTopH + kTabsH + 12, bot = H - kStatusH - 14;
                int fy = top + 60, fh = bot - top - 150;
                if (y >= fy && y <= fy + fh && x >= x0 + 30 && x <= x0 + 66) {
                    g_dragging = true; g_dragKind = 1; g_dragTrackIdx = static_cast<int>(i);
                    g_dragY0 = y; g_dragVal0 = t.gain;
                    SetCapture(hwnd);
                }
                for (int k = 0; k < 2; ++k) {
                    RECT br{x0 + 12 + k * 26, bot - 48, x0 + 34 + k * 26, bot - 30};
                    if (inRect(x, y, br)) {
                        if (k == 0) ex("mixer.set_mute", obj({{"trackId", json::Value::integer(t.id)}, {"mute", json::Value::boolean(!t.mute)}}));
                        else ex("mixer.set_solo", obj({{"trackId", json::Value::integer(t.id)}, {"solo", json::Value::boolean(!t.solo)}}));
                        refreshAll();
                        return 0;
                    }
                }
            }
            // panel FX: toggle / remove / add
            {
                int sw2 = 116;
                int fx = kSideW + 10 + static_cast<int>(g_tracks.size()) * sw2 + sw2;
                if (x >= fx && x < fx + 200 && g_selTrack) {
                    int fy2 = kTopH + kTabsH + 12 + 46;
                    for (size_t i = 0; i < g_fxList.size(); ++i) {
                        if (y >= fy2 + static_cast<int>(i) * 24 && y < fy2 + static_cast<int>(i) * 24 + 20) {
                            int64_t eid = iOf(g_fxList[i].find("id"));
                            if (x >= fx + 146 && x < fx + 164) {
                                auto p = obj(); p.set("trackId", json::Value::integer(g_selTrack)); p.set("effectId", json::Value::integer(eid));
                                auto r = ex("effects.remove", p);
                                setStatusToast(r.ok ? "Efecto eliminado" : std::string("Error: ") + r.error.code, r.ok);
                            } else {
                                auto p = obj(); p.set("trackId", json::Value::integer(g_selTrack)); p.set("effectId", json::Value::integer(eid));
                                p.set("enabled", json::Value::boolean(!bOf(g_fxList[i].find("enabled"), true)));
                                auto r = ex("effects.update", p);
                                setStatusToast(r.ok ? "FX bypass" : std::string("Error: ") + r.error.code, r.ok);
                            }
                            refreshFx(); refreshAll(); return 0;
                        }
                    }
                    const char* kinds[] = {"eq", "compressor", "reverb"};
                    for (int i = 0; i < 3; ++i) {
                        int bx = fx + 10 + i * 62;
                        if (x >= bx && x < bx + 56 && y >= H - kStatusH - 66 && y < H - kStatusH - 44) {
                            auto p = obj(); p.set("trackId", json::Value::integer(g_selTrack)); p.set("kind", json::Value::str(kinds[i]));
                            auto r = ex("effects.add", p);
                            setStatusToast(r.ok ? "Efecto anadido" : std::string("Error: ") + r.error.code, r.ok);
                            refreshFx(); refreshAll(); return 0;
                        }
                    }
                }
            }
        }
        if (g_view == 4) {
            int y0 = kTopH + kTabsH;
            int row = (y - y0 - 36) / 30;
            std::vector<Tr*> mids;
            for (auto& t : g_tracks) if (t.kind == "midi") mids.push_back(&t);
            if (row >= 0 && row < static_cast<int>(mids.size())) {
                Tr* t = mids[static_cast<size_t>(row)];
                int64_t cid = 0;
                for (const auto& c : g_clips) if (c.trackId == t->id && !c.audio) { cid = c.id; break; }
                if (!cid) {
                    auto p = obj(); p.set("trackId", json::Value::integer(t->id));
                    p.set("lengthTicks", json::Value::integer(3840));
                    auto r = ex("midi.create_clip", p);
                    if (r.ok) { cid = iOf(r.result.find("id")); refreshAll(); }
                }
                if (cid && x >= kSideW + 170) {
                    int s = (x - kSideW - 170) / 30;
                    if (s >= 0 && s < g_rackSteps) {
                        int pitch = 60;
                        if (t->name.find("Kick") != std::string::npos) pitch = 36;
                        else if (t->name.find("Snare") != std::string::npos) pitch = 38;
                        auto g = obj(); g.set("trackId", json::Value::integer(t->id)); g.set("clipId", json::Value::integer(cid));
                        auto gr = ex("midi.get_clip", g);
                        int64_t hitId = 0;
                        if (gr.ok && gr.result.find("notes"))
                            for (const auto& n : gr.result.find("notes")->asArray())
                                if (static_cast<int>(iOf(n.find("startTick")) / 240) == s) { hitId = iOf(n.find("id")); break; }
                        if (!hitId) {
                            auto p = obj(); p.set("trackId", json::Value::integer(t->id));
                            p.set("clipId", json::Value::integer(cid));
                            p.set("pitch", json::Value::integer(pitch));
                            p.set("startTick", json::Value::integer(s * 240));
                            p.set("lengthTicks", json::Value::integer(220));
                            p.set("velocity", json::Value::integer(100));
                            auto r = ex("midi.add_note", p);
                            setStatusToast(r.ok ? "Paso activado" : std::string("Error: ") + r.error.code, r.ok);
                        } else {
                            auto d = obj(); d.set("trackId", json::Value::integer(t->id));
                            d.set("clipId", json::Value::integer(cid));
                            d.set("noteId", json::Value::integer(hitId));
                            auto rr = ex("midi.delete_note", d);
                            setStatusToast(rr.ok ? "Paso desactivado" : std::string("Error: ") + rr.error.code, rr.ok);
                        }
                        refreshAll();
                        return 0;
                    }
                }
            }
            return 0;
        }
        if (g_view == 5) {
            int y0 = kTopH + kTabsH, ly = y0 + 34;
            for (size_t i = 0; i < g_autoLanes.size(); ++i) {
                if (y >= ly + static_cast<int>(i) * 26 && y < ly + static_cast<int>(i) * 26 + 22 && x >= kSideW + 12 && x < kSideW + 312) {
                    g_autoSelLane = static_cast<int>(i);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            if (y >= ly && y < ly + 24 && x >= kSideW + 330 && x < kSideW + 420) {
                auto p = obj(); p.set("trackId", json::Value::integer(0)); p.set("target", json::Value::str("masterGainDb"));
                auto r = ex("automation.create", p);
                setStatusToast(r.ok ? "Lane master creada" : std::string("Error: ") + r.error.code, r.ok);
                refreshAutomation(); return 0;
            }
            if (y >= ly && y < ly + 24 && x >= kSideW + 426 && x < kSideW + 506) {
                if (!g_selTrack) { setStatusToast("Selecciona una pista", false); return 0; }
                auto p = obj(); p.set("trackId", json::Value::integer(g_selTrack)); p.set("target", json::Value::str("gainDb"));
                auto r = ex("automation.create", p);
                setStatusToast(r.ok ? "Lane creada" : std::string("Error: ") + r.error.code, r.ok);
                refreshAutomation(); return 0;
            }
            if (g_autoSelLane >= 0 && x > kSideW + 330) {
                int gx = kSideW + 330, gw = W - gx - 20, gy = ly + 34, gh = H - kStatusH - gy - 12;
                if (x >= gx && x < gx + gw && y >= gy && y < gy + gh && gw > 40 && gh > 40) {
                    double frac = 1.0 - static_cast<double>(y - gy - 8) / (gh - 16);
                    double val = -60.0 + frac * 84.0;
                    int64_t tick = static_cast<int64_t>(x - gx - 8) * 64;
                    auto p = obj(); p.set("laneId", json::Value::integer(iOf(g_autoLanes[static_cast<size_t>(g_autoSelLane)].find("id"))));
                    p.set("tick", json::Value::integer(std::max<int64_t>(0, tick)));
                    p.set("value", json::Value::number(val));
                    auto r = ex("automation.add_point", p);
                    setStatusToast(r.ok ? "Punto anadido" : std::string("Error: ") + r.error.code, r.ok);
                    refreshAutomation();
                    return 0;
                }
            }
            return 0;
        }
        if (g_view == 6) {
            int y0 = kTopH + kTabsH;
            if (x >= kSideW + 16 && x < kSideW + 186 && y >= y0 + 34 && y < y0 + 58) {
                BROWSEINFOA bi{};
                bi.hwndOwner = hwnd;
                bi.lpszTitle = "Carpeta de samples para la biblioteca";
                bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
                LPITEMIDLIST pidl = SHBrowseForFolderA(&bi);
                if (pidl) {
                    char dir[MAX_PATH];
                    if (SHGetPathFromIDListA(pidl, dir)) {
                        g_d.allowDir(dir); // accion explicita: registrar esta carpeta de samples
                        auto p = obj(); p.set("path", json::Value::str(dir));
                        auto r = ex("library.add", p);
                        setStatusToast(r.ok ? "Biblioteca registrada" : std::string("Error: ") + r.error.code, r.ok);
                        refreshLibraries();
                    }
                    CoTaskMemFree(pidl);
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            refreshLibraries(); InvalidateRect(hwnd, nullptr, FALSE); return 0;
        }
        if (g_view == 7) {
            int by = H - kStatusH - 84;
            const char* btns[] = {"Evaluar", "Dembow", "Groove", "Master"};
            for (int i = 0; i < 4; ++i) {
                int bx = kSideW + 12 + i * 110;
                if (x >= bx && x < bx + 100 && y >= by && y < by + 26) {
                    if (i == 0) {
                        auto r = ex("music.evaluate");
                        if (r.ok) {
                            char b[128]; std::snprintf(b, sizeof(b), "Evaluacion: %lld high / %lld total", (long long)iOf(r.result.find("highIssueCount")), (long long)iOf(r.result.find("issueCount")));
                            aiLog(b);
                            if (r.result.find("issues"))
                                for (const auto& is : r.result.find("issues")->asArray())
                                    aiLog(std::string(" - ") + sOf(is.find("code")) + ": " + sOf(is.find("message")).substr(0, 100));
                            setStatusToast(b, iOf(r.result.find("highIssueCount")) == 0);
                        } else { aiLog(std::string("evaluate error: ") + r.error.code); setStatusToast("Error: " + r.error.code, false); }
                    } else if (i == 1) {
                        int64_t tid = g_selTrack;
                        if (!tid) {
                            auto t = ex("track.create", obj({{"kind", json::Value::str("midi")}, {"name", json::Value::str("AI Drums")}}));
                            if (t.ok) tid = iOf(t.result.find("id"));
                        }
                        if (tid) {
                            auto c = obj(); c.set("trackId", json::Value::integer(tid)); c.set("lengthTicks", json::Value::integer(15360));
                            auto cr = ex("midi.create_clip", c);
                            if (cr.ok) {
                                auto g = obj(); g.set("trackId", json::Value::integer(tid)); g.set("clipId", *cr.result.find("id"));
                                g.set("pattern", json::Value::str("basic")); g.set("bars", json::Value::integer(4));
                                auto gr = ex("midi.generate_drums", g);
                                aiLog(gr.ok ? "Dembow generado (basic, 4 compases)" : std::string("drums error: ") + gr.error.code);
                                setStatusToast(gr.ok ? "Bateria generada por IA" : "Error: " + gr.error.code, gr.ok);
                                refreshAll();
                            }
                        }
                    } else if (i == 2) {
                        int n = 0;
                        for (const auto& c : g_clips) {
                            if (c.audio) continue;
                            auto p = obj(); p.set("trackId", json::Value::integer(c.trackId)); p.set("clipId", json::Value::integer(c.id));
                            p.set("seed", json::Value::integer(7)); p.set("amount", json::Value::number(0.6));
                            if (ex("midi.groove_humanize", p).ok) ++n;
                        }
                        aiLog("Groove aplicado a " + std::to_string(n) + " clips");
                        setStatusToast("Groove aplicado", true);
                        refreshAll();
                    } else {
                        allowParentDir("build/ai_master.wav");
                        auto p = obj(); p.set("outputPath", json::Value::str("build/ai_master.wav"));
                        p.set("targetLufs", json::Value::number(-14.0)); p.set("ceilingDbTp", json::Value::number(-1.0));
                        auto r = ex("render.master", p);
                        if (r.ok) {
                            char b[160]; std::snprintf(b, sizeof(b), "Master OK LUFS %.1f TP %.1f", dOf(r.result.find("lufsAfter")), dOf(r.result.find("truePeakAfterDbTp")));
                            aiLog(b); setStatusToast(b, true);
                        } else { aiLog(std::string("master error: ") + r.error.code); setStatusToast("Error: " + r.error.code, false); }
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            return 0;
        }
        if (g_view == 8) {
            // Learn: clic en leccion -> learn.start
            for (size_t i = 0; i < g_lessons.size() && i < 12; ++i) {
                int ly = kTopH + kTabsH + 60 + static_cast<int>(i) * 30;
                if (y >= ly && y < ly + 26) {
                    std::string lid = sOf(g_lessons[i].find("id"));
                    auto r = ex("learn.start", obj({{"lessonId", json::Value::str(lid)}}));
                    setStatusToast(r.ok ? ("Leccion iniciada: " + lid) : std::string("Error: ") + r.error.code, r.ok);
                }
            }
        }
        return 0;
    }
    if (msg == WM_KEYDOWN) {
        if (g_searchFocus) {
            if (wp == VK_BACK && !g_search.empty()) g_search.pop_back();
            else if (wp == VK_RETURN) { g_searchFocus = false; setStatus("Busqueda: " + g_search); }
            else if (wp == VK_ESCAPE) { g_searchFocus = false; g_search.clear(); }
            else if (wp >= 32 && wp < 127) g_search.push_back(static_cast<char>(wp));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (wp == VK_SPACE) {
            std::string e;
            bool ok = g_engine && g_engine->isPlaying() ? (g_engine->stopPlayback(), true) : g_engine->play(e);
            setStatus(ok ? (g_engine->isPlaying() ? "Play" : "Stop") : ("Play: " + e));
            return 0;
        }
        if (wp >= '1' && wp <= '9') { g_view = static_cast<int>(wp - '1'); if (g_view == 5) refreshAutomation(); if (g_view == 6) refreshLibraries(); if (g_view == 3) refreshFx(); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if ((wp == 'T' || wp == 't') && g_view == 2) { g_pianoTool = 1 - g_pianoTool; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (wp == VK_DELETE && g_selClip) {
            int64_t tid = 0;
            for (const auto& c : g_clips) if (c.id == g_selClip) { tid = c.trackId; break; }
            for (const auto& t : g_tracks) {
                if (t.id != tid) continue;
                auto p = json::Value::object();
                p.set("trackId", json::Value::integer(t.id));
                p.set("clipId", json::Value::integer(g_selClip));
                p.set("kind", json::Value::str(t.kind));
                auto r = ex("clip.delete", p);
                setStatus(r.ok ? "Clip eliminado" : std::string("Error: ") + r.error.code);
                break;
            }
            g_selClip = 0; refreshAll();
            return 0;
        }
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC scr = BeginPaint(hwnd, &ps);
        DB db;
        db.begin(scr, rc);
        HDC h = db.on ? db.dc : scr;
        fill(h, 0, 0, W, H, P().bg);
        drawTop(h, W);
        drawTabs(h, W);
        drawSidebar(h, H);
        if (g_view == 0) drawSession(h, W, H);
        else if (g_view == 1) drawArrangement(h, W, H);
        else if (g_view == 2) drawPiano(h, W, H);
        else if (g_view == 3) drawMixer(h, W, H);
        else if (g_view == 4) drawRack(h, W, H);
        else if (g_view == 5) drawAutomation(h, W, H);
        else if (g_view == 6) drawLibrary(h, W, H);
        else if (g_view == 7) drawAI(h, W, H);
        else drawLearn(h, W, H);
        if (g_showSettings) drawSettings(h, W, H);
        drawStatus(h, W, H);
        drawToasts(h, W, H);
        db.end(scr);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hinst, HINSTANCE, LPSTR cmd, int show) {
    InitCommonControls();
    WNDCLASSA wc{};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = hinst;
    wc.lpszClassName = "DawaiStudioWindow";
    wc.hbrBackground = CreateSolidBrush(RGB(24, 25, 29));
    RegisterClassA(&wc);
    g_font = CreateFontA(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_fontBold = CreateFontA(-13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_fontBig = CreateFontA(-24, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_fontMono = CreateFontA(-11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_MODERN, "Consolas");
    g_main = CreateWindowExA(0, "DawaiStudioWindow", "DAWAI Studio - AI-Native DAW",
                             WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 1480, 900,
                             nullptr, nullptr, hinst, nullptr);
    if (!g_main) return 1;
    ShowWindow(g_main, show);
    UpdateWindow(g_main);
    attachHooks();
    refreshTracks();
    refreshClips();
    refreshBrowser();
    InvalidateRect(g_main, nullptr, FALSE);
    // Proyecto por argumento (mismo dispatcher que API/MCP).
    std::string arg = cmd ? cmd : "";
    if (!arg.empty()) {
        if (arg[0] == '"') {
            size_t e2 = arg.find('"', 1);
            if (e2 != std::string::npos) arg = arg.substr(1, e2 - 1);
        } else {
            size_t e2 = arg.find(' ');
            if (e2 != std::string::npos) arg.resize(e2);
        }
        allowParentDir(arg);
        auto r = ex("project.load", obj({{"path", json::Value::str(arg)}}));
        if (r.ok) {
            if (g_engine) { std::string e; g_engine->publish(g_d.project(), ".", e); }
            g_selClip = 0;
            refreshAll();
            for (const auto& c : g_clips) if (!c.audio) { g_selClip = c.id; refreshNotes(); break; }
            if (!g_selTrack && !g_tracks.empty()) { g_selTrack = g_tracks[0].id; refreshFx(); }
            { RECT rc; GetClientRect(g_main, &rc); zoomFit(rc.right); }
            setStatus("Proyecto cargado: " + arg);
        } else {
            setStatus("No se pudo cargar " + arg + ": " + r.error.code);
        }
    }
    MSG m;
    while (GetMessageA(&m, nullptr, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    return 0;
}
