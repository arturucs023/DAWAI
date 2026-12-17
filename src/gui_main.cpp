// GUI Win32 profesional (Fase 5): espacios de trabajo sobre el dispatcher.
// Toda acción pasa por exec() -> Dispatcher (paridad GUI/API §5): la GUI es
// un cliente más de la misma API que MCP, API JSONL, scripting y extensiones.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <filesystem>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <memory>
#include <set>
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

// ---------------- Estado global de UI ----------------
static Dispatcher g_d;
static std::unique_ptr<daw::audio::WasapiEngine> g_engine;
static HWND g_main = nullptr;
static HWND g_status = nullptr;
static HWND g_trackList = nullptr;
static HWND g_clipList = nullptr;
static HWND g_roll = nullptr;
static HWND g_arrCanvas = nullptr;
static HWND g_mixCanvas = nullptr;
static HWND g_autoCanvas = nullptr;
static HWND g_autoLaneList = nullptr;
static HWND g_browserList = nullptr;
static HWND g_brSearch = nullptr;
static HWND g_brInfo = nullptr;
static HWND g_favBtn = nullptr;
static HWND g_brCatBtns[4] = {};
static std::vector<json::Value> g_brFavorites;
static std::vector<json::Value> g_brRecents;
static HWND g_learnProgress = nullptr;
static HWND g_learnList = nullptr;
static HWND g_learnStep = nullptr;
static HWND g_tutorQ = nullptr;
static HWND g_tutorLbl = nullptr;
static HWND g_tutorAskBtn = nullptr;
static HWND g_tutorA = nullptr;
static HWND g_tabs[7] = {};
static HWND g_ws[7] = {};
static HWND g_tempoLcd = nullptr;
static std::string g_tempoText = "120 BPM";
static int g_wsActive = 0; // 0 Arrangement 1 ChannelRack 2 PianoRoll 3 Mixer 4 Automation 5 Browser 6 Learn

static int64_t g_selTrack = 0;
static int64_t g_selClip = 0;
static int64_t g_selNote = 0;
static int64_t g_posTick = 0;
static bool g_recording = false;

struct Palette { COLORREF bg, panel, text, accent, grid, midi, audio, sel, danger; };
static const Palette kDark{ RGB(26,26,32), RGB(40,40,52), RGB(232,233,238), RGB(255,122,26), RGB(62,62,78), RGB(62,124,201), RGB(64,176,120), RGB(255,170,40), RGB(240,80,80) };
static const Palette kLight{ RGB(243,244,247), RGB(255,255,255), RGB(30,32,38), RGB(240,110,20), RGB(200,205,215), RGB(30,120,220), RGB(30,160,90), RGB(230,150,20), RGB(210,50,50) };
static const COLORREF kTrackColors[] = {
    RGB(255,122,26), RGB(0,180,180), RGB(150,100,220), RGB(90,200,110),
    RGB(80,140,255), RGB(235,110,160), RGB(240,200,70), RGB(100,220,200),
};
static COLORREF trackColor(size_t idx) { return kTrackColors[idx % 8]; }
static COLORREF blendColor(COLORREF a, COLORREF b, double t) {
    auto ch = [](BYTE x, BYTE y, double t) { return static_cast<BYTE>(x + (y - x) * t); };
    return RGB(ch(GetRValue(a), GetRValue(b), t), ch(GetGValue(a), GetGValue(b), t),
               ch(GetBValue(a), GetBValue(b), t));
}
static void roundRectFill(HDC hdc, const RECT& rc, int radius, COLORREF fill, COLORREF penColor, int penW = 1) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, penW, penColor);
    HBRUSH ob = static_cast<HBRUSH>(SelectObject(hdc, br));
    HPEN op = static_cast<HPEN>(SelectObject(hdc, pen));
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pen);
}
// Doble bufer para pintado sin parpadeo: dibujar en memDC y BitBlt al final.
struct DoubleBuffer {
    HDC mem = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ oldBmp = nullptr;
    bool active = false;
    void begin(HDC scr, const RECT& rc) {
        int w = std::max(1, static_cast<int>(rc.right - rc.left));
        int h = std::max(1, static_cast<int>(rc.bottom - rc.top));
        mem = CreateCompatibleDC(scr);
        if (!mem) { mem = scr; return; }
        bmp = CreateCompatibleBitmap(scr, w, h);
        if (!bmp) { DeleteDC(mem); mem = scr; return; }
        oldBmp = SelectObject(mem, bmp);
        active = true;
    }
    void blit(HDC scr) {
        if (!active) return;
        BITMAP bm{};
        GetObjectA(bmp, sizeof(bm), &bm);
        BitBlt(scr, 0, 0, bm.bmWidth, bm.bmHeight, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp);
        DeleteObject(bmp);
        DeleteDC(mem);
        active = false;
        mem = nullptr;
        bmp = nullptr;
    }
};

static HFONT g_font = nullptr;
static HFONT g_fontBold = nullptr;
static HFONT g_fontTiny = nullptr;
static HFONT g_fontLogo = nullptr;
static std::string g_statusText = "Listo";
static std::vector<float> g_meterPeaks;
// Layout global: sidebar de browser siempre visible (estilo FL/Cubase).
static const int kContentX = 228;
static HWND g_sidebar = nullptr;
static HWND g_logo = nullptr;
static HWND g_masterMeter = nullptr;
static HWND g_lblBrowser = nullptr;
static HWND g_lblTrack = nullptr;
static HWND g_lblClip = nullptr;
static HWND g_snapBtn = nullptr;
static HWND g_arrHint = nullptr;
static HWND g_rollSnapBtn = nullptr;
static HWND g_scaleBtn = nullptr;
static HWND g_rackResBtn = nullptr;
static HWND g_rackPatBtn = nullptr;
static HWND g_rackSwingBtn = nullptr;
// Comps (PPQ 960): cache de la firma temporal para rejas/reglas.
static int g_timeNum = 4, g_timeDen = 4;
static double g_tempoBpm = 120.0;
static double g_masterGainDb = 0.0;
static int64_t barTicks() { return 960LL * g_timeNum * 4 / std::max(1, g_timeDen); }
static int64_t beatTicks() { return 3840LL / g_timeDen; }
static bool g_darkTheme = true;
static const Palette& pal() { return g_darkTheme ? kDark : kLight; }

struct TrackInfo {
    int64_t id = 0;
    std::string name, kind;
    double gainDb = 0, pan = 0;
    bool mute = false, solo = false;
    std::string instrument; // texto visible: preset (sintetizador) o plugin
    std::string instrumentKind;   // kind real (builtin.synth, dawai.*, vst3:/clap:)
    std::string instrumentPreset; // preset actual si aplica
};
static std::vector<TrackInfo> g_tracks;
struct ClipInfo {
    int64_t trackId = 0, id = 0;
    bool audio = false;
    std::string name;
    int64_t start = 0, len = 0;
    // Previews reales para la Playlist: notas (midi) y picos (audio).
    struct MiniNote { int64_t start = 0; int pitch = 0; int64_t len = 0; };
    std::vector<MiniNote> miniNotes;
    std::vector<float> peaks;
};
static std::map<int64_t, std::vector<float>> g_waveCache;
static std::vector<ClipInfo> g_clips;
static json::Value g_autoLanes = json::Value::array();
static int g_selLaneIdx = -1;
static std::vector<json::Value> g_browserItems;
static std::vector<std::string> g_lessonIds;
static json::Value g_tutorProposals = json::Value::array();

static CallContext guiCtx() {
    CallContext c;
    c.permissions = {"read", "edit", "delete", "export", "file"};
    c.confirm = true;
    c.actor = "gui";
    return c;
}
static ExecResult exec(const std::string& cmd, json::Value params) {
    return g_d.execute(cmd, params, guiCtx());
}

// Fase 2B.1: el cwd ya no es una excepcion universal de permisos; cada accion
// explicita del usuario concede solo el directorio implicado.
static void allowParentDir(const std::string& filePath) {
    std::error_code ec;
    fs::path p = fs::absolute(fs::path(filePath), ec);
    if (ec) p = fs::path(filePath);
    if (p.has_parent_path()) g_d.allowDir(p.parent_path().string());
}
static json::Value obj() { return json::Value::object(); }
static void setStatus(const std::string& s) {
    if (s == g_statusText) return; // sin cambios: no repintar (anti-parpadeo)
    g_statusText = s;
    if (g_status) InvalidateRect(g_status, nullptr, FALSE);
}
static const TrackInfo* trackById(int64_t id) {
    for (const auto& t : g_tracks) if (t.id == id) return &t;
    return nullptr;
}

// ---------------- Refrescos de estado ----------------
static void refreshTransportLabel() {
    auto r = exec("transport.get", obj());
    if (!r.ok) return;
    g_posTick = r.result.find("positionTick")->asInt();
    if (r.result.find("tempoBpm")) g_tempoBpm = r.result.find("tempoBpm")->asDouble();
    if (r.result.find("masterGainDb")) g_masterGainDb = r.result.find("masterGainDb")->asDouble();
    char buf[384];
    std::snprintf(buf, sizeof(buf), "stateVersion=%lld  posicion=%lld ticks  tempo=%.1f  %s%s",
                  static_cast<long long>(g_d.stateVersion()),
                  static_cast<long long>(g_posTick),
                  r.result.find("tempoBpm")->asDouble(),
                  r.result.find("playing")->asBool() ? "[reproduciendo] " : "",
                  g_recording ? "[GRABANDO]" : "");
    setStatus(buf);
    if (r.result.find("timeSignatureNumerator") && r.result.find("timeSignatureDenominator")) {
        g_timeNum = static_cast<int>(r.result.find("timeSignatureNumerator")->asInt());
        g_timeDen = static_cast<int>(r.result.find("timeSignatureDenominator")->asInt());
        if (g_timeNum < 1 || g_timeNum > 32) g_timeNum = 4;
        if (g_timeDen < 1 || g_timeDen > 32) g_timeDen = 4;
    }
    if (g_tempoLcd) {
        int64_t bT = std::max<int64_t>(1, barTicks());
        int64_t beatT = std::max<int64_t>(1, beatTicks());
        int64_t bar = g_posTick / bT + 1;
        int64_t beat = (g_posTick % bT) / beatT + 1;
        char tb[64];
        std::snprintf(tb, sizeof(tb), "%.0f BPM BAR %lld.%lld", r.result.find("tempoBpm")->asDouble(),
                      static_cast<long long>(bar), static_cast<long long>(beat));
        if (g_tempoText != tb) {
            g_tempoText = tb;
            InvalidateRect(g_tempoLcd, nullptr, FALSE);
        }
    }
}

static void refreshTracks(bool keepSelection = true) {
    auto r = exec("track.list", obj());
    g_tracks.clear();
    if (r.ok) {
        for (const auto& t : r.result.asArray()) {
            TrackInfo ti;
            ti.id = t.find("id")->asInt();
            ti.name = t.find("name")->asString();
            ti.kind = t.find("kind")->asString();
            ti.gainDb = t.find("gainDb")->asDouble();
            ti.pan = t.find("pan")->asDouble();
            ti.mute = t.find("mute")->asBool();
            ti.solo = t.find("solo")->asBool();
            if (t.find("instrument")) {
                const json::Value* ins = t.find("instrument");
                std::string ik = ins->find("kind") ? ins->find("kind")->asString() : "";
                std::string pr = ins->find("preset") ? ins->find("preset")->asString() : "";
                ti.instrumentKind = ik;
                ti.instrumentPreset = pr;
                if (ik == "builtin.synth") ti.instrument = pr.empty() ? "Synth" : pr;
                else if (ik.rfind("dawai.", 0) == 0 && !pr.empty()) ti.instrument = pr;
                else if (!ik.empty()) {
                    size_t colon = ik.find(':');
                    std::string tail = colon == std::string::npos ? ik : ik.substr(colon + 1);
                    size_t slash = tail.find_last_of("/\\");
                    if (slash != std::string::npos) tail = tail.substr(slash + 1);
                    ti.instrument = tail;
                }
            }
            g_tracks.push_back(ti);
        }
    }
    if (g_trackList) {
        SendMessageA(g_trackList, LB_RESETCONTENT, 0, 0);
        int selIdx = -1;
        for (size_t i = 0; i < g_tracks.size(); ++i) {
            std::string label = g_tracks[i].name + " [" + g_tracks[i].kind + "]";
            int where = static_cast<int>(SendMessageA(g_trackList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())));
            SendMessageA(g_trackList, LB_SETITEMDATA, where, static_cast<LPARAM>(g_tracks[i].id));
            if (keepSelection && g_tracks[i].id == g_selTrack) selIdx = static_cast<int>(i);
        }
        if (selIdx >= 0) SendMessageA(g_trackList, LB_SETCURSEL, selIdx, 0);
    }
}

static void refreshClipsCache() {
    g_clips.clear();
    for (const auto& t : g_tracks) {
        auto p = obj();
        p.set("trackId", json::Value::integer(t.id));
        auto r = exec("clip.list", p);
        if (!r.ok) continue;
        for (const auto& c : r.result.asArray()) {
            ClipInfo ci;
            ci.trackId = t.id;
            ci.id = c.find("id")->asInt();
            ci.audio = c.find("kind")->asString() == "audio";
            ci.name = c.find("name")->asString();
            ci.start = c.find("startTick")->asInt();
            ci.len = c.find("lengthTicks")->asInt();
            if (!ci.audio) {
                auto gp = obj();
                gp.set("trackId", json::Value::integer(t.id));
                gp.set("clipId", json::Value::integer(ci.id));
                auto gr = exec("midi.get_clip", gp);
                if (gr.ok) {
                    const auto& notes = gr.result.find("notes")->asArray();
                    size_t stride = notes.size() > 300 ? (notes.size() / 300 + 1) : 1;
                    for (size_t ni = 0; ni < notes.size(); ni += stride) {
                        ClipInfo::MiniNote mn;
                        mn.start = notes[ni].find("startTick")->asInt();
                        mn.pitch = static_cast<int>(notes[ni].find("pitch")->asInt());
                        mn.len = notes[ni].find("lengthTicks")->asInt();
                        ci.miniNotes.push_back(mn);
                    }
                }
            } else {
                auto it = g_waveCache.find(ci.id);
                if (it == g_waveCache.end()) {
                    auto gp = obj();
                    gp.set("trackId", json::Value::integer(t.id));
                    gp.set("clipId", json::Value::integer(ci.id));
                    gp.set("buckets", json::Value::integer(512));
                    auto gr = exec("clip.waveform", gp);
                    if (gr.ok) {
                        std::vector<float> pk;
                        for (const auto& v : gr.result.find("peaks")->asArray())
                            pk.push_back(static_cast<float>(v.asDouble()));
                        it = g_waveCache.emplace(ci.id, std::move(pk)).first;
                    }
                }
                if (it != g_waveCache.end()) ci.peaks = it->second;
            }
            g_clips.push_back(ci);
        }
    }
    if (g_clipList) {
        SendMessageA(g_clipList, LB_RESETCONTENT, 0, 0);
        int selIdx = -1;
        int idx = 0;
        for (const auto& c : g_clips) {
            if (c.trackId != g_selTrack) continue;
            std::string label = c.name + (c.audio ? " (audio)" : " (midi)");
            int w = static_cast<int>(SendMessageA(g_clipList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())));
            SendMessageA(g_clipList, LB_SETITEMDATA, w, static_cast<LPARAM>(c.id));
            if (c.id == g_selClip) selIdx = idx;
            ++idx;
        }
        if (selIdx >= 0) SendMessageA(g_clipList, LB_SETCURSEL, selIdx, 0);
    }
    if (g_arrCanvas) InvalidateRect(g_arrCanvas, nullptr, TRUE);
}

static void refreshAutomation() {
    g_autoLanes = json::Value::array();
    {
        auto r = exec("automation.list", obj()); // sin filtro: todas (se filtra aqui)
        if (r.ok) {
            for (const auto& l : r.result.asArray()) {
                int64_t ltid = l.find("trackId")->asInt();
                std::string target = l.find("target")->asString();
                bool own = g_selTrack != 0 && ltid == g_selTrack;
                bool isMaster = target == "masterGainDb";
                bool isSend = target == "sendDb" && ltid == g_selTrack;
                if (own || isMaster || isSend) g_autoLanes.push(l);
            }
        }
    }
    if (g_selLaneIdx >= static_cast<int>(g_autoLanes.asArray().size())) g_selLaneIdx = -1;
    if (g_autoLaneList) {
        SendMessageA(g_autoLaneList, LB_RESETCONTENT, 0, 0);
        int idx = 0;
        for (const auto& l : g_autoLanes.asArray()) {
            std::string target = l.find("target")->asString();
            std::string label;
            if (target == "gainDb") label = "Volumen";
            else if (target == "pan") label = "Paneo";
            else if (target == "masterGainDb") label = "Master ganancia";
            else if (target == "sendDb") {
                const TrackInfo* bus = nullptr;
                for (const auto& t2 : g_tracks) if (t2.id == l.find("effectId")->asInt()) bus = &t2;
                label = "Envio -> " + (bus ? bus->name : std::string("?"));
            } else if (target == "fxParam")
                label = "FxP fx" + std::to_string(l.find("effectId")->asInt()) + " p" + std::to_string(l.find("paramId")->asInt());
            else label = target;
            label += " (" + std::to_string(l.find("points")->asArray().size()) + " pts)";
            int w = static_cast<int>(SendMessageA(g_autoLaneList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())));
            SendMessageA(g_autoLaneList, LB_SETITEMDATA, w, static_cast<LPARAM>(l.find("id")->asInt()));
            if (idx == g_selLaneIdx) SendMessageA(g_autoLaneList, LB_SETCURSEL, idx, 0);
            ++idx;
        }
        if (g_selLaneIdx < 0 && !g_autoLanes.asArray().empty()) {
            g_selLaneIdx = 0;
            SendMessageA(g_autoLaneList, LB_SETCURSEL, 0, 0);
        }
    }
    if (g_autoCanvas) InvalidateRect(g_autoCanvas, nullptr, TRUE);
}

static void setWorkspace(int idx); // definida mas abajo (seccion de IDs/main)

// ---------------- Browser (sidebar profesional) ----------------
static int g_brCat = 0; // 0 plugins, 1 samples, 2 favoritos, 3 recientes
static std::vector<json::Value> g_brPlugins;
static std::vector<json::Value> g_brNatives; // catalogo instruments.list (crudo)
static std::vector<json::Value> g_brSamples;
static std::vector<json::Value> g_brItems;
static std::string brLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
static bool brItemIsSample(const json::Value& it) {
    if (it.find("kind") && it.find("kind")->isString()) {
        std::string k = it.find("kind")->asString();
        if (k == "sample") return true;
        if (k == "plugin") return false;
    }
    return it.find("durationSeconds") != nullptr;
}
static std::string brItemId(const json::Value& it) {
    std::string path = it.find("path") ? it.find("path")->asString() : "";
    if (it.find("kind") && it.find("kind")->isString() && it.find("kind")->asString() == "native")
        return "n|" + (it.find("nativeId") ? it.find("nativeId")->asString() : std::string("?"));
    if (brItemIsSample(it)) return "s|" + path;
    std::string cid = it.find("classId") ? it.find("classId")->asString() : "";
    return "p|" + path + "#" + cid;
}
static json::Value brNormalizePlugin(const json::Value& e) {
    json::Value j = json::Value::object();
    j.set("kind", json::Value::str("plugin"));
    j.set("label", json::Value::str(e.find("name") && e.find("name")->isString() && !e.find("name")->asString().empty()
                                       ? e.find("name")->asString()
                                       : std::string("(sin nombre)")));
    j.set("path", json::Value::str(e.find("path") ? e.find("path")->asString() : ""));
    j.set("format", json::Value::str(e.find("format") ? e.find("format")->asString() : "?"));
    j.set("classId", json::Value::str(e.find("classId") ? e.find("classId")->asString() : ""));
    j.set("loadable", json::Value::boolean(e.find("loadable") ? e.find("loadable")->asBool() : false));
    if (e.find("latencySamples")) j.set("latencySamples", *e.find("latencySamples"));
    return j;
}
static json::Value brNormalizeSample(const json::Value& e) {
    json::Value j = json::Value::object();
    j.set("kind", json::Value::str("sample"));
    j.set("label", json::Value::str(e.find("name") ? e.find("name")->asString() : "?"));
    j.set("path", json::Value::str(e.find("path") ? e.find("path")->asString() : ""));
    if (e.find("durationSeconds")) j.set("durationSeconds", *e.find("durationSeconds"));
    if (e.find("sampleRate")) j.set("sampleRate", *e.find("sampleRate"));
    if (e.find("channels")) j.set("channels", *e.find("channels"));
    if (e.find("readable")) j.set("readable", *e.find("readable"));
    // Campos de biblioteca registrada (cuando vienen de library.search).
    if (e.find("format")) j.set("format", *e.find("format"));
    if (e.find("libraryId")) j.set("libraryId", *e.find("libraryId"));
    if (e.find("bpm")) j.set("bpm", *e.find("bpm"));
    if (e.find("bpmEstimated")) j.set("bpmEstimated", *e.find("bpmEstimated"));
    if (e.find("key")) j.set("key", *e.find("key"));
    if (e.find("keyEstimated")) j.set("keyEstimated", *e.find("keyEstimated"));
    if (e.find("tags")) j.set("tags", *e.find("tags"));
    if (e.find("favorite")) j.set("favorite", *e.find("favorite"));
    if (e.find("bitDepth")) j.set("bitDepth", *e.find("bitDepth"));
    return j;
}
static json::Value brNormalizeNative(const json::Value& e) {
    json::Value j = json::Value::object();
    j.set("kind", json::Value::str("native"));
    std::string idStr = e.find("id") ? e.find("id")->asString() : "";
    std::string nm = e.find("name") && e.find("name")->isString() && !e.find("name")->asString().empty()
                         ? e.find("name")->asString()
                         : idStr;
    j.set("label", json::Value::str(nm));
    j.set("path", json::Value::str(""));
    j.set("format", json::Value::str("native"));
    j.set("classId", json::Value::str(idStr));
    j.set("nativeId", json::Value::str(idStr));
    j.set("category", json::Value::str(e.find("category") ? e.find("category")->asString() : ""));
    j.set("loadable", json::Value::boolean(true));
    if (e.find("presets")) j.set("presets", *e.find("presets"));
    return j;
}
static bool ensureNativeCatalog() {
    if (!g_brNatives.empty()) return true;
    auto r = exec("instruments.list", obj());
    if (!r.ok) return false;
    if (r.result.isArray()) {
        for (const auto& e : r.result.asArray()) g_brNatives.push_back(e);
    } else if (r.result.find("instruments") && r.result.find("instruments")->isArray()) {
        for (const auto& e : r.result.find("instruments")->asArray()) g_brNatives.push_back(e);
    } else {
        return false;
    }
    return !g_brNatives.empty();
}
static const json::Value* findNativeDef(const std::string& idStr) {
    if (!ensureNativeCatalog()) return nullptr;
    for (const auto& e : g_brNatives)
        if (e.find("id") && e.find("id")->asString() == idStr) return &e;
    return nullptr;
}
// Inserta un sample del Browser en una pista de audio: via library.load_sample
// si procede de una biblioteca registrada, o audio.create_clip si es indexado ad-hoc.
static ExecResult insertSampleToTrack(const json::Value& item, int64_t trackId, int64_t startTick) {
    std::string path = item.find("path") ? item.find("path")->asString() : "";
    auto p = obj();
    p.set("trackId", json::Value::integer(trackId));
    p.set("startTick", json::Value::integer(startTick));
    if (item.find("libraryId")) {
        p.set("path", json::Value::str(path));
        p.set("target", json::Value::str("playlist"));
        return exec("library.load_sample", p);
    }
    p.set("sourcePath", json::Value::str(path));
    return exec("audio.create_clip", p);
}
static bool brIsFavorite(const std::string& id) {
    for (const auto& f : g_brFavorites)
        if (brItemId(f) == id) return true;
    return false;
}
static void brTouchRecent(const json::Value& item) {
    std::string id = brItemId(item);
    g_brRecents.erase(std::remove_if(g_brRecents.begin(), g_brRecents.end(),
                                     [&](const json::Value& v) { return brItemId(v) == id; }),
                      g_brRecents.end());
    g_brRecents.insert(g_brRecents.begin(), item);
    if (g_brRecents.size() > 10) g_brRecents.resize(10);
}
static void updateBrowserInfo(int idx) {
    if (!g_brInfo) return;
    if (idx < 0 || idx >= static_cast<int>(g_brItems.size())) {
        SetWindowTextA(g_brInfo, "(selecciona un elemento del Browser)");
        return;
    }
    const json::Value& it = g_brItems[static_cast<size_t>(idx)];
    std::string path = it.find("path") ? it.find("path")->asString() : "";
    std::string tail = fs::path(path).filename().string();
    std::string label = it.find("label") ? it.find("label")->asString() : "?";
    std::string txt;
    if (brItemIsSample(it)) {
        char buf[512];
        double dur = it.find("durationSeconds") ? it.find("durationSeconds")->asDouble() : 0.0;
        int64_t sr = it.find("sampleRate") ? it.find("sampleRate")->asInt() : 0;
        int64_t ch = it.find("channels") ? it.find("channels")->asInt() : 0;
        std::snprintf(buf, sizeof(buf), "%s\r\n%.1f s | %lld Hz | %lld ch\r\n%s", label.c_str(), dur,
                      static_cast<long long>(sr), static_cast<long long>(ch), tail.c_str());
        txt = buf;
        std::string fmt = it.find("format") ? it.find("format")->asString() : "";
        if (!fmt.empty()) txt += "\r\nFormato: " + fmt;
        if (it.find("bpm") && it.find("bpm")->asDouble() > 0.0) {
            char bb[96];
            bool est = it.find("bpmEstimated") && it.find("bpmEstimated")->asBool();
            std::snprintf(bb, sizeof(bb), "\r\nBPM %.0f%s", it.find("bpm")->asDouble(), est ? " (estimado)" : "");
            txt += bb;
        }
        if (it.find("key") && !it.find("key")->asString().empty()) {
            bool est = it.find("keyEstimated") && it.find("keyEstimated")->asBool();
            txt += "\r\nTonalidad: " + it.find("key")->asString() + (est ? " (estimada)" : "");
        }
        if (it.find("tags") && it.find("tags")->isArray()) {
            txt += "\r\nEtiquetas:";
            for (const auto& tv : it.find("tags")->asArray()) txt += " " + tv.asString();
        }
        if (it.find("readable") && !it.find("readable")->asBool())
            txt += "\r\n(sin decodificacion en este motor: solo metadatos)";
    } else {
        std::string fmt = it.find("format") ? it.find("format")->asString() : "?";
        bool loadable = it.find("loadable") ? it.find("loadable")->asBool() : false;
        std::string lat = it.find("latencySamples") ? (" · lat " + std::to_string(it.find("latencySamples")->asInt())) : "";
        txt = label + "\r\n[" + fmt + "]" + (loadable ? "" : " (no cargable)") + lat;
        if (it.find("category") && !it.find("category")->asString().empty())
            txt += "\r\nCategoria: " + it.find("category")->asString();
        if (!tail.empty()) txt += "\r\n" + tail;
    }
    SetWindowTextA(g_brInfo, txt.c_str());
    if (g_favBtn)
        SendMessageA(g_favBtn, BM_SETCHECK, brIsFavorite(brItemId(it)) ? BST_CHECKED : BST_UNCHECKED, 0);
}
static void refreshBrowserList() {
    g_brItems.clear();
    std::string q;
    if (g_brSearch) {
        char buf[256] = {};
        GetWindowTextA(g_brSearch, buf, sizeof(buf));
        q = brLower(buf);
    }
    auto matches = [&](const std::string& hay) { return q.empty() || brLower(hay).find(q) != std::string::npos; };
    if (g_brCat == 0) {
        for (const auto& e : g_brPlugins) {
            json::Value n = brNormalizePlugin(e);
            if (matches(n.find("label")->asString() + " " + n.find("path")->asString())) g_brItems.push_back(n);
        }
        // Instrumentos nativos DAWAI (mismo dispatcher: instrument.set_native).
        ensureNativeCatalog();
        for (const auto& e : g_brNatives) {
            std::string nid = e.find("id") ? e.find("id")->asString() : "";
            if (nid == "dawai.sampler") continue; // el sampler se carga con un sample (load_sample)
            json::Value n = brNormalizeNative(e);
            std::string hay = n.find("label")->asString() + " " + nid + " " +
                              (n.find("category") ? n.find("category")->asString() : "");
            if (matches(hay)) g_brItems.push_back(n);
        }
    } else if (g_brCat == 1) {
        for (const auto& e : g_brSamples) {
            json::Value n = brNormalizeSample(e);
            if (matches(n.find("label")->asString() + " " + n.find("path")->asString())) g_brItems.push_back(n);
        }
    } else if (g_brCat == 2) {
        for (const auto& e : g_brFavorites)
            if (matches(e.find("label")->asString() + " " + e.find("path")->asString())) g_brItems.push_back(e);
    } else {
        for (const auto& e : g_brRecents)
            if (matches(e.find("label")->asString() + " " + e.find("path")->asString())) g_brItems.push_back(e);
    }
    if (g_browserList) {
        SendMessageA(g_browserList, LB_RESETCONTENT, 0, 0);
        for (size_t i = 0; i < g_brItems.size(); ++i) {
            const auto& it = g_brItems[i];
            std::string label;
            if (brItemIsSample(it)) {
                label = it.find("label")->asString();
                if (it.find("durationSeconds")) {
                    char db[32];
                    std::snprintf(db, sizeof(db), " %.1fs", it.find("durationSeconds")->asDouble());
                    label += db;
                }
            } else {
                label = it.find("label")->asString();
                std::string fmt = it.find("format") ? it.find("format")->asString() : "?";
                bool loadable = it.find("loadable") ? it.find("loadable")->asBool() : false;
                label += " [" + fmt + "]" + (loadable ? "" : " (no cargable)");
                if (it.find("latencySamples")) label += " lat=" + std::to_string(it.find("latencySamples")->asInt());
            }
            int w = static_cast<int>(SendMessageA(g_browserList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())));
            SendMessageA(g_browserList, LB_SETITEMDATA, w, static_cast<LPARAM>(i));
        }
        if (!g_brItems.empty()) SendMessageA(g_browserList, LB_SETCURSEL, 0, 0);
    }
    updateBrowserInfo(g_brItems.empty() ? -1 : 0);
}
static void setBrowserCategory(int cat) {
    g_brCat = cat;
    for (int i = 0; i < 4; ++i) {
        HWND b = g_brCatBtns[i];
        if (b) {
            SendMessageA(b, BM_SETCHECK, i == cat ? BST_CHECKED : BST_UNCHECKED, 0);
            InvalidateRect(b, nullptr, FALSE);
        }
    }
    refreshBrowserList();
}

// ---------------- Piano Roll (editor MIDI) ----------------
static const int kRollKeysW = 56;
static const int kRollRulerH = 20;
static const int kRollLaneH = 62;
static int g_pitchHi = 84, g_pitchLo = 36;
static int64_t g_rollOff = 0;       // desplazamiento horizontal (ticks rel. al clip)
static int64_t g_rollViewTicks = 0; // 0 = todo el clip
static int g_rollTool = 0;          // 0 dibujar, 1 seleccionar, 2 borrar
static const int64_t kRollSnaps[4] = {120, 240, 480, 960};
static const char* kRollSnapNames[4] = {"1/32", "1/16", "1/8", "1/4"};
static int g_rollSnapIdx = 1;
struct ScaleDef { const char* name; int pcs[7]; int count; };
static const ScaleDef kScales[4] = {
    {"C mayor", {0, 2, 4, 5, 7, 9, 11}, 7},
    {"C menor", {0, 2, 3, 5, 7, 8, 10}, 7},
    {"C pent. mayor", {0, 2, 4, 7, 9, 0, 0}, 5},
    {"D dorico", {2, 4, 5, 7, 9, 11, 0}, 7},
};
static int g_scaleIdx = 0;
static bool scaleContains(int pc) {
    const ScaleDef& sc = kScales[g_scaleIdx];
    for (int i = 0; i < sc.count; ++i)
        if (sc.pcs[i] == pc) return true;
    return false;
}
static int64_t rollStartTick() {
    for (const auto& c : g_clips) if (c.id == g_selClip) return c.start;
    return 0;
}
static int64_t rollVisibleTicks() {
    for (const auto& c : g_clips) if (c.id == g_selClip) return std::max<int64_t>(960, c.len);
    return 3840;
}
static int64_t rollWinTicks() { return g_rollViewTicks > 0 ? g_rollViewTicks : rollVisibleTicks(); }
static void rollClampView() {
    int64_t clipLen = rollVisibleTicks();
    int64_t view = rollWinTicks();
    if (view >= clipLen) g_rollOff = 0;
    g_rollOff = std::max<int64_t>(0, std::min(g_rollOff, std::max<int64_t>(0, clipLen - view)));
}
static RECT rollArea(const RECT& rc) {
    return RECT{rc.left + kRollKeysW, rc.top + kRollRulerH, rc.right, rc.bottom - kRollLaneH};
}
static int tickToX(int64_t tick, const RECT& rc) {
    RECT a = rollArea(rc);
    int64_t winStart = rollStartTick() + g_rollOff;
    double t = static_cast<double>(tick - winStart) / static_cast<double>(std::max<int64_t>(1, rollWinTicks()));
    return static_cast<int>(a.left + t * (a.right - a.left));
}
static int64_t xToTick(int x, const RECT& rc) {
    RECT a = rollArea(rc);
    double t = (a.right > a.left) ? static_cast<double>(x - a.left) / (a.right - a.left) : 0;
    return rollStartTick() + g_rollOff + static_cast<int64_t>(t * static_cast<double>(rollWinTicks()));
}
static int pitchToY(int pitch, const RECT& rc) {
    RECT a = rollArea(rc);
    int rows = g_pitchHi - g_pitchLo + 1;
    double t = static_cast<double>(g_pitchHi - pitch) / rows;
    return static_cast<int>(a.top + t * (a.bottom - a.top));
}
static int yToPitch(int y, const RECT& rc) {
    RECT a = rollArea(rc);
    int rows = g_pitchHi - g_pitchLo + 1;
    double t = (a.bottom > a.top) ? static_cast<double>(y - a.top) / (a.bottom - a.top) : 0;
    int p = g_pitchHi - static_cast<int>(t * rows);
    return std::max(g_pitchLo, std::min(g_pitchHi, p));
}
static std::vector<MidiNote> currentNotes() {
    std::vector<MidiNote> out;
    if (g_selTrack == 0 || g_selClip == 0) return out;
    auto p = obj();
    p.set("trackId", json::Value::integer(g_selTrack));
    p.set("clipId", json::Value::integer(g_selClip));
    auto r = exec("midi.get_clip", p);
    if (!r.ok) return out;
    for (const auto& n : r.result.find("notes")->asArray()) {
        MidiNote mn;
        mn.id = n.find("id")->asInt();
        mn.pitch = static_cast<int>(n.find("pitch")->asInt());
        mn.startTick = n.find("startTick")->asInt();
        mn.lengthTicks = n.find("lengthTicks")->asInt();
        mn.velocity = static_cast<int>(n.find("velocity")->asInt());
        out.push_back(mn);
    }
    return out;
}
static std::string noteName(int pitch) {
    static const char* names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    int pc = ((pitch % 12) + 12) % 12;
    return std::string(names[pc]) + std::to_string(pitch / 12 - 1);
}
static std::string chordNameFor(const std::vector<int>& pitches) {
    bool present[12] = {};
    for (int p2 : pitches) present[((p2 % 12) + 12) % 12] = true;
    int distinct = 0;
    for (bool b : present) if (b) ++distinct;
    if (distinct < 3 || distinct > 4) return "";
    struct Q { const char* suffix; int iv[4]; int n; };
    static const Q quals[] = {
        {"", {0, 4, 7, -1}, 3}, {"m", {0, 3, 7, -1}, 3}, {"dim", {0, 3, 6, -1}, 3},
        {"aug", {0, 4, 8, -1}, 3}, {"maj7", {0, 4, 7, 11}, 4}, {"m7", {0, 3, 7, 10}, 4},
        {"7", {0, 4, 7, 10}, 4},
    };
    for (int root = 0; root < 12; ++root) {
        if (!present[root]) continue;
        for (const auto& q : quals) {
            if (q.n != distinct) continue;
            bool ok = true;
            for (int i = 0; i < q.n; ++i)
                if (!present[((root + q.iv[i]) % 12 + 12) % 12]) ok = false;
            if (ok) {
                static const char* rn[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
                return std::string(rn[root]) + q.suffix;
            }
        }
    }
    return "";
}
static std::set<int64_t> g_selNotes;
static bool g_dragging = false;
static bool g_rollResizing = false;
static int64_t g_rollResizeId = 0, g_rollResizeOrigLen = 0, g_rollResizeOrigStart = 0, g_rollResizePreviewLen = 0;
static int g_rollResizeMouseX = 0;
struct RollDragRef { int64_t id = 0, start = 0; int pitch = 0; };
static std::vector<RollDragRef> g_rollDragSet;
static int64_t g_dragNote = 0;
static int64_t g_dragStartTick = 0;
static int g_dragStartPitch = 0;
static int g_dragMouseX = 0, g_dragMouseY = 0;
static bool g_velDragging = false;
static int64_t g_velNote = 0;
static bool g_eraseDrag = false;
static bool g_marquee = false;
static int g_mqX0 = 0, g_mqY0 = 0, g_mqX1 = 0, g_mqY1 = 0;
static MidiNote* hitNote(int mx, int my, const RECT& rc, int& outPitch, int64_t& outTickRel) {
    static std::vector<MidiNote> notes;
    notes = currentNotes();
    int64_t startClip = rollStartTick();
    for (auto& n : notes) {
        int x1 = tickToX(startClip + n.startTick, rc);
        int x2 = tickToX(startClip + n.startTick + n.lengthTicks, rc);
        int y1 = pitchToY(n.pitch + 1, rc);
        int y2 = pitchToY(n.pitch, rc);
        if (mx >= x1 && mx <= x2 && my >= y1 && my <= y2) {
            outPitch = n.pitch;
            outTickRel = n.startTick;
            return &n;
        }
    }
    return nullptr;
}
static bool rollNoteSelected(int64_t id) {
    return id == g_selNote || g_selNotes.count(id) != 0;
}
static void applyVelocityToSelection(int vel) {
    std::set<int64_t> targets = g_selNotes;
    if (g_velNote != 0) targets.insert(g_velNote);
    if (targets.empty()) targets.insert(g_selNote);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "Velocidad: %d (%zu notas)", vel, targets.size());
    for (int64_t nid : targets) {
        auto p = obj();
        p.set("trackId", json::Value::integer(g_selTrack));
        p.set("clipId", json::Value::integer(g_selClip));
        p.set("noteId", json::Value::integer(nid));
        p.set("velocity", json::Value::integer(vel));
        exec("midi.update_note", p);
    }
    setStatus(buf);
}
static void applyVelocityFromY(HWND hwnd, int my, const RECT& rc) {
    if (!g_velDragging) return;
    double frac = static_cast<double>(rc.bottom - 4 - my) / std::max(1, kRollLaneH - 12);
    frac = std::max(0.0, std::min(1.0, frac));
    int vel = std::max(1, std::min(127, static_cast<int>(frac * 127.0)));
    applyVelocityToSelection(vel);
    InvalidateRect(hwnd, nullptr, TRUE);
}
static void deleteNoteById(int64_t nid) {
    auto p = obj();
    p.set("trackId", json::Value::integer(g_selTrack));
    p.set("clipId", json::Value::integer(g_selClip));
    p.set("noteId", json::Value::integer(nid));
    exec("midi.delete_note", p);
    g_selNotes.erase(nid);
    if (g_selNote == nid) g_selNote = 0;
}
static LRESULT CALLBACK rollWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC scrDc = BeginPaint(hwnd, &ps);
        RECT rcSafe; GetClientRect(hwnd, &rcSafe);
        DoubleBuffer dbuf;
        dbuf.begin(scrDc, rcSafe);
        HDC hdc = dbuf.mem;
        RECT rc;
        GetClientRect(hwnd, &rc);
        rollClampView();
        HBRUSH bg = CreateSolidBrush(pal().bg);
        FillRect(hdc, &rc, bg);
        DeleteObject(bg);
        RECT area = rollArea(rc);
        auto notes = currentNotes();
        int selPitch = -1;
        COLORREF noteBase = pal().midi;
        for (size_t ti = 0; ti < g_tracks.size(); ++ti)
            if (g_tracks[ti].id == g_selTrack) noteBase = trackColor(ti);
        for (const auto& n : notes) if (n.id == g_selNote) selPitch = n.pitch;
        // Regla superior: compases del proyecto en la ventana visible
        {
            RECT rr{kRollKeysW, rc.top, rc.right, rc.top + kRollRulerH};
            HBRUSH rb = CreateSolidBrush(pal().panel);
            FillRect(hdc, &rr, rb);
            DeleteObject(rb);
            HFONT of = g_fontTiny ? static_cast<HFONT>(SelectObject(hdc, g_fontTiny)) : nullptr;
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, pal().text);
            int64_t winStart = rollStartTick() + g_rollOff;
            int64_t winTicks = rollWinTicks();
            int64_t bT = std::max<int64_t>(1, barTicks());
            int64_t beatT = std::max<int64_t>(1, beatTicks());
            HPEN gp = CreatePen(PS_SOLID, 1, pal().grid);
            HPEN og = static_cast<HPEN>(SelectObject(hdc, gp));
            for (int64_t t = (winStart / bT) * bT; t <= winStart + winTicks; t += bT) {
                int x = tickToX(t, rc);
                if (x < area.left) continue;
                char nb[16];
                std::snprintf(nb, sizeof(nb), "%lld", static_cast<long long>(t / bT + 1));
                TextOutA(hdc, x + 3, rc.top + 4, nb, static_cast<int>(std::strlen(nb)));
                MoveToEx(hdc, x, area.top, nullptr);
                LineTo(hdc, x, area.bottom);
            }
            for (int64_t t = (winStart / beatT) * beatT; t <= winStart + winTicks; t += beatT) {
                int x = tickToX(t, rc);
                if (x < area.left) continue;
                MoveToEx(hdc, x, rc.top + kRollRulerH - 5, nullptr);
                LineTo(hdc, x, rc.top + kRollRulerH);
            }
            SelectObject(hdc, og);
            DeleteObject(gp);
            if (g_selClip != 0) {
                for (const auto& c : g_clips) {
                    if (c.id == g_selClip) {
                        SIZE sz2{};
                        GetTextExtentPoint32A(hdc, c.name.c_str(), static_cast<int>(c.name.size()), &sz2);
                        TextOutA(hdc, static_cast<int>(rc.right) - sz2.cx - 8, rc.top + 4, c.name.c_str(), static_cast<int>(c.name.size()));
                        break;
                    }
                }
            } else {
                const char* t = "(sin clip seleccionado)";
                TextOutA(hdc, area.left + 6, rc.top + 4, t, static_cast<int>(std::strlen(t)));
            }
            if (of) SelectObject(hdc, of);
            SetTextColor(hdc, pal().text);
        }
        // Resaltado de escala en las filas
        {
            HBRUSH sc = CreateSolidBrush(blendColor(pal().sel, pal().bg, 0.86));
            for (int p2 = g_pitchLo; p2 <= g_pitchHi; ++p2) {
                int pc = ((p2 % 12) + 12) % 12;
                if (!scaleContains(pc)) continue;
                int y1 = pitchToY(p2 + 1, rc), y2 = pitchToY(p2, rc);
                RECT kr{area.left, y1, rc.right, y2};
                FillRect(hdc, &kr, sc);
            }
            DeleteObject(sc);
        }
        // Teclado vertical (escala teñida, etiquetas de octava)
        {
            HBRUSH whiteKey = CreateSolidBrush(RGB(205, 208, 216));
            HBRUSH whiteKeyScale = CreateSolidBrush(RGB(222, 214, 192));
            HBRUSH blackKey = CreateSolidBrush(RGB(16, 16, 20));
            HBRUSH selKey = CreateSolidBrush(pal().sel);
            for (int p2 = g_pitchHi; p2 >= g_pitchLo; --p2) {
                int y1 = pitchToY(p2 + 1, rc), y2 = pitchToY(p2, rc);
                int pc = ((p2 % 12) + 12) % 12;
                bool black = (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10);
                RECT kr;
                HBRUSH use = (p2 == selPitch) ? selKey : (black ? blackKey : (scaleContains(pc) ? whiteKeyScale : whiteKey));
                if (black) kr = RECT{rc.left, y1, rc.left + 36, y2};
                else kr = RECT{rc.left, y1, rc.left + kRollKeysW, y2};
                FillRect(hdc, &kr, use);
                if (!black && pc == 0) {
                    HFONT of = g_fontTiny ? static_cast<HFONT>(SelectObject(hdc, g_fontTiny)) : nullptr;
                    SetBkMode(hdc, TRANSPARENT);
                    SetTextColor(hdc, RGB(40, 42, 50));
                    std::string nm = "C" + std::to_string(p2 / 12 - 1);
                    TextOutA(hdc, rc.left + 38, y1 + std::max(0, (y2 - y1 - 9) / 2), nm.c_str(), static_cast<int>(nm.size()));
                    SetTextColor(hdc, pal().text);
                    if (of) SelectObject(hdc, of);
                }
            }
            DeleteObject(whiteKey);
            DeleteObject(whiteKeyScale);
            DeleteObject(blackKey);
            DeleteObject(selKey);
            RECT hr{rc.left, rc.top, rc.left + kRollKeysW, rc.top + kRollRulerH};
            roundRectFill(hdc, hr, 4, pal().panel, pal().grid, 1);
            HFONT of2 = g_fontTiny ? static_cast<HFONT>(SelectObject(hdc, g_fontTiny)) : nullptr;
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, pal().text);
            const char* tl = "PIANO";
            TextOutA(hdc, rc.left + 6, rc.top + 5, tl, 5);
            SetTextColor(hdc, pal().text);
            if (of2) SelectObject(hdc, of2);
        }
        // Sombreado de filas de teclas negras
        {
            HBRUSH black = CreateSolidBrush(blendColor(pal().bg, RGB(0, 0, 0), 0.35));
            for (int p2 = g_pitchLo; p2 <= g_pitchHi; ++p2) {
                int pc = ((p2 % 12) + 12) % 12;
                if (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10) {
                    int y1 = pitchToY(p2 + 1, rc), y2 = pitchToY(p2, rc);
                    RECT kr{area.left, y1, rc.right, y2};
                    FillRect(hdc, &kr, black);
                }
            }
            DeleteObject(black);
        }
        // Rejilla horizontal de octavas (C)
        {
            HPEN grid = CreatePen(PS_SOLID, 1, pal().grid);
            HPEN oldPen = static_cast<HPEN>(SelectObject(hdc, grid));
            for (int p2 = g_pitchLo; p2 <= g_pitchHi; p2 += 12) {
                int y = pitchToY(p2, rc);
                MoveToEx(hdc, area.left, y, nullptr);
                LineTo(hdc, rc.right, y);
            }
            SelectObject(hdc, oldPen);
            DeleteObject(grid);
        }
        int64_t clipStart = rollStartTick();
        // Acordes: agrupar por inicio exacto, conector y nombre
        {
            std::map<int64_t, std::vector<const MidiNote*>> byStart;
            for (const auto& n : notes) byStart[n.startTick].push_back(&n);
            HFONT of = g_fontTiny ? static_cast<HFONT>(SelectObject(hdc, g_fontTiny)) : nullptr;
            for (const auto& kv : byStart) {
                if (kv.second.size() < 3) continue;
                std::vector<int> pitches;
                int topPitch = -1;
                for (const MidiNote* np : kv.second) {
                    pitches.push_back(np->pitch);
                    topPitch = std::max(topPitch, np->pitch);
                }
                std::string cname = chordNameFor(pitches);
                int gx = tickToX(clipStart + kv.first, rc);
                if (gx < area.left || gx > rc.right) continue;
                HPEN cp2 = CreatePen(PS_SOLID, 1, blendColor(noteBase, pal().bg, 0.35));
                HPEN ocp = static_cast<HPEN>(SelectObject(hdc, cp2));
                int yTop = pitchToY(topPitch + 1, rc);
                MoveToEx(hdc, gx + 2, yTop, nullptr);
                LineTo(hdc, gx + 2, pitchToY(g_pitchLo, rc));
                SelectObject(hdc, ocp);
                DeleteObject(cp2);
                if (!cname.empty()) {
                    SetBkMode(hdc, TRANSPARENT);
                    SetTextColor(hdc, pal().sel);
                    int ly = std::max(static_cast<int>(area.top) + 2, yTop - 13);
                    TextOutA(hdc, gx + 3, ly, cname.c_str(), static_cast<int>(cname.size()));
                    SetTextColor(hdc, pal().text);
                }
            }
            if (of) SelectObject(hdc, of);
        }
        // Notas (multi-seleccion con borde blanco)
        for (const auto& n : notes) {
            int x1 = tickToX(clipStart + n.startTick, rc);
            int x2 = tickToX(clipStart + n.startTick + n.lengthTicks, rc);
            int y1 = pitchToY(n.pitch + 1, rc);
            int y2 = pitchToY(n.pitch, rc);
            bool sel = rollNoteSelected(n.id);
            double vt = 0.25 + 0.55 * (static_cast<double>(n.velocity) / 127.0);
            COLORREF nf = sel ? pal().sel : blendColor(noteBase, RGB(255, 255, 255), vt * 0.45);
            RECT nr{x1 + 1, y1 + 1, std::max(x1 + 2, x2 - 1), std::max(y1 + 2, y2 - 1)};
            roundRectFill(hdc, nr, 3, nf, sel ? RGB(255, 255, 255) : blendColor(noteBase, RGB(0, 0, 0), 0.4), sel ? 2 : 1);
            if (sel && x2 - x1 > 18) {
                HBRUSH gb = CreateSolidBrush(RGB(255, 255, 255));
                HBRUSH ogb = static_cast<HBRUSH>(SelectObject(hdc, gb));
                Rectangle(hdc, x2 - 5, (y1 + y2) / 2 - 2, x2 - 2, (y1 + y2) / 2 + 2);
                SelectObject(hdc, ogb);
                DeleteObject(gb);
            }
        }
        // Marco de seleccion (marquee)
        if (g_marquee) {
            RECT mr{std::min(g_mqX0, g_mqX1), std::min(g_mqY0, g_mqY1),
                    std::max(g_mqX0, g_mqX1), std::max(g_mqY0, g_mqY1)};
            HBRUSH mb = CreateSolidBrush(blendColor(pal().accent, pal().bg, 0.55));
            FillRect(hdc, &mr, mb);
            DeleteObject(mb);
            HPEN mp = CreatePen(PS_SOLID, 1, pal().accent);
            HPEN omp = static_cast<HPEN>(SelectObject(hdc, mp));
            HBRUSH hollow = static_cast<HBRUSH>(GetStockObject(NULL_BRUSH));
            HBRUSH omb = static_cast<HBRUSH>(SelectObject(hdc, hollow));
            Rectangle(hdc, mr.left, mr.top, mr.right, mr.bottom);
            SelectObject(hdc, omb);
            SelectObject(hdc, omp);
            DeleteObject(mp);
        }
        // Carril de velocidad (multi-seleccion si aplica)
        {
            int laneTop = rc.bottom - kRollLaneH;
            RECT lane{rc.left, laneTop, rc.right, rc.bottom - 2};
            roundRectFill(hdc, lane, 4, pal().panel, pal().grid, 1);
            HFONT of = g_fontTiny ? static_cast<HFONT>(SelectObject(hdc, g_fontTiny)) : nullptr;
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, pal().text);
            const char* ll = "VELOCIDAD (clic/arrastra sobre una nota)";
            TextOutA(hdc, rc.left + 6, laneTop + 3, ll, static_cast<int>(std::strlen(ll)));
            SetTextColor(hdc, pal().text);
            if (of) SelectObject(hdc, of);
            int laneBot = rc.bottom - 6;
            int laneH = std::max(4, kRollLaneH - 18);
            for (const auto& n : notes) {
                int x1 = tickToX(clipStart + n.startTick, rc);
                int x2 = tickToX(clipStart + n.startTick + n.lengthTicks, rc);
                int cx = (x1 + x2) / 2;
                int bh = static_cast<int>(static_cast<double>(n.velocity) / 127.0 * laneH);
                bool sel = rollNoteSelected(n.id);
                COLORREF bc = sel ? pal().sel : blendColor(noteBase, RGB(255, 255, 255), 0.2);
                RECT br{cx - 2, laneBot - bh, cx + 2, laneBot};
                HBRUSH bb = CreateSolidBrush(bc);
                FillRect(hdc, &br, bb);
                DeleteObject(bb);
            }
        }
        // Playhead
        int px = tickToX(g_posTick, rc);
        if (px >= area.left && px <= rc.right) {
            HPEN ph = CreatePen(PS_SOLID, 2, pal().danger);
            HPEN op = static_cast<HPEN>(SelectObject(hdc, ph));
            MoveToEx(hdc, px, rc.top, nullptr);
            LineTo(hdc, px, area.bottom);
            SelectObject(hdc, op);
            DeleteObject(ph);
            HBRUSH pb = CreateSolidBrush(pal().danger);
            POINT tri[3] = {{px - 5, rc.top + kRollRulerH}, {px + 5, rc.top + kRollRulerH}, {px, rc.top + kRollRulerH + 7}};
            HBRUSH ob = static_cast<HBRUSH>(SelectObject(hdc, pb));
            Polygon(hdc, tri, 3);
            SelectObject(hdc, ob);
            DeleteObject(pb);
        }
        { if (dbuf.active) dbuf.blit(scrDc); } EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_MOUSEWHEEL) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int lines = static_cast<short>(HIWORD(wp)) / 120;
        if (wp & MK_CONTROL) {
            int64_t view = rollWinTicks();
            double f = lines > 0 ? 0.75 : 1.3333;
            view = static_cast<int64_t>(view * f);
            g_rollViewTicks = std::max<int64_t>(480, std::min(view, rollVisibleTicks() * 2));
        } else if (wp & MK_SHIFT) {
            int span = g_pitchHi - g_pitchLo + (lines > 0 ? -6 : 6);
            span = std::max(12, std::min(60, span));
            g_pitchHi = std::min(127, 60 + span / 2);
            g_pitchLo = std::max(0, g_pitchHi - span);
        } else {
            g_rollOff -= static_cast<int64_t>(lines) * 480;
        }
        rollClampView();
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }
    if (msg == WM_KEYDOWN) {
        if ((GetKeyState(VK_CONTROL) & 0x8000) && (wp == 'Z' || wp == 'Y')) {
            PostMessageA(GetParent(hwnd), WM_KEYDOWN, wp, lp);
            return 0;
        }
        if (wp == VK_DELETE) {
            std::set<int64_t> targets = g_selNotes;
            if (targets.empty() && g_selNote != 0) targets.insert(g_selNote);
            for (int64_t nid : targets) deleteNoteById(nid);
            g_selNote = 0;
            refreshClipsCache();
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (wp == 'D' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            auto arr = json::Value::array();
            std::set<int64_t> src = g_selNotes;
            if (src.empty() && g_selNote != 0) src.insert(g_selNote);
            for (int64_t nid : src) arr.push(json::Value::integer(nid));
            if (!arr.asArray().empty() && g_selClip != 0) {
                auto p = obj();
                p.set("trackId", json::Value::integer(g_selTrack));
                p.set("clipId", json::Value::integer(g_selClip));
                p.set("noteIds", arr);
                auto r = exec("midi.duplicate_notes", p);
                if (r.ok) {
                    g_selNotes.clear();
                    for (const auto& v : r.result.find("newIds")->asArray()) g_selNotes.insert(v.asInt());
                    setStatus("Notas duplicadas: " + std::to_string(r.result.find("newIds")->asArray().size()));
                } else setStatus(std::string("Error: ") + r.error.code);
                refreshClipsCache();
                InvalidateRect(hwnd, nullptr, TRUE);
            }
            return 0;
        }
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        SetFocus(hwnd);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        // Teclado: insertar nota de esa altura en el playhead
        if (mx < rc.left + kRollKeysW && my >= rc.top + kRollRulerH && my < rc.bottom - kRollLaneH) {
            int pitch = yToPitch(my, rc);
            if (g_selClip != 0 && g_rollTool != 2) {
                int64_t rel = std::max<int64_t>(0, g_posTick - rollStartTick());
                int64_t snap = kRollSnaps[g_rollSnapIdx];
                rel = (rel / snap) * snap;
                auto p = obj();
                p.set("trackId", json::Value::integer(g_selTrack));
                p.set("clipId", json::Value::integer(g_selClip));
                p.set("pitch", json::Value::integer(pitch));
                p.set("startTick", json::Value::integer(rel));
                p.set("lengthTicks", json::Value::integer(std::max<int64_t>(60, snap - 10)));
                p.set("velocity", json::Value::integer(100));
                auto r = exec("midi.add_note", p);
                setStatus(r.ok ? ("Nota " + noteName(pitch) + " insertada en el playhead (tick " + std::to_string(rel) + ")")
                               : std::string("Error: ") + r.error.code);
                refreshClipsCache();
            }
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        // Carril de velocidad
        if (my >= rc.bottom - kRollLaneH) {
            int64_t startClip = rollStartTick();
            int64_t bestId = 0;
            int bestDist = 1000000;
            for (const auto& n : currentNotes()) {
                int x1 = tickToX(startClip + n.startTick, rc);
                int x2 = tickToX(startClip + n.startTick + n.lengthTicks, rc);
                int cx = (x1 + x2) / 2;
                int d = std::abs(mx - cx);
                if (mx >= x1 - 4 && mx <= x2 + 4) d = 0;
                if (d < bestDist) { bestDist = d; bestId = n.id; }
            }
            if (bestId != 0 && bestDist <= 10) {
                if (!rollNoteSelected(bestId)) {
                    g_selNotes.clear();
                    g_selNotes.insert(bestId);
                }
                g_selNote = bestId;
                g_velNote = bestId;
                g_velDragging = true;
                SetCapture(hwnd);
                applyVelocityFromY(hwnd, my, rc);
            }
            return 0;
        }
        int pitch = 0;
        int64_t tickRel = 0;
        MidiNote* hit = hitNote(mx, my, rc, pitch, tickRel);
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (g_rollTool == 2) { // borrar
            if (hit) {
                deleteNoteById(hit->id);
                g_eraseDrag = true;
                SetCapture(hwnd);
                setStatus("Nota eliminada");
                refreshClipsCache();
                InvalidateRect(hwnd, nullptr, TRUE);
            }
            return 0;
        }
        if (hit) {
            // Borde derecho: redimensionar
            int64_t startClip = rollStartTick();
            int x2edge = tickToX(startClip + hit->startTick + hit->lengthTicks, rc);
            if (std::abs(mx - x2edge) <= 5 && !ctrl) {
                g_rollResizing = true;
                g_rollResizeId = hit->id;
                g_rollResizeOrigLen = hit->lengthTicks;
                g_rollResizeOrigStart = hit->startTick;
                g_rollResizePreviewLen = hit->lengthTicks;
                g_rollResizeMouseX = mx;
                g_selNote = hit->id;
                SetCapture(hwnd);
                return 0;
            }
            if (ctrl) {
                if (g_selNotes.count(hit->id)) g_selNotes.erase(hit->id);
                else g_selNotes.insert(hit->id);
                g_selNote = hit->id;
                InvalidateRect(hwnd, nullptr, TRUE);
                return 0;
            }
            if (!rollNoteSelected(hit->id)) {
                g_selNotes.clear();
                g_selNotes.insert(hit->id);
            }
            g_selNote = hit->id;
            g_dragging = true;
            g_dragNote = hit->id;
            g_dragStartTick = hit->startTick;
            g_dragStartPitch = hit->pitch;
            g_dragMouseX = mx;
            g_dragMouseY = my;
            g_rollDragSet.clear();
            for (const auto& n : currentNotes())
                if (rollNoteSelected(n.id)) g_rollDragSet.push_back({n.id, n.startTick, n.pitch});
            SetCapture(hwnd);
        } else if (g_rollTool == 0 && g_selClip != 0) { // dibujar
            RECT a = rollArea(rc);
            if (mx >= a.left) {
                int64_t snap = kRollSnaps[g_rollSnapIdx];
                int64_t tick = xToTick(mx, rc) - rollStartTick();
                tick = (tick / snap) * snap;
                int newPitch = yToPitch(my, rc);
                auto p = obj();
                p.set("trackId", json::Value::integer(g_selTrack));
                p.set("clipId", json::Value::integer(g_selClip));
                p.set("pitch", json::Value::integer(newPitch));
                p.set("startTick", json::Value::integer(std::max<int64_t>(0, tick)));
                p.set("lengthTicks", json::Value::integer(std::max<int64_t>(60, snap - 10)));
                p.set("velocity", json::Value::integer(100));
                auto r = exec("midi.add_note", p);
                setStatus(r.ok ? ("Nota " + noteName(newPitch) + " anadida") : std::string("Error: ") + r.error.code);
                refreshClipsCache();
                InvalidateRect(hwnd, nullptr, TRUE);
            }
        } else { // seleccionar: marquee
            g_marquee = true;
            g_mqX0 = g_mqX1 = mx;
            g_mqY0 = g_mqY1 = my;
            SetCapture(hwnd);
        }
        return 0;
    }
    if (msg == WM_MOUSEMOVE) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        if (g_velDragging) {
            applyVelocityFromY(hwnd, my, rc);
            return 0;
        }
        if (g_eraseDrag) {
            int pitch = 0;
            int64_t tickRel = 0;
            if (MidiNote* hit = hitNote(mx, my, rc, pitch, tickRel)) {
                deleteNoteById(hit->id);
                refreshClipsCache();
            }
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (g_marquee) {
            g_mqX1 = mx;
            g_mqY1 = my;
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (g_rollResizing) {
            int64_t view = rollWinTicks();
            RECT a = rollArea(rc);
            int64_t delta = static_cast<int64_t>(static_cast<double>(mx - g_rollResizeMouseX) /
                                                  std::max(1, static_cast<int>(a.right - a.left)) * static_cast<double>(view));
            int64_t snap = kRollSnaps[g_rollSnapIdx];
            int64_t nl = g_rollResizeOrigLen + delta;
            nl = (nl / snap) * snap;
            int64_t clipLen = rollVisibleTicks();
            g_rollResizePreviewLen = std::max<int64_t>(60, std::min(nl, clipLen - g_rollResizeOrigStart));
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (g_dragging) { InvalidateRect(hwnd, nullptr, TRUE); return 0; }
        return 0;
    }
    if (msg == WM_LBUTTONUP) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        if (g_velDragging) {
            g_velDragging = false;
            ReleaseCapture();
            refreshClipsCache();
            return 0;
        }
        if (g_eraseDrag) {
            g_eraseDrag = false;
            ReleaseCapture();
            return 0;
        }
        if (g_marquee) {
            g_marquee = false;
            ReleaseCapture();
            int x0 = std::min(g_mqX0, g_mqX1), x1 = std::max(g_mqX0, g_mqX1);
            int y0 = std::min(g_mqY0, g_mqY1), y1 = std::max(g_mqY0, g_mqY1);
            if (!(GetKeyState(VK_CONTROL) & 0x8000)) g_selNotes.clear();
            int64_t startClip = rollStartTick();
            for (const auto& n : currentNotes()) {
                int nx1 = tickToX(startClip + n.startTick, rc);
                int nx2 = tickToX(startClip + n.startTick + n.lengthTicks, rc);
                int ny1 = pitchToY(n.pitch + 1, rc);
                int ny2 = pitchToY(n.pitch, rc);
                if (nx2 >= x0 && nx1 <= x1 && ny2 >= y0 && ny1 <= y1) g_selNotes.insert(n.id);
            }
            setStatus("Notas seleccionadas: " + std::to_string(g_selNotes.size()));
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (g_rollResizing) {
            g_rollResizing = false;
            ReleaseCapture();
            if (g_rollResizePreviewLen != g_rollResizeOrigLen) {
                auto p = obj();
                p.set("trackId", json::Value::integer(g_selTrack));
                p.set("clipId", json::Value::integer(g_selClip));
                p.set("noteId", json::Value::integer(g_rollResizeId));
                p.set("lengthTicks", json::Value::integer(g_rollResizePreviewLen));
                auto r = exec("midi.update_note", p);
                setStatus(r.ok ? "Nota redimensionada" : std::string("Error: ") + r.error.code);
                refreshClipsCache();
            }
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (!g_dragging) return 0;
        g_dragging = false;
        ReleaseCapture();
        int64_t deltaTickRaw = xToTick(mx, rc) - xToTick(g_dragMouseX, rc);
        int deltaPitch = yToPitch(g_dragMouseY, rc) - yToPitch(my, rc);
        int64_t snap = kRollSnaps[g_rollSnapIdx];
        int moved = 0;
        for (const auto& ref : g_rollDragSet) {
            int64_t ns = std::max<int64_t>(0, g_dragStartTick + deltaTickRaw + (ref.start - g_dragStartTick));
            ns = (ns / snap) * snap;
            int np = std::max(0, std::min(127, ref.pitch + deltaPitch));
            auto p = obj();
            p.set("trackId", json::Value::integer(g_selTrack));
            p.set("clipId", json::Value::integer(g_selClip));
            p.set("noteId", json::Value::integer(ref.id));
            p.set("pitch", json::Value::integer(np));
            p.set("startTick", json::Value::integer(ns));
            if (exec("midi.update_note", p).ok) ++moved;
        }
        if (moved > 0) setStatus(moved == 1 ? "Nota movida" : ("Notas movidas: " + std::to_string(moved)));
        refreshClipsCache();
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }
    if (msg == WM_RBUTTONDOWN) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        int pitch = 0;
        int64_t tickRel = 0;
        if (MidiNote* hit = hitNote(mx, my, rc, pitch, tickRel)) {
            deleteNoteById(hit->id);
            setStatus("Nota eliminada");
            refreshClipsCache();
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

// ---------------- Arrangement (Playlist) ----------------
static const int kArrHeaderW = 190;
static const int kArrRulerH = 24;
static const int kArrScrollH = 14;
static int g_arrRowH = 42;
static int64_t g_arrViewTicks = 0; // 0 = ajustar a todo el proyecto
static int64_t g_arrStartTick = 0;
static int g_arrScrollRow = 0;
static const int64_t kArrSnaps[4] = {240, 480, 960, 1920};
static const char* kArrSnapNames[4] = {"Snap 1/16", "Snap 1/8", "Snap 1/4", "Snap 1/2"};
static int g_arrSnapIdx = 2;
// Multi-seleccion de clips (trackId, clipId), armado de grabacion (estado GUI) y marcadores.
static std::set<std::pair<int64_t, int64_t>> g_selClips;
static int64_t g_armedTrack = 0;
static int64_t g_recTrackId = 0;
static std::vector<json::Value> g_markersCache;
static std::map<int64_t, int> g_clipColorOverride; // clipId -> indice de paleta (vista GUI)
static const COLORREF kClipPalette[12] = {
    RGB(255, 122, 26), RGB(0, 180, 180), RGB(150, 100, 220), RGB(90, 200, 110),
    RGB(80, 140, 255), RGB(235, 110, 160), RGB(240, 200, 70), RGB(100, 220, 200),
    RGB(255, 90, 90), RGB(170, 220, 80), RGB(120, 200, 255), RGB(210, 160, 255),
};
static std::string clipColorPrefsPath() {
    char buf[MAX_PATH] = {};
    const char* env = std::getenv("DAWAI_GUI_PREFS");
    if (env && *env) return env;
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buf))) {
        std::string dir = std::string(buf) + "\\DAWAI";
        CreateDirectoryA(dir.c_str(), nullptr);
        return dir + "\\gui-prefs.json";
    }
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    return (fs::path(buf).parent_path() / "gui-prefs.json").string();
}
static void saveClipColors() {
    json::Value root = json::Value::object();
    json::Value cols = json::Value::object();
    for (const auto& kv : g_clipColorOverride)
        cols.set(std::to_string(kv.first), json::Value::integer(kv.second));
    root.set("clipColors", std::move(cols));
    json::Value favs = json::Value::array();
    for (const auto& f : g_brFavorites) favs.push(f);
    root.set("browserFavorites", std::move(favs));
    json::Value recs = json::Value::array();
    for (const auto& f : g_brRecents) recs.push(f);
    root.set("browserRecents", std::move(recs));
    std::ofstream out(clipColorPrefsPath(), std::ios::binary | std::ios::trunc);
    if (out) out << json::stringify(root);
}
static void loadClipColors() {
    std::ifstream in(clipColorPrefsPath(), std::ios::binary);
    if (!in) return;
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto parsed = json::parse(content);
    if (!parsed.value || !parsed.value->find("clipColors")) return;
    for (const auto& kv : parsed.value->find("clipColors")->asObject()) {
        try {
            int64_t id = std::stoll(kv.first);
            int idx = static_cast<int>(kv.second.asInt());
            if (idx >= 0 && idx < 12) g_clipColorOverride[id] = idx;
        } catch (...) {
        }
    }
    if (parsed.value->find("browserFavorites") && parsed.value->find("browserFavorites")->isArray())
        for (const auto& v : parsed.value->find("browserFavorites")->asArray()) g_brFavorites.push_back(v);
    if (parsed.value->find("browserRecents") && parsed.value->find("browserRecents")->isArray())
        for (const auto& v : parsed.value->find("browserRecents")->asArray()) g_brRecents.push_back(v);
}
static void refreshMarkers() {
    g_markersCache.clear();
    auto r = exec("marker.list", obj());
    if (r.ok)
        for (const auto& m : r.result.asArray()) g_markersCache.push_back(m);
}
enum ArrDragMode { ADM_NONE, ADM_CLIP, ADM_RESIZE, ADM_GAIN, ADM_PAN, ADM_HSCROLL, ADM_VSCROLL };
static int g_arrDragMode = ADM_NONE;
struct ArrClipRef {
    int64_t trackId = 0, clipId = 0, start = 0, len = 0;
    bool audio = false;
};
static std::vector<ArrClipRef> g_arrDragSet;
static int g_arrDragX = 0;
static int64_t g_arrResizePreviewLen = 0;
static int64_t g_gainDragTrack = 0;
static double g_lastGainApplied = 1e9;
static int64_t g_panDragTrack = 0;
static double g_lastPanApplied = 1e9;
static int64_t arrMaxTick() {
    int64_t m = 3840;
    for (const auto& c : g_clips) m = std::max(m, c.start + c.len);
    for (const auto& mk : g_markersCache) m = std::max(m, mk.find("tick")->asInt());
    return m;
}
static int64_t arrFitTicks() {
    int64_t b = std::max<int64_t>(1, barTicks());
    int64_t m = arrMaxTick();
    return ((m + b - 1) / b) * b;
}
static int64_t arrViewTicks() { return g_arrViewTicks > 0 ? g_arrViewTicks : arrFitTicks(); }
static int arrMaxScrollRow(const RECT& rc) {
    int visible = std::max(1, (static_cast<int>(rc.bottom) - kArrRulerH - kArrScrollH) / g_arrRowH);
    return std::max(0, static_cast<int>(g_tracks.size()) - visible);
}
static void arrClampScroll(const RECT& rc) {
    int64_t fit = arrFitTicks();
    int64_t view = arrViewTicks();
    if (view >= fit) g_arrStartTick = 0;
    g_arrStartTick = std::max<int64_t>(0, std::min(g_arrStartTick, std::max<int64_t>(0, fit - view)));
    g_arrScrollRow = std::max(0, std::min(g_arrScrollRow, arrMaxScrollRow(rc)));
}
static int arrTickToX(int64_t t, const RECT& rc) {
    int64_t view = arrViewTicks();
    double f = view > 0 ? static_cast<double>(t - g_arrStartTick) / static_cast<double>(view) : 0;
    return static_cast<int>(kArrHeaderW + f * std::max(1, static_cast<int>(rc.right) - kArrHeaderW - 4));
}
static int64_t arrXToTick(int x, const RECT& rc) {
    int64_t view = arrViewTicks();
    double f = static_cast<double>(x - kArrHeaderW) / std::max(1, static_cast<int>(rc.right) - kArrHeaderW - 4);
    return g_arrStartTick + static_cast<int64_t>(f * static_cast<double>(view));
}
static const ClipInfo* arrClipAt(int64_t trackId, int64_t clipId) {
    for (const auto& c : g_clips)
        if (c.trackId == trackId && c.id == clipId) return &c;
    return nullptr;
}
static bool arrClipSelected(int64_t trackId, int64_t clipId) {
    if (g_selClips.count({trackId, clipId})) return true;
    return trackId == g_selTrack && clipId == g_selClip;
}
static COLORREF arrClipColor(const ClipInfo& c, size_t trackIdx) {
    auto it = g_clipColorOverride.find(c.id);
    if (it != g_clipColorOverride.end()) return kClipPalette[it->second];
    return trackColor(trackIdx);
}
static void applyGainDrag(int mx) {
    if (g_arrDragMode != ADM_GAIN || g_gainDragTrack == 0) return;
    double frac = std::max(0.0, std::min(1.0, static_cast<double>(mx - 16) / 102.0));
    double db = -60.0 + frac * 66.0;
    if (std::fabs(db - g_lastGainApplied) < 0.2) return;
    g_lastGainApplied = db;
    auto p = obj();
    p.set("trackId", json::Value::integer(g_gainDragTrack));
    p.set("gainDb", json::Value::number(db));
    exec("mixer.set_gain_db", p);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "Volumen: %.1f dB", db);
    setStatus(buf);
}
static void applyPanDrag(int mx) {
    if (g_arrDragMode != ADM_PAN || g_panDragTrack == 0) return;
    double v = static_cast<double>(mx - 126) / 32.0 * 2.0 - 1.0;
    v = std::max(-1.0, std::min(1.0, v));
    if (std::fabs(v - g_lastPanApplied) < 0.02) return;
    g_lastPanApplied = v;
    auto p = obj();
    p.set("trackId", json::Value::integer(g_panDragTrack));
    p.set("pan", json::Value::number(v));
    exec("mixer.set_pan", p);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "Pan: %+.2f", v);
    setStatus(buf);
}
static LRESULT CALLBACK arrWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    const int rowH = g_arrRowH;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC scrDc = BeginPaint(hwnd, &ps);
        RECT rcSafe; GetClientRect(hwnd, &rcSafe);
        DoubleBuffer dbuf;
        dbuf.begin(scrDc, rcSafe);
        HDC hdc = dbuf.mem;
        RECT rc;
        GetClientRect(hwnd, &rc);
        arrClampScroll(rc);
        int64_t view = arrViewTicks();
        int64_t fit = arrFitTicks();
        HBRUSH bg = CreateSolidBrush(pal().bg);
        FillRect(hdc, &rc, bg);
        DeleteObject(bg);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, pal().text);
        int laneBottom = static_cast<int>(rc.bottom) - kArrScrollH;
        // Regla: esquina + compases numerados + subdivisiones + marcadores
        {
            RECT corner{0, 0, kArrHeaderW, kArrRulerH};
            HBRUSH cb = CreateSolidBrush(blendColor(pal().panel, RGB(0, 0, 0), 0.25));
            FillRect(hdc, &corner, cb);
            DeleteObject(cb);
            RECT rr{kArrHeaderW, 0, rc.right, kArrRulerH};
            HBRUSH rb = CreateSolidBrush(pal().panel);
            FillRect(hdc, &rr, rb);
            DeleteObject(rb);
            HFONT of = g_fontTiny ? static_cast<HFONT>(SelectObject(hdc, g_fontTiny)) : nullptr;
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, pal().text);
            int64_t bT = std::max<int64_t>(1, barTicks());
            int64_t beatT = std::max<int64_t>(1, beatTicks());
            int64_t eighthT = std::max<int64_t>(1, beatT / 2);
            // Subdivisiones tenues (corcheas) si hay espacio
            int beatPx = arrTickToX(g_arrStartTick + beatT, rc) - arrTickToX(g_arrStartTick, rc);
            if (beatPx > 48) {
                HPEN ep = CreatePen(PS_SOLID, 1, blendColor(pal().grid, pal().bg, 0.72));
                HPEN oe = static_cast<HPEN>(SelectObject(hdc, ep));
                for (int64_t t = (g_arrStartTick / eighthT) * eighthT; t <= g_arrStartTick + view; t += eighthT) {
                    int x = arrTickToX(t, rc);
                    if (x < kArrHeaderW || x > rc.right) continue;
                    MoveToEx(hdc, x, kArrRulerH, nullptr);
                    LineTo(hdc, x, laneBottom);
                }
                SelectObject(hdc, oe);
                DeleteObject(ep);
            }
            // Beats
            {
                HPEN bp2 = CreatePen(PS_SOLID, 1, blendColor(pal().grid, pal().bg, 0.45));
                HPEN ob2 = static_cast<HPEN>(SelectObject(hdc, bp2));
                for (int64_t t = (g_arrStartTick / beatT) * beatT; t <= g_arrStartTick + view; t += beatT) {
                    int x = arrTickToX(t, rc);
                    if (x < kArrHeaderW || x > rc.right) continue;
                    MoveToEx(hdc, x, kArrRulerH, nullptr);
                    LineTo(hdc, x, laneBottom);
                    MoveToEx(hdc, x, kArrRulerH - 5, nullptr);
                    LineTo(hdc, x, kArrRulerH);
                }
                SelectObject(hdc, ob2);
                DeleteObject(bp2);
            }
            // Compases (lineas fuertes + numeros)
            {
                HPEN gp = CreatePen(PS_SOLID, 1, pal().grid);
                HPEN og = static_cast<HPEN>(SelectObject(hdc, gp));
                for (int64_t t = (g_arrStartTick / bT) * bT; t <= g_arrStartTick + view; t += bT) {
                    int x = arrTickToX(t, rc);
                    if (x < kArrHeaderW || x > rc.right) continue;
                    char nb[16];
                    std::snprintf(nb, sizeof(nb), "%lld", static_cast<long long>(t / bT + 1));
                    TextOutA(hdc, x + 3, 2, nb, static_cast<int>(std::strlen(nb)));
                    MoveToEx(hdc, x, kArrRulerH, nullptr);
                    LineTo(hdc, x, laneBottom);
                }
                SelectObject(hdc, og);
                DeleteObject(gp);
            }
            // Marcadores (banderas en la regla)
            for (const auto& mk : g_markersCache) {
                int64_t mt = mk.find("tick")->asInt();
                int x = arrTickToX(mt, rc);
                if (x < kArrHeaderW || x > rc.right) continue;
                HBRUSH mb = CreateSolidBrush(pal().sel);
                POINT flag[3] = {{x, 2}, {x, 12}, {x + 9, 6}};
                HBRUSH omb = static_cast<HBRUSH>(SelectObject(hdc, mb));
                Polygon(hdc, flag, 3);
                SelectObject(hdc, omb);
                DeleteObject(mb);
                HPEN mp = CreatePen(PS_SOLID, 1, blendColor(pal().sel, pal().bg, 0.4));
                HPEN omp = static_cast<HPEN>(SelectObject(hdc, mp));
                MoveToEx(hdc, x, 12, nullptr);
                LineTo(hdc, x, laneBottom);
                SelectObject(hdc, omp);
                DeleteObject(mp);
                std::string mn = mk.find("name") ? mk.find("name")->asString() : "";
                if (!mn.empty() && x + 12 + static_cast<int>(mn.size()) * 6 < rc.right)
                    TextOutA(hdc, x + 11, 13, mn.c_str(), static_cast<int>(mn.size()));
            }
            char zb[64];
            std::snprintf(zb, sizeof(zb), "%lld compases", static_cast<long long>(view / bT));
            SIZE sz{};
            GetTextExtentPoint32A(hdc, zb, static_cast<int>(std::strlen(zb)), &sz);
            TextOutA(hdc, static_cast<int>(rc.right) - sz.cx - 18, 3, zb, static_cast<int>(std::strlen(zb)));
            if (of) SelectObject(hdc, of);
            SetTextColor(hdc, pal().text);
        }
        // Fondos de lane por fila
        for (size_t i = 0; i < g_tracks.size(); ++i) {
            int y0 = kArrRulerH + (static_cast<int>(i) - g_arrScrollRow) * rowH;
            if (y0 + rowH < kArrRulerH) continue;
            if (y0 > laneBottom) break;
            bool selTrack = g_tracks[i].id == g_selTrack;
            RECT hr{kArrHeaderW, y0, rc.right, y0 + rowH - 1};
            HBRUSH lane = CreateSolidBrush(selTrack ? pal().panel : (i % 2 == 0 ? pal().bg : blendColor(pal().bg, pal().panel, 0.35)));
            FillRect(hdc, &hr, lane);
            DeleteObject(lane);
        }
        HFONT oldF = g_fontBold ? static_cast<HFONT>(SelectObject(hdc, g_fontBold)) : nullptr;
        // Cabeceras (sobre la rejilla) + clips
        for (size_t i = 0; i < g_tracks.size(); ++i) {
            int y0 = kArrRulerH + (static_cast<int>(i) - g_arrScrollRow) * rowH;
            if (y0 + rowH < kArrRulerH) continue;
            if (y0 > laneBottom) break;
            COLORREF tc = trackColor(i);
            bool selTrack = g_tracks[i].id == g_selTrack;
            RECT hd{2, y0 + 2, kArrHeaderW - 4, y0 + rowH - 3};
            roundRectFill(hdc, hd, 6, selTrack ? blendColor(pal().panel, tc, 0.38) : pal().panel, selTrack ? tc : pal().grid, selTrack ? 2 : 1);
            RECT stripe{6, y0 + 6, 13, y0 + rowH - 8};
            roundRectFill(hdc, stripe, 3, tc, tc, 1);
            SetTextColor(hdc, pal().text);
            {
                std::string nm = g_tracks[i].name.substr(0, 14);
                TextOutA(hdc, 18, y0 + 3, nm.c_str(), static_cast<int>(nm.size()));
            }
            if (g_fontTiny) {
                HFONT ot = static_cast<HFONT>(SelectObject(hdc, g_fontTiny));
                TextOutA(hdc, 18, y0 + 17, g_tracks[i].kind.c_str(), static_cast<int>(g_tracks[i].kind.size()));
                SelectObject(hdc, ot);
            }
            // M / S / R (armado de grabacion)
            const char* btnLabels[3] = {"M", "S", "R"};
            for (int k = 0; k < 3; ++k) {
                bool on = (k == 0 && g_tracks[i].mute) || (k == 1 && g_tracks[i].solo) ||
                          (k == 2 && g_tracks[i].id == g_armedTrack);
                RECT br{kArrHeaderW - 84 + k * 26, y0 + 4, kArrHeaderW - 62 + k * 26, y0 + 24};
                COLORREF fill = on ? (k == 0 ? pal().danger : (k == 1 ? pal().sel : RGB(220, 60, 60)))
                                   : blendColor(pal().panel, RGB(0, 0, 0), 0.3);
                roundRectFill(hdc, br, 4, fill, pal().grid, 1);
                SetTextColor(hdc, on ? RGB(245, 245, 250) : pal().text);
                TextOutA(hdc, br.left + 7, br.top + 4, btnLabels[k], 1);
                SetTextColor(hdc, pal().text);
            }
            // Fila de control: ganancia (slider) + pan + LED de actividad
            {
                int by = y0 + rowH - 15;
                double gfrac = std::max(0.0, std::min(1.0, (g_tracks[i].gainDb + 60.0) / 66.0));
                RECT gtrack{16, by + 2, 118, by + 8};
                roundRectFill(hdc, gtrack, 3, blendColor(pal().panel, RGB(0, 0, 0), 0.4), pal().grid, 1);
                int gx2 = 16 + static_cast<int>(gfrac * 102.0);
                HPEN gp2 = CreatePen(PS_SOLID, 2, tc);
                HPEN og2 = static_cast<HPEN>(SelectObject(hdc, gp2));
                MoveToEx(hdc, 18, by + 5, nullptr);
                LineTo(hdc, gx2, by + 5);
                SelectObject(hdc, og2);
                DeleteObject(gp2);
                HBRUSH hb = CreateSolidBrush(RGB(235, 238, 245));
                HBRUSH ohb = static_cast<HBRUSH>(SelectObject(hdc, hb));
                Rectangle(hdc, gx2 - 1, by, gx2 + 2, by + 10);
                SelectObject(hdc, ohb);
                DeleteObject(hb);
                // Pan
                HPEN pp2 = CreatePen(PS_SOLID, 2, pal().grid);
                HPEN op2 = static_cast<HPEN>(SelectObject(hdc, pp2));
                MoveToEx(hdc, 126, by + 5, nullptr);
                LineTo(hdc, 158, by + 5);
                SelectObject(hdc, op2);
                DeleteObject(pp2);
                int pcx = 126 + static_cast<int>((std::max(-1.0, std::min(1.0, g_tracks[i].pan)) + 1.0) / 2.0 * 32.0);
                HBRUSH pb2 = CreateSolidBrush(tc);
                HBRUSH opb = static_cast<HBRUSH>(SelectObject(hdc, pb2));
                Ellipse(hdc, pcx - 4, by + 1, pcx + 4, by + 9);
                SelectObject(hdc, opb);
                DeleteObject(pb2);
                // LED de actividad (pico real de la pista)
                float peak = (i < g_meterPeaks.size()) ? g_meterPeaks[i] : 0.0f;
                COLORREF ledCol = peak > 0.015f ? RGB(70, 220, 110) : blendColor(pal().panel, RGB(0, 0, 0), 0.35);
                HBRUSH lb = CreateSolidBrush(ledCol);
                HBRUSH olb = static_cast<HBRUSH>(SelectObject(hdc, lb));
                Ellipse(hdc, 166, by + 1, 178, by + 10);
                SelectObject(hdc, olb);
                DeleteObject(lb);
            }
            for (const auto& c : g_clips) {
                if (c.trackId != g_tracks[i].id) continue;
                int x1 = arrTickToX(c.start, rc), x2 = arrTickToX(c.start + c.len, rc);
                if (x2 < kArrHeaderW || x1 > rc.right) continue;
                bool sel = arrClipSelected(c.trackId, c.id);
                COLORREF fc = arrClipColor(c, i);
                COLORREF fill = blendColor(fc, RGB(255, 255, 255), c.audio ? 0.02 : 0.15);
                RECT cr{x1 + 1, y0 + 3, std::max(x1 + 2, x2 - 1), y0 + rowH - 5};
                roundRectFill(hdc, cr, 5, fill, sel ? RGB(255, 255, 255) : blendColor(fc, RGB(0, 0, 0), 0.45), sel ? 2 : 1);
                RECT hl{cr.left + 2, cr.top + 2, cr.right - 2, cr.top + (cr.bottom - cr.top) * 2 / 5};
                if (hl.right > hl.left && hl.bottom > hl.top)
                    roundRectFill(hdc, hl, 4, blendColor(fill, RGB(255, 255, 255), 0.22), fill, 1);
                RECT sh{cr.left + 2, cr.bottom - (cr.bottom - cr.top) * 3 / 10, cr.right - 2, cr.bottom - 2};
                if (sh.right > sh.left && sh.bottom > sh.top)
                    roundRectFill(hdc, sh, 4, blendColor(fill, RGB(0, 0, 0), 0.16), fill, 1);
                int prevTop = cr.top + 16, prevBot = cr.bottom - 3;
                if (!c.audio && !c.miniNotes.empty() && prevBot > prevTop) {
                    int pMin = 127, pMax = 0;
                    for (const auto& mn : c.miniNotes) {
                        pMin = std::min(pMin, mn.pitch);
                        pMax = std::max(pMax, mn.pitch);
                    }
                    int range = std::max(1, pMax - pMin);
                    COLORREF nc = blendColor(fc, RGB(0, 0, 0), 0.5);
                    HBRUSH nb2 = CreateSolidBrush(nc);
                    for (const auto& mn : c.miniNotes) {
                        int nx1 = arrTickToX(c.start + mn.start, rc);
                        int nx2 = arrTickToX(c.start + mn.start + mn.len, rc);
                        if (nx2 < cr.left || nx1 > cr.right) continue;
                        int ny = prevTop + (pMax - mn.pitch) * (prevBot - prevTop) / range;
                        int il2 = std::max<int>(static_cast<int>(cr.left), nx1);
                        int ir2 = std::min<int>(static_cast<int>(cr.right) - 1, std::max(nx1 + 3, nx2));
                        RECT nr{il2, ny, ir2, std::min(prevBot, ny + 4)};
                        if (nr.right > nr.left) FillRect(hdc, &nr, nb2);
                    }
                    DeleteObject(nb2);
                } else if (c.audio && !c.peaks.empty() && prevBot > prevTop) {
                    int midY = (prevTop + prevBot) / 2;
                    COLORREF wc = blendColor(fc, RGB(0, 0, 0), 0.42);
                    int n = static_cast<int>(c.peaks.size());
                    std::vector<POINT> poly;
                    poly.reserve(static_cast<size_t>(2 * n + 2));
                    for (int bi = 0; bi < n; ++bi) {
                        int bx = cr.left + 2 + bi * std::max(1, static_cast<int>(cr.right - cr.left - 4)) / n;
                        int half = static_cast<int>(c.peaks[static_cast<size_t>(bi)] * (prevBot - prevTop) / 2.0);
                        poly.push_back({bx, midY - half});
                    }
                    for (int bi = n - 1; bi >= 0; --bi) {
                        int bx = cr.left + 2 + bi * std::max(1, static_cast<int>(cr.right - cr.left - 4)) / n;
                        int half = static_cast<int>(c.peaks[static_cast<size_t>(bi)] * (prevBot - prevTop) / 2.0);
                        poly.push_back({bx, midY + half});
                    }
                    if (poly.size() >= 3) {
                        HBRUSH wb = CreateSolidBrush(wc);
                        HBRUSH owb = static_cast<HBRUSH>(SelectObject(hdc, wb));
                        Polygon(hdc, poly.data(), static_cast<int>(poly.size()));
                        SelectObject(hdc, owb);
                        DeleteObject(wb);
                    }
                    HPEN cl2 = CreatePen(PS_SOLID, 1, blendColor(fc, RGB(255, 255, 255), 0.3));
                    HPEN ocl = static_cast<HPEN>(SelectObject(hdc, cl2));
                    MoveToEx(hdc, cr.left + 2, midY, nullptr);
                    LineTo(hdc, cr.right - 2, midY);
                    SelectObject(hdc, ocl);
                    DeleteObject(cl2);
                }
                if (x2 - x1 > 56) {
                    SetTextColor(hdc, RGB(18, 16, 14));
                    TextOutA(hdc, x1 + 6, y0 + 9, c.name.c_str(), static_cast<int>(c.name.size()));
                    double secs = static_cast<double>(c.len) / 960.0 * (60.0 / std::max(1.0, g_tempoBpm));
                    char db2[24];
                    std::snprintf(db2, sizeof(db2), " %.1fs", secs);
                    int nameW = static_cast<int>(c.name.size()) * 7;
                    if (x2 - x1 > 56 + nameW + 44 && g_fontTiny) {
                        HFONT ot = static_cast<HFONT>(SelectObject(hdc, g_fontTiny));
                        TextOutA(hdc, x1 + 8 + nameW, y0 + 11, db2, static_cast<int>(std::strlen(db2)));
                        SelectObject(hdc, ot);
                    }
                    SetTextColor(hdc, pal().text);
                }
                // Grip de redimensionado en clips seleccionados
                if (sel && x2 - x1 > 24) {
                    COLORREF gc2 = RGB(255, 255, 255);
                    for (int d2 = 0; d2 < 3; ++d2) {
                        int gy = cr.top + 6 + d2 * 6;
                        if (gy > cr.bottom - 4) break;
                        HBRUSH gb = CreateSolidBrush(gc2);
                        RECT gr{x2 - 6, gy, x2 - 3, gy + 3};
                        FillRect(hdc, &gr, gb);
                        DeleteObject(gb);
                    }
                }
            }
        }
        if (oldF) SelectObject(hdc, oldF);
        // Playhead
        int px = arrTickToX(g_posTick, rc);
        if (px >= kArrHeaderW && px <= rc.right) {
            HPEN ph = CreatePen(PS_SOLID, 2, pal().danger);
            HPEN op = static_cast<HPEN>(SelectObject(hdc, ph));
            MoveToEx(hdc, px, kArrRulerH, nullptr);
            LineTo(hdc, px, laneBottom);
            SelectObject(hdc, op);
            DeleteObject(ph);
            HBRUSH pb = CreateSolidBrush(pal().danger);
            POINT tri[3] = {{px - 5, 0}, {px + 5, 0}, {px, 7}};
            HBRUSH ob = static_cast<HBRUSH>(SelectObject(hdc, pb));
            Polygon(hdc, tri, 3);
            SelectObject(hdc, ob);
            DeleteObject(pb);
        }
        // Linea de preview de resize
        if (g_arrDragMode == ADM_RESIZE && g_arrDragSet.size() == 1) {
            int rx = arrTickToX(g_arrDragSet[0].start + g_arrResizePreviewLen, rc);
            HPEN rp = CreatePen(PS_SOLID, 2, pal().accent);
            HPEN orp = static_cast<HPEN>(SelectObject(hdc, rp));
            MoveToEx(hdc, rx, kArrRulerH, nullptr);
            LineTo(hdc, rx, laneBottom);
            SelectObject(hdc, orp);
            DeleteObject(rp);
        }
        // Barra horizontal
        {
            int sbY = static_cast<int>(rc.bottom) - kArrScrollH + 2;
            int sbX0 = kArrHeaderW, sbX1 = static_cast<int>(rc.right) - 14;
            RECT track{sbX0, sbY, sbX1, static_cast<int>(rc.bottom) - 2};
            roundRectFill(hdc, track, 5, pal().panel, pal().grid, 1);
            if (fit > view) {
                int tw = std::max(24, static_cast<int>(static_cast<double>(sbX1 - sbX0) * view / fit));
                int tx = sbX0 + static_cast<int>(static_cast<double>(sbX1 - sbX0) * g_arrStartTick / fit);
                RECT th{tx, sbY + 1, std::min(sbX1, tx + tw), static_cast<int>(rc.bottom) - 3};
                roundRectFill(hdc, th, 5, pal().accent, pal().accent, 1);
            }
        }
        // Barra vertical
        {
            int sbX = static_cast<int>(rc.right) - 12;
            RECT track{sbX, kArrRulerH, static_cast<int>(rc.right) - 2, laneBottom};
            roundRectFill(hdc, track, 5, pal().panel, pal().grid, 1);
            int total = static_cast<int>(g_tracks.size());
            int visible = std::max(1, (laneBottom - kArrRulerH) / rowH);
            if (total > visible) {
                int th2 = std::max(20, (laneBottom - kArrRulerH) * visible / total);
                int ty = kArrRulerH + (laneBottom - kArrRulerH - th2) * g_arrScrollRow / std::max(1, total - visible);
                RECT th{sbX + 1, ty, static_cast<int>(rc.right) - 3, ty + th2};
                roundRectFill(hdc, th, 5, pal().accent, pal().accent, 1);
            }
        }
        { if (dbuf.active) dbuf.blit(scrDc); } EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_SETCURSOR) {
        if (g_arrDragMode == ADM_RESIZE) { SetCursor(LoadCursorA(nullptr, IDC_SIZEWE)); return TRUE; }
        RECT rc;
        GetClientRect(hwnd, &rc);
        POINT pt;
        GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);
        for (const auto& c : g_clips) {
            if (!arrClipSelected(c.trackId, c.id)) continue;
            int x2 = arrTickToX(c.start + c.len, rc);
            if (std::abs(pt.x - x2) <= 7 && pt.y >= kArrRulerH && pt.y < rc.bottom - kArrScrollH) {
                SetCursor(LoadCursorA(nullptr, IDC_SIZEWE));
                return TRUE;
            }
        }
        return DefWindowProcA(hwnd, msg, wp, lp);
    }
    if (msg == WM_KEYDOWN) {
        SetFocus(hwnd);
        if (wp == VK_DELETE && !g_selClips.empty()) {
            int deleted = 0;
            for (const auto& pr : std::vector<std::pair<int64_t, int64_t>>(g_selClips.begin(), g_selClips.end())) {
                const ClipInfo* ci = arrClipAt(pr.first, pr.second);
                if (!ci) continue;
                auto p = obj();
                p.set("trackId", json::Value::integer(pr.first));
                p.set("clipId", json::Value::integer(pr.second));
                p.set("kind", json::Value::str(ci->audio ? "audio" : "midi"));
                if (exec("clip.delete", p).ok) ++deleted;
            }
            g_selClips.clear();
            g_selClip = 0;
            refreshClipsCache();
            setStatus("Clips eliminados: " + std::to_string(deleted));
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (wp == 'D' && (GetKeyState(VK_CONTROL) & 0x8000) && !g_selClips.empty()) {
            std::set<std::pair<int64_t, int64_t>> fresh;
            int made = 0;
            for (const auto& pr : std::vector<std::pair<int64_t, int64_t>>(g_selClips.begin(), g_selClips.end())) {
                const ClipInfo* ci = arrClipAt(pr.first, pr.second);
                if (!ci) continue;
                auto p = obj();
                p.set("trackId", json::Value::integer(pr.first));
                p.set("clipId", json::Value::integer(pr.second));
                p.set("kind", json::Value::str(ci->audio ? "audio" : "midi"));
                p.set("newStartTick", json::Value::integer(ci->start + ci->len));
                auto r = exec("clip.duplicate", p);
                if (r.ok) {
                    fresh.insert({pr.first, r.result.find("id")->asInt()});
                    ++made;
                }
            }
            g_selClips = fresh;
            refreshClipsCache();
            setStatus("Clips duplicados: " + std::to_string(made));
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        return 0;
    }
    if (msg == WM_MOUSEWHEEL) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        arrClampScroll(rc);
        int lines = static_cast<short>(HIWORD(wp)) / 120;
        if (wp & MK_CONTROL) {
            int64_t fit = arrFitTicks();
            int64_t view = arrViewTicks();
            double f = lines > 0 ? 0.75 : 1.3333;
            view = static_cast<int64_t>(view * f);
            int64_t minView = std::max<int64_t>(240, barTicks() / 4);
            view = std::max(minView, std::min(view, fit * 2));
            g_arrViewTicks = view;
            arrClampScroll(rc);
        } else if (wp & MK_SHIFT) {
            g_arrRowH = std::max(40, std::min(88, g_arrRowH + lines * 8));
            arrClampScroll(rc);
        } else {
            g_arrScrollRow -= lines * 3;
            arrClampScroll(rc);
        }
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        SetFocus(hwnd);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        if (my >= static_cast<int>(rc.bottom) - kArrScrollH && mx >= kArrHeaderW) {
            int64_t fit = arrFitTicks();
            if (fit > arrViewTicks()) {
                int sbX0 = kArrHeaderW, sbX1 = static_cast<int>(rc.right) - 14;
                double f = static_cast<double>(mx - sbX0) / std::max(1, sbX1 - sbX0);
                g_arrViewTicks = arrViewTicks();
                g_arrStartTick = static_cast<int64_t>(f * static_cast<double>(fit - g_arrViewTicks));
                arrClampScroll(rc);
                g_arrDragMode = ADM_HSCROLL;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, TRUE);
            }
            return 0;
        }
        if (mx >= static_cast<int>(rc.right) - 12 && my >= kArrRulerH && my < static_cast<int>(rc.bottom) - kArrScrollH) {
            int total = static_cast<int>(g_tracks.size());
            int visible = std::max(1, (static_cast<int>(rc.bottom) - kArrScrollH - kArrRulerH) / rowH);
            if (total > visible) {
                double f = static_cast<double>(my - kArrRulerH) / std::max(1, static_cast<int>(rc.bottom) - kArrScrollH - kArrRulerH);
                g_arrScrollRow = static_cast<int>(f * (total - visible));
                arrClampScroll(rc);
                g_arrDragMode = ADM_VSCROLL;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, TRUE);
            }
            return 0;
        }
        // Regla: clic = playhead (transport.set_position)
        if (my < kArrRulerH && mx >= kArrHeaderW) {
            int64_t tick = arrXToTick(mx, rc);
            int64_t beatT = std::max<int64_t>(1, beatTicks());
            tick = (tick / beatT) * beatT;
            auto p = obj();
            p.set("tick", json::Value::integer(std::max<int64_t>(0, tick)));
            auto r = exec("transport.set_position", p);
            if (r.ok) {
                g_posTick = tick;
                setStatus("Playhead: tick " + std::to_string(tick));
            }
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (my < kArrRulerH) return 0;
        int row = (my - kArrRulerH) / rowH + g_arrScrollRow;
        if (row < 0 || row >= static_cast<int>(g_tracks.size())) return 0;
        int64_t tid = g_tracks[static_cast<size_t>(row)].id;
        int y0 = kArrRulerH + (row - g_arrScrollRow) * rowH;
        if (mx < kArrHeaderW) {
            for (int k = 0; k < 3; ++k) {
                RECT br{kArrHeaderW - 84 + k * 26, y0 + 4, kArrHeaderW - 62 + k * 26, y0 + 24};
                if (mx >= br.left && mx <= br.right && my >= br.top && my <= br.bottom) {
                    if (k == 2) {
                        g_armedTrack = (g_armedTrack == tid) ? 0 : tid;
                        setStatus(g_armedTrack ? ("Pista armada para grabar") : "Armado desactivado");
                    } else {
                        auto p = obj();
                        p.set("trackId", json::Value::integer(tid));
                        if (k == 0) { p.set("mute", json::Value::boolean(!g_tracks[static_cast<size_t>(row)].mute)); exec("mixer.set_mute", p); }
                        else { p.set("solo", json::Value::boolean(!g_tracks[static_cast<size_t>(row)].solo)); exec("mixer.set_solo", p); }
                    }
                    refreshTracks();
                    InvalidateRect(hwnd, nullptr, TRUE);
                    return 0;
                }
            }
            // Slider de ganancia / pan en la cabecera
            int by = y0 + rowH - 15;
            if (my >= by - 3 && my <= by + 13) {
                if (mx >= 16 && mx <= 118) {
                    g_arrDragMode = ADM_GAIN;
                    g_gainDragTrack = tid;
                    g_lastGainApplied = 1e9;
                    SetCapture(hwnd);
                    applyGainDrag(mx);
                    return 0;
                }
                if (mx >= 126 && mx <= 158) {
                    g_arrDragMode = ADM_PAN;
                    g_panDragTrack = tid;
                    g_lastPanApplied = 1e9;
                    SetCapture(hwnd);
                    applyPanDrag(mx);
                    return 0;
                }
            }
            g_selTrack = tid;
            g_selClip = 0;
            g_selClips.clear();
            refreshTracks();
            refreshClipsCache();
            refreshAutomation();
            if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        int64_t tick = arrXToTick(mx, rc);
        const ClipInfo* hitClip = nullptr;
        for (const auto& c : g_clips) {
            if (c.trackId == tid && tick >= c.start && tick < c.start + c.len) { hitClip = &c; break; }
        }
        if (hitClip) {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            int x2edge = arrTickToX(hitClip->start + hitClip->len, rc);
            bool onEdge = arrClipSelected(hitClip->trackId, hitClip->id) && std::abs(mx - x2edge) <= 7;
            if (ctrl) {
                auto key = std::make_pair(hitClip->trackId, hitClip->id);
                if (g_selClips.count(key)) g_selClips.erase(key);
                else g_selClips.insert(key);
                g_selTrack = hitClip->trackId;
                g_selClip = hitClip->id;
                refreshTracks();
                refreshClipsCache();
                InvalidateRect(hwnd, nullptr, TRUE);
                if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
                return 0;
            }
            if (!arrClipSelected(hitClip->trackId, hitClip->id) || g_selClips.empty())
                g_selClips = {{hitClip->trackId, hitClip->id}};
            g_selTrack = hitClip->trackId;
            g_selClip = hitClip->id;
            g_arrDragSet.clear();
            for (const auto& pr : g_selClips) {
                const ClipInfo* ci = arrClipAt(pr.first, pr.second);
                if (ci) g_arrDragSet.push_back({ci->trackId, ci->id, ci->start, ci->len, ci->audio});
            }
            if (g_arrDragSet.empty()) g_arrDragSet.push_back({hitClip->trackId, hitClip->id, hitClip->start, hitClip->len, hitClip->audio});
            if (onEdge) {
                g_arrDragMode = ADM_RESIZE;
                g_arrResizePreviewLen = hitClip->len;
                g_arrDragX = mx;
            } else {
                g_arrDragMode = ADM_CLIP;
                g_arrDragX = mx;
            }
            g_dragging = false;
            SetCapture(hwnd);
            refreshTracks();
            refreshClipsCache();
            InvalidateRect(hwnd, nullptr, TRUE);
            if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
            return 0;
        }
        g_selTrack = tid;
        g_selClip = 0;
        g_selClips.clear();
        refreshTracks();
        refreshClipsCache();
        refreshAutomation();
        InvalidateRect(hwnd, nullptr, TRUE);
        if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
        return 0;
    }
    if (msg == WM_RBUTTONDOWN) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        // Clic derecho en un marcador: eliminarlo
        if (my < kArrRulerH && mx >= kArrHeaderW) {
            for (const auto& mk : g_markersCache) {
                int x = arrTickToX(mk.find("tick")->asInt(), rc);
                if (std::abs(mx - x) <= 7) {
                    auto p = obj();
                    p.set("markerId", *mk.find("id"));
                    auto r = exec("marker.delete", p);
                    setStatus(r.ok ? "Marcador eliminado" : std::string("Error: ") + r.error.code);
                    refreshMarkers();
                    InvalidateRect(hwnd, nullptr, TRUE);
                    return 0;
                }
            }
            return 0;
        }
        if (my < kArrRulerH) return 0;
        int row = (my - kArrRulerH) / rowH + g_arrScrollRow;
        if (row < 0 || row >= static_cast<int>(g_tracks.size())) return 0;
        int64_t tid = g_tracks[static_cast<size_t>(row)].id;
        int64_t tick = arrXToTick(mx, rc);
        for (const auto& c : g_clips) {
            if (c.trackId == tid && tick >= c.start && tick < c.start + c.len) {
                int cur = -1;
                auto it = g_clipColorOverride.find(c.id);
                if (it != g_clipColorOverride.end()) cur = it->second;
                int next = cur + 1;
                if (next >= 12) g_clipColorOverride.erase(c.id);
                else g_clipColorOverride[c.id] = next;
                saveClipColors();
                setStatus(next >= 12 ? "Color del clip restablecido (color de pista)" : "Color del clip cambiado (clic derecho para ciclar)");
                InvalidateRect(hwnd, nullptr, TRUE);
                return 0;
            }
        }
        return 0;
    }
    if (msg == WM_LBUTTONDBLCLK) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        if (my < kArrRulerH) return 0;
        int row = (my - kArrRulerH) / rowH + g_arrScrollRow;
        if (row < 0 || row >= static_cast<int>(g_tracks.size())) return 0;
        const auto& t = g_tracks[static_cast<size_t>(row)];
        int64_t tick = arrXToTick(mx, rc);
        for (const auto& c : g_clips) {
            if (c.trackId == t.id && tick >= c.start && tick < c.start + c.len) {
                g_selTrack = t.id;
                g_selClip = c.id;
                g_selClips = {{t.id, c.id}};
                if (!c.audio) {
                    setWorkspace(2);
                    setStatus("Editando clip MIDI en Piano Roll: " + c.name);
                } else {
                    double secs = static_cast<double>(c.len) / 960.0 * (60.0 / std::max(1.0, g_tempoBpm));
                    char buf[256];
                    std::snprintf(buf, sizeof(buf), "Audio: %s | %.1f s | inicio tick %lld", c.name.c_str(), secs,
                                  static_cast<long long>(c.start));
                    setStatus(buf);
                }
                refreshTracks();
                refreshClipsCache();
                return 0;
            }
        }
        if (t.kind != "midi") { setStatus("Doble clic: crea un clip solo en pistas MIDI"); return 0; }
        int64_t snap = kArrSnaps[g_arrSnapIdx];
        int64_t ct = arrXToTick(mx, rc);
        ct = (ct / snap) * snap;
        auto p = obj();
        p.set("trackId", json::Value::integer(t.id));
        p.set("startTick", json::Value::integer(std::max<int64_t>(0, ct)));
        p.set("lengthTicks", json::Value::integer(barTicks()));
        auto r = exec("midi.create_clip", p);
        if (r.ok) {
            g_selTrack = t.id;
            g_selClip = r.result.find("id")->asInt();
            g_selClips = {{t.id, g_selClip}};
            setStatus("Clip creado en " + t.name);
        } else setStatus(std::string("Error: ") + r.error.code);
        refreshTracks();
        refreshClipsCache();
        return 0;
    }
    if (msg == WM_MOUSEMOVE) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        if (g_arrDragMode == ADM_HSCROLL) {
            int64_t fit = arrFitTicks();
            int sbX0 = kArrHeaderW, sbX1 = static_cast<int>(rc.right) - 14;
            double f = static_cast<double>(mx - sbX0) / std::max(1, sbX1 - sbX0);
            g_arrStartTick = static_cast<int64_t>(f * static_cast<double>(std::max<int64_t>(0, fit - arrViewTicks())));
            arrClampScroll(rc);
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (g_arrDragMode == ADM_VSCROLL) {
            int total = static_cast<int>(g_tracks.size());
            int visible = std::max(1, (static_cast<int>(rc.bottom) - kArrScrollH - kArrRulerH) / rowH);
            double f = static_cast<double>(my - kArrRulerH) / std::max(1, static_cast<int>(rc.bottom) - kArrScrollH - kArrRulerH);
            g_arrScrollRow = static_cast<int>(f * std::max(0, total - visible));
            arrClampScroll(rc);
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (g_arrDragMode == ADM_GAIN) { applyGainDrag(mx); InvalidateRect(hwnd, nullptr, TRUE); return 0; }
        if (g_arrDragMode == ADM_PAN) { applyPanDrag(mx); InvalidateRect(hwnd, nullptr, TRUE); return 0; }
        if (g_arrDragMode == ADM_RESIZE && g_arrDragSet.size() == 1) {
            int64_t view = arrViewTicks();
            int64_t delta = static_cast<int64_t>(static_cast<double>(mx - g_arrDragX) /
                                                  std::max(1, static_cast<int>(rc.right) - kArrHeaderW - 4) * static_cast<double>(view));
            int64_t nl = g_arrDragSet[0].len + delta;
            int64_t snap = kArrSnaps[g_arrSnapIdx];
            nl = (nl / snap) * snap;
            g_arrResizePreviewLen = std::max<int64_t>(240, nl);
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (g_arrDragMode == ADM_CLIP) { InvalidateRect(hwnd, nullptr, TRUE); return 0; }
        return 0;
    }
    if (msg == WM_LBUTTONUP) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        if (g_arrDragMode == ADM_GAIN || g_arrDragMode == ADM_PAN) {
            g_arrDragMode = ADM_NONE;
            ReleaseCapture();
            refreshTracks();
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (g_arrDragMode == ADM_HSCROLL || g_arrDragMode == ADM_VSCROLL) {
            g_arrDragMode = ADM_NONE;
            ReleaseCapture();
            return 0;
        }
        if (g_arrDragMode == ADM_RESIZE && g_arrDragSet.size() == 1) {
            g_arrDragMode = ADM_NONE;
            ReleaseCapture();
            const auto& ref = g_arrDragSet[0];
            if (g_arrResizePreviewLen != ref.len) {
                auto p = obj();
                p.set("trackId", json::Value::integer(ref.trackId));
                p.set("clipId", json::Value::integer(ref.clipId));
                p.set("kind", json::Value::str(ref.audio ? "audio" : "midi"));
                p.set("newLengthTicks", json::Value::integer(g_arrResizePreviewLen));
                auto r = exec("clip.resize", p);
                setStatus(r.ok ? "Clip redimensionado" : std::string("Error: ") + r.error.code);
                refreshClipsCache();
            }
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (g_arrDragMode == ADM_CLIP) {
            g_arrDragMode = ADM_NONE;
            ReleaseCapture();
            int64_t view = arrViewTicks();
            int64_t delta = static_cast<int64_t>(static_cast<double>(mx - g_arrDragX) /
                                                  std::max(1, static_cast<int>(rc.right) - kArrHeaderW - 4) * static_cast<double>(view));
            int64_t snap = kArrSnaps[g_arrSnapIdx];
            int moved = 0;
            for (const auto& ref : g_arrDragSet) {
                int64_t ns = std::max<int64_t>(0, ref.start + delta);
                ns = (ns / snap) * snap;
                if (ns == ref.start) continue;
                auto p = obj();
                p.set("trackId", json::Value::integer(ref.trackId));
                p.set("clipId", json::Value::integer(ref.clipId));
                p.set("kind", json::Value::str(ref.audio ? "audio" : "midi"));
                p.set("newStartTick", json::Value::integer(ns));
                if (exec("clip.move", p).ok) ++moved;
            }
            if (moved > 0) {
                setStatus(moved == 1 ? "Clip movido" : ("Clips movidos: " + std::to_string(moved)));
                refreshClipsCache();
            }
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

// ---------------- Browser: arrastrar samples a la Playlist ----------------
static HWND g_brDragPopup = nullptr;
static bool g_brDragging = false;
static int g_brDragItem = -1;
static POINT g_brDragStart{};
static LRESULT CALLBACK brDragSubclassProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_LBUTTONDOWN) {
        g_brDragStart = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        g_brDragging = false;
        g_brDragItem = static_cast<int>(SendMessageA(h, LB_GETCURSEL, 0, 0));
    } else if (msg == WM_MOUSEMOVE && (wp & MK_LBUTTON) && g_brDragItem >= 0 &&
               g_brDragItem < static_cast<int>(g_brItems.size())) {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (!g_brDragging && std::abs(pt.x - g_brDragStart.x) + std::abs(pt.y - g_brDragStart.y) > 10 &&
            brItemIsSample(g_brItems[static_cast<size_t>(g_brDragItem)])) {
            g_brDragging = true;
            SetCapture(h);
            std::string label = g_brItems[static_cast<size_t>(g_brDragItem)].find("label")->asString();
            g_brDragPopup = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TRANSPARENT, "STATIC", label.c_str(),
                                            WS_POPUP | WS_BORDER, 0, 0, 180, 20, nullptr, nullptr, nullptr, nullptr);
            if (g_brDragPopup) ShowWindow(g_brDragPopup, SW_SHOWNOACTIVATE);
        }
        if (g_brDragging && g_brDragPopup) {
            POINT scr{};
            GetCursorPos(&scr);
            SetWindowPos(g_brDragPopup, HWND_TOPMOST, scr.x + 14, scr.y + 10, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        }
    } else if (msg == WM_LBUTTONUP && g_brDragging) {
        g_brDragging = false;
        if (g_brDragPopup) { DestroyWindow(g_brDragPopup); g_brDragPopup = nullptr; }
        ReleaseCapture();
        POINT scr{};
        GetCursorPos(&scr);
        POINT cpt = scr;
        bool dropped = false;
        if (g_arrCanvas) {
            ScreenToClient(g_arrCanvas, &cpt);
            RECT crc{};
            GetClientRect(g_arrCanvas, &crc);
            if (PtInRect(&crc, cpt)) {
                if (g_wsActive != 0) setWorkspace(0);
                ScreenToClient(g_arrCanvas, &cpt);
                int row = (cpt.y - kArrRulerH) / g_arrRowH + g_arrScrollRow;
                if (row >= 0 && row < static_cast<int>(g_tracks.size())) {
                    const auto& tr = g_tracks[static_cast<size_t>(row)];
                    const auto& item = g_brItems[static_cast<size_t>(g_brDragItem)];
                    std::string path = item.find("path") ? item.find("path")->asString() : "";
                    if (tr.kind != "audio") {
                        setStatus("Suelta el sample sobre una pista de audio (la fila destino es " + tr.name + ")");
                    } else {
                        int64_t tick = arrXToTick(cpt.x, crc);
                        int64_t snap = kArrSnaps[g_arrSnapIdx];
                        tick = (tick / snap) * snap;
                        auto r = insertSampleToTrack(item, tr.id, std::max<int64_t>(0, tick));
                        setStatus(r.ok ? ("Sample insertado en " + tr.name + " (tick " + std::to_string(tick) + ")")
                                       : std::string("Error: ") + r.error.code + " " + r.error.message);
                        if (r.ok) {
                            g_selTrack = tr.id;
                            refreshClipsCache();
                        }
                    }
                    dropped = true;
                }
            }
        }
        if (!dropped) setStatus("Suelta el sample sobre la Playlist (pista de audio)");
        g_brDragItem = -1;
        return DefSubclassProc(h, msg, wp, lp);
    }
    return DefSubclassProc(h, msg, wp, lp);
}

// ---------------- Mixer ----------------
static std::vector<float> g_peakHoldDb;
struct MixFxInfo { int64_t id = 0; std::string label; bool enabled = true; };
struct MixSendInfo { int64_t busId = 0; std::string busName; double gainDb = 0; };
struct MixSlotInfo {
    std::vector<MixFxInfo> effects;
    std::vector<MixSendInfo> sends;
};
static std::map<int64_t, MixSlotInfo> g_mixSlots;
static std::map<int64_t, double> g_trackLatencyMs;
static std::vector<char> g_clipLatch;
static bool g_masterClipLatch = false;
static const TrackInfo* trackInfoById(int64_t id) {
    for (const auto& t : g_tracks) if (t.id == id) return &t;
    return nullptr;
}
static void refreshMixerInfo() {
    g_mixSlots.clear();
    g_trackLatencyMs.clear();
    auto pdc = exec("pdc.get", obj());
    if (pdc.ok && pdc.result.find("tracks")) {
        double sr = pdc.result.find("sampleRate") ? pdc.result.find("sampleRate")->asDouble() : 48000.0;
        for (const auto& ti : pdc.result.find("tracks")->asArray()) {
            double samples = ti.find("chainLatencySamples")->asDouble() + ti.find("directDelaySamples")->asDouble();
            g_trackLatencyMs[ti.find("trackId")->asInt()] = sr > 0 ? samples * 1000.0 / sr : 0.0;
        }
    }
    for (const auto& t : g_tracks) {
        MixSlotInfo info;
        auto pe = obj();
        pe.set("trackId", json::Value::integer(t.id));
        auto fx = exec("effects.list", pe);
        if (fx.ok) {
            for (const auto& e : fx.result.asArray()) {
                MixFxInfo fi;
                fi.id = e.find("id") ? e.find("id")->asInt() : 0;
                fi.label = e.find("kind") ? e.find("kind")->asString() : "?";
                if (e.find("pluginPath") && e.find("pluginPath")->isString() && !e.find("pluginPath")->asString().empty()) {
                    std::string pp = e.find("pluginPath")->asString();
                    size_t slash = pp.find_last_of("/\\");
                    fi.label = slash == std::string::npos ? pp : pp.substr(slash + 1);
                }
                fi.enabled = e.find("enabled") ? e.find("enabled")->asBool() : true;
                info.effects.push_back(fi);
            }
        }
        auto sn = exec("mixer.list_sends", pe);
        if (sn.ok) {
            for (const auto& sv : sn.result.asArray()) {
                MixSendInfo si;
                si.busId = sv.find("busTrackId")->asInt();
                si.gainDb = sv.find("gainDb")->asDouble();
                const TrackInfo* bus = trackInfoById(si.busId);
                si.busName = bus ? bus->name : "?";
                info.sends.push_back(si);
            }
        }
        g_mixSlots[t.id] = info;
    }
    if (g_clipLatch.size() != g_tracks.size()) g_clipLatch.assign(g_tracks.size(), 0);
}

static int g_mixDragTrack = -1;
static bool g_mixDragPan = false;
static double g_lastMasterApplied = 1e9;
static LRESULT CALLBACK mixWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    const int stripW = 112;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC scrDc = BeginPaint(hwnd, &ps);
        RECT rcSafe; GetClientRect(hwnd, &rcSafe);
        DoubleBuffer dbuf;
        dbuf.begin(scrDc, rcSafe);
        HDC hdc = dbuf.mem;
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH bg = CreateSolidBrush(pal().bg);
        FillRect(hdc, &rc, bg);
        DeleteObject(bg);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, pal().text);
        HFONT oldFont = g_fontBold ? static_cast<HFONT>(SelectObject(hdc, g_fontBold)) : nullptr;
        const int faderTop = 92, faderH = 210;
        const int faderCxOff = 34;   // centro del fader dentro del strip
        const int panCxOff = 34;     // centro de la perilla de pan
        const int meterXOff = 64;    // x del medidor LED dentro del strip
        for (size_t i = 0; i < g_tracks.size(); ++i) {
            const auto& t = g_tracks[i];
            int x0 = static_cast<int>(i) * stripW + 8;
            if (x0 + stripW > rc.right) break;
            bool sel = t.id == g_selTrack;
            COLORREF tc = trackColor(i);
            RECT pr{x0, 4, x0 + stripW - 8, rc.bottom - 8};
            roundRectFill(hdc, pr, 8, sel ? blendColor(pal().panel, tc, 0.16) : pal().panel, sel ? tc : pal().grid, sel ? 2 : 1);
            // Barra superior con el color de la pista
            RECT bar{x0 + 3, 7, x0 + stripW - 11, 17};
            roundRectFill(hdc, bar, 5, tc, tc, 1);
            std::string nm = t.name.substr(0, 12);
            TextOutA(hdc, x0 + 8, 22, nm.c_str(), static_cast<int>(nm.size()));
            // Perilla circular de pan (indicador -135..+135 grados)
            int pcx = x0 + panCxOff, pcy = 58, pr2 = 15;
            {
                double ang = (-135.0 + (t.pan + 1.0) / 2.0 * 270.0) * 3.14159265 / 180.0 - 3.14159265 / 2.0;
                HBRUSH kb = CreateSolidBrush(blendColor(pal().panel, RGB(0, 0, 0), 0.35));
                HPEN kp = CreatePen(PS_SOLID, 1, pal().grid);
                HBRUSH okb = static_cast<HBRUSH>(SelectObject(hdc, kb));
                HPEN okp = static_cast<HPEN>(SelectObject(hdc, kp));
                Ellipse(hdc, pcx - pr2, pcy - pr2, pcx + pr2, pcy + pr2);
                SelectObject(hdc, okb);
                SelectObject(hdc, okp);
                DeleteObject(kb);
                DeleteObject(kp);
                HPEN ip = CreatePen(PS_SOLID, 2, t.mute ? pal().danger : tc);
                HPEN oip = static_cast<HPEN>(SelectObject(hdc, ip));
                int ix = pcx + static_cast<int>(std::cos(ang) * (pr2 - 3));
                int iy = pcy + static_cast<int>(std::sin(ang) * (pr2 - 3));
                MoveToEx(hdc, pcx, pcy, nullptr);
                LineTo(hdc, ix, iy);
                SelectObject(hdc, oip);
                DeleteObject(ip);
            }
            { const char* pt = t.solo ? "PAN S" : "PAN"; TextOutA(hdc, x0 + 8, 76, pt, static_cast<int>(std::strlen(pt))); }
            // Medidor LED vertical (24 segmentos: verde/amarillo/rojo) + peak-hold
            {
                float peak = (i < g_meterPeaks.size()) ? g_meterPeaks[i] : 0.0f;
                double dbLevel = peak > 1e-6f ? 20.0 * std::log10(static_cast<double>(peak)) : -60.0;
                int lit = static_cast<int>(std::max(0.0, std::min(48.0, dbLevel + 48.0)) / 48.0 * 24.0);
                int segH = faderH / 24;
                for (int s = 0; s < 24; ++s) {
                    int sy = faderTop + faderH - (s + 1) * segH + 1;
                    COLORREF cOn = s < 16 ? RGB(60, 205, 95) : (s < 21 ? RGB(245, 200, 60) : RGB(240, 80, 80));
                    bool latchedTop = (s == 23 && i < g_clipLatch.size() && g_clipLatch[i]);
                    COLORREF c = latchedTop ? RGB(255, 40, 40) : ((s < lit) ? cOn : blendColor(pal().panel, RGB(0, 0, 0), 0.45));
                    RECT sr{x0 + meterXOff, sy, x0 + meterXOff + 11, sy + segH - 2};
                    HBRUSH bb = CreateSolidBrush(c);
                    FillRect(hdc, &sr, bb);
                    DeleteObject(bb);
                }
                if (i < g_peakHoldDb.size() && g_peakHoldDb[i] > -60.0) {
                    int ps2 = static_cast<int>(std::max(0.0, std::min(48.0, g_peakHoldDb[i] + 48.0)) / 48.0 * 24.0);
                    int sy = faderTop + faderH - ps2 * segH;
                    HPEN pp = CreatePen(PS_SOLID, 2, RGB(240, 240, 245));
                    HPEN opp = static_cast<HPEN>(SelectObject(hdc, pp));
                    MoveToEx(hdc, x0 + meterXOff - 2, sy, nullptr);
                    LineTo(hdc, x0 + meterXOff + 13, sy);
                    SelectObject(hdc, opp);
                    DeleteObject(pp);
                }
            }
            if (i < g_clipLatch.size() && g_clipLatch[i]) {
                SetTextColor(hdc, RGB(255, 80, 80));
                TextOutA(hdc, x0 + meterXOff - 4, faderTop - 14, "CLIP", 4);
                SetTextColor(hdc, pal().text);
            }
            // Fader (vertical, -60..+6 dB) con marcas
            double frac = (t.gainDb + 60.0) / 66.0;
            frac = std::max(0.0, std::min(1.0, frac));
            int fy = faderTop + static_cast<int>((1.0 - frac) * faderH);
            {
                HPEN ln = CreatePen(PS_SOLID, 3, blendColor(pal().grid, RGB(0, 0, 0), 0.3));
                HPEN ol = static_cast<HPEN>(SelectObject(hdc, ln));
                MoveToEx(hdc, x0 + faderCxOff, faderTop, nullptr);
                LineTo(hdc, x0 + faderCxOff, faderTop + faderH);
                SelectObject(hdc, ol);
                DeleteObject(ln);
                HPEN tk = CreatePen(PS_SOLID, 1, pal().grid);
                HPEN ot = static_cast<HPEN>(SelectObject(hdc, tk));
                for (int m = 0; m <= 6; ++m) {
                    int my2 = faderTop + m * faderH / 6;
                    MoveToEx(hdc, x0 + faderCxOff - 10, my2, nullptr);
                    LineTo(hdc, x0 + faderCxOff - 5, my2);
                }
                SelectObject(hdc, ot);
                DeleteObject(tk);
            }
            {
                RECT fr{x0 + faderCxOff - 15, fy - 8, x0 + faderCxOff + 15, fy + 8};
                roundRectFill(hdc, fr, 4, t.mute ? pal().danger : blendColor(tc, RGB(255, 255, 255), 0.25),
                              blendColor(tc, RGB(0, 0, 0), 0.4), 1);
                HPEN wl = CreatePen(PS_SOLID, 2, RGB(245, 245, 250));
                HPEN owl = static_cast<HPEN>(SelectObject(hdc, wl));
                MoveToEx(hdc, fr.left + 3, fy, nullptr);
                LineTo(hdc, fr.right - 3, fy);
                SelectObject(hdc, owl);
                DeleteObject(wl);
            }
            // Escala dB a la izquierda del fader
            if (g_fontTiny) {
                HFONT ot2 = static_cast<HFONT>(SelectObject(hdc, g_fontTiny));
                const int marksDb[4] = {0, -12, -24, -48};
                const char* marksTxt[4] = {"0", "-12", "-24", "-48"};
                for (int mi = 0; mi < 4; ++mi) {
                    double mf = (marksDb[mi] + 60.0) / 66.0;
                    int my2 = faderTop + static_cast<int>((1.0 - mf) * faderH);
                    TextOutA(hdc, x0 + 3, my2 - 4, marksTxt[mi], static_cast<int>(std::strlen(marksTxt[mi])));
                }
                SelectObject(hdc, ot2);
            }
            char db[32];
            std::snprintf(db, sizeof(db), "%.1f dB", t.gainDb);
            TextOutA(hdc, x0 + 12, faderTop + faderH + 10, db, static_cast<int>(std::strlen(db)));
            // M / S
            const char* labels[2] = {"M", "S"};
            for (int k = 0; k < 2; ++k) {
                bool on = k == 0 ? t.mute : t.solo;
                RECT br{x0 + 12 + k * 30, faderTop + faderH + 32, x0 + 38 + k * 30, faderTop + faderH + 54};
                roundRectFill(hdc, br, 5, on ? (k == 0 ? pal().danger : pal().sel) : blendColor(pal().panel, RGB(0, 0, 0), 0.25),
                              pal().grid, 1);
                SetTextColor(hdc, on ? RGB(20, 16, 10) : pal().text);
                TextOutA(hdc, br.left + 9, br.top + 4, labels[k], 1);
                SetTextColor(hdc, pal().text);
            }
            // Ranuras del canal: instrumento, efectos, envios y latencia (datos reales)
            {
                int slotsTop = faderTop + faderH + 62;
                RECT sb{x0 + 6, slotsTop, x0 + stripW - 14, rc.bottom - 12};
                if (sb.bottom > sb.top + 40) {
                    roundRectFill(hdc, sb, 6, blendColor(pal().panel, RGB(0, 0, 0), 0.2), pal().grid, 1);
                    HFONT ot4 = g_fontTiny ? static_cast<HFONT>(SelectObject(hdc, g_fontTiny)) : nullptr;
                    SetBkMode(hdc, TRANSPARENT);
                    int ry = slotsTop + 4;
                    std::string insTxt = t.instrument.empty() ? std::string("(sin instr.)") : t.instrument.substr(0, 15);
                    SetTextColor(hdc, pal().sel);
                    TextOutA(hdc, x0 + 10, ry, insTxt.c_str(), static_cast<int>(insTxt.size()));
                    SetTextColor(hdc, pal().text);
                    ry += 16;
                    auto itSlot = g_mixSlots.find(t.id);
                    int shownFx = 0;
                    if (itSlot != g_mixSlots.end()) {
                        for (const auto& fx : itSlot->second.effects) {
                            if (shownFx >= 3) break;
                            COLORREF dot = fx.enabled ? RGB(70, 220, 110) : RGB(110, 112, 124);
                            HBRUSH db2 = CreateSolidBrush(dot);
                            HBRUSH odb = static_cast<HBRUSH>(SelectObject(hdc, db2));
                            Ellipse(hdc, x0 + 10, ry + 2, x0 + 17, ry + 9);
                            SelectObject(hdc, odb);
                            DeleteObject(db2);
                            std::string lab = fx.label.substr(0, 11);
                            if (!fx.enabled) lab += " off";
                            TextOutA(hdc, x0 + 21, ry, lab.c_str(), static_cast<int>(lab.size()));
                            const char* xc = "x";
                            TextOutA(hdc, x0 + stripW - 24, ry, xc, 1);
                            ry += 13;
                            ++shownFx;
                        }
                        int extra = static_cast<int>(itSlot->second.effects.size()) - shownFx;
                        if (extra > 0) {
                            char eb[24];
                            std::snprintf(eb, sizeof(eb), "+%d mas", extra);
                            TextOutA(hdc, x0 + 10, ry, eb, static_cast<int>(std::strlen(eb)));
                            ry += 13;
                        }
                        if (!itSlot->second.sends.empty()) {
                            const auto& snd = itSlot->second.sends[0];
                            char sb2[64];
                            std::snprintf(sb2, sizeof(sb2), "-> %s %.0fdB", snd.busName.substr(0, 8).c_str(), snd.gainDb);
                            TextOutA(hdc, x0 + 10, ry, sb2, static_cast<int>(std::strlen(sb2)));
                            ry += 13;
                            if (itSlot->second.sends.size() > 1) {
                                char sb3[32];
                                std::snprintf(sb3, sizeof(sb3), "+%zu envios", itSlot->second.sends.size() - 1);
                                TextOutA(hdc, x0 + 10, ry, sb3, static_cast<int>(std::strlen(sb3)));
                                ry += 13;
                            }
                        } else {
                            const char* ns = "Sin envios [+]";
                            TextOutA(hdc, x0 + 10, ry, ns, static_cast<int>(std::strlen(ns)));
                            ry += 13;
                        }
                    } else {
                        const char* nd = "(sin datos fx)";
                        TextOutA(hdc, x0 + 10, ry, nd, static_cast<int>(std::strlen(nd)));
                        ry += 13;
                    }
                    auto itLat = g_trackLatencyMs.find(t.id);
                    char lb2[40];
                    std::snprintf(lb2, sizeof(lb2), "Lat %.1f ms", itLat != g_trackLatencyMs.end() ? itLat->second : 0.0);
                    SetTextColor(hdc, pal().grid);
                    TextOutA(hdc, x0 + 10, ry, lb2, static_cast<int>(std::strlen(lb2)));
                    SetTextColor(hdc, pal().text);
                    if (ot4) SelectObject(hdc, ot4);
                }
            }
        }
        // Strip MASTER con fader real (mixer.set_master_gain)
        {
            size_t mi2 = g_tracks.size();
            int x0 = static_cast<int>(mi2) * stripW + 8;
            if (x0 + stripW <= rc.right) {
                RECT pr{x0, 4, x0 + stripW - 8, rc.bottom - 8};
                roundRectFill(hdc, pr, 8, blendColor(pal().panel, RGB(0, 0, 0), 0.2), pal().sel, 2);
                RECT bar{x0 + 3, 7, x0 + stripW - 11, 17};
                roundRectFill(hdc, bar, 5, RGB(235, 238, 245), RGB(235, 238, 245), 1);
                TextOutA(hdc, x0 + 8, 22, "MASTER", 6);
                float peak = 0.0f;
                for (float v : g_meterPeaks) peak = std::max(peak, v);
                double dbLevel = peak > 1e-6f ? 20.0 * std::log10(static_cast<double>(peak)) : -60.0;
                int lit = static_cast<int>(std::max(0.0, std::min(48.0, dbLevel + 48.0)) / 48.0 * 24.0);
                int segH = faderH / 24;
                for (int sgi = 0; sgi < 24; ++sgi) {
                    int sy = faderTop + faderH - (sgi + 1) * segH + 1;
                    COLORREF cOn = sgi < 16 ? RGB(60, 205, 95) : (sgi < 21 ? RGB(245, 200, 60) : RGB(240, 80, 80));
                    COLORREF c = (sgi == 23 && g_masterClipLatch) ? RGB(255, 40, 40)
                                   : ((sgi < lit) ? cOn : blendColor(pal().panel, RGB(0, 0, 0), 0.45));
                    RECT sr{x0 + meterXOff, sy, x0 + meterXOff + 11, sy + segH - 2};
                    HBRUSH bb = CreateSolidBrush(c);
                    FillRect(hdc, &sr, bb);
                    DeleteObject(bb);
                }
                if (g_masterClipLatch) {
                    SetTextColor(hdc, RGB(255, 80, 80));
                    const char* cl2 = "CLIP";
                    TextOutA(hdc, x0 + meterXOff - 4, faderTop - 14, cl2, 4);
                    SetTextColor(hdc, pal().text);
                }
                // Fader master (-60..+12 dB)
                double mfrac = std::max(0.0, std::min(1.0, (g_masterGainDb + 60.0) / 72.0));
                int fy = faderTop + static_cast<int>((1.0 - mfrac) * faderH);
                {
                    HPEN ln = CreatePen(PS_SOLID, 3, blendColor(pal().grid, RGB(0, 0, 0), 0.3));
                    HPEN ol = static_cast<HPEN>(SelectObject(hdc, ln));
                    MoveToEx(hdc, x0 + faderCxOff, faderTop, nullptr);
                    LineTo(hdc, x0 + faderCxOff, faderTop + faderH);
                    SelectObject(hdc, ol);
                    DeleteObject(ln);
                }
                {
                    RECT fr{x0 + faderCxOff - 15, fy - 8, x0 + faderCxOff + 15, fy + 8};
                    roundRectFill(hdc, fr, 4, RGB(235, 238, 245), RGB(120, 124, 140), 1);
                    HPEN wl = CreatePen(PS_SOLID, 2, RGB(40, 42, 52));
                    HPEN owl = static_cast<HPEN>(SelectObject(hdc, wl));
                    MoveToEx(hdc, fr.left + 3, fy, nullptr);
                    LineTo(hdc, fr.right - 3, fy);
                    SelectObject(hdc, owl);
                    DeleteObject(wl);
                }
                if (g_fontTiny) {
                    HFONT ot2 = static_cast<HFONT>(SelectObject(hdc, g_fontTiny));
                    const int marksDb[3] = {0, -12, -24};
                    const char* marksTxt[3] = {"0", "-12", "-24"};
                    for (int mi3 = 0; mi3 < 3; ++mi3) {
                        double mf = (marksDb[mi3] + 60.0) / 72.0;
                        int my2 = faderTop + static_cast<int>((1.0 - mf) * faderH);
                        TextOutA(hdc, x0 + 3, my2 - 4, marksTxt[mi3], static_cast<int>(std::strlen(marksTxt[mi3])));
                    }
                    SelectObject(hdc, ot2);
                }
                char pb[48];
                std::snprintf(pb, sizeof(pb), "%.1f dB", g_masterGainDb);
                TextOutA(hdc, x0 + 12, faderTop + faderH + 10, pb, static_cast<int>(std::strlen(pb)));
                if (g_fontTiny) {
                    HFONT ot3 = static_cast<HFONT>(SelectObject(hdc, g_fontTiny));
                    char pk2[48];
                    std::snprintf(pk2, sizeof(pk2), "pico %.1f dB", dbLevel <= -59.9 ? -60.0 : dbLevel);
                    TextOutA(hdc, x0 + 10, faderTop + faderH + 32, pk2, static_cast<int>(std::strlen(pk2)));
                    SelectObject(hdc, ot3);
                }
            }
        }
        if (oldFont) SelectObject(hdc, oldFont);
        { if (dbuf.active) dbuf.blit(scrDc); } EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        int idx = (mx - 8) / stripW;
        if (idx < 0 || idx > static_cast<int>(g_tracks.size())) return 0;
        int faderTop = 92, faderH = 210;
        int x0 = idx * stripW + 8;
        if (idx == static_cast<int>(g_tracks.size())) {
            // Strip MASTER: clic en el medidor limpia el latch; el resto arrastra el fader.
            if (mx >= x0 + 64 && mx <= x0 + 75 && my >= faderTop && my <= faderTop + faderH) {
                g_masterClipLatch = false;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            g_mixDragPan = false;
            g_mixDragTrack = idx;
            g_lastMasterApplied = 1e9;
            SetCapture(hwnd);
            SendMessageA(hwnd, WM_MOUSEMOVE, wp, lp);
            return 0;
        }
        const auto& t = g_tracks[static_cast<size_t>(idx)];
        g_selTrack = t.id;
        for (int k = 0; k < 2; ++k) {
            RECT br{x0 + 12 + k * 30, faderTop + faderH + 32, x0 + 38 + k * 30, faderTop + faderH + 54};
            if (mx >= br.left && mx <= br.right && my >= br.top && my <= br.bottom) {
                auto p = obj();
                p.set("trackId", json::Value::integer(t.id));
                if (k == 0) { p.set("mute", json::Value::boolean(!t.mute)); exec("mixer.set_mute", p); }
                else { p.set("solo", json::Value::boolean(!t.solo)); exec("mixer.set_solo", p); }
                refreshTracks();
                InvalidateRect(hwnd, nullptr, TRUE);
                return 0;
            }
        }
        // Clic en el medidor: limpiar latch de clipping
        if (mx >= x0 + 64 && mx <= x0 + 75 && my >= faderTop && my <= faderTop + faderH) {
            if (idx >= 0 && idx < static_cast<int>(g_clipLatch.size())) g_clipLatch[static_cast<size_t>(idx)] = 0;
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        // Ranuras: instrumento / efectos / envios
        {
            int slotsTop = faderTop + faderH + 62;
            if (mx >= x0 + 6 && mx <= x0 + stripW - 14 && my >= slotsTop + 2 && my < rc.bottom - 12) {
                int ry = slotsTop + 4;
                if (my >= ry && my < ry + 16) {
                    // Instrumento: ciclar preset (nativo DAWAI o builtin.synth) o abrir editor (plugin)
                    const TrackInfo* ti2 = trackInfoById(t.id);
                    std::string cur = ti2 ? ti2->instrument : "";
                    std::string kindNow = ti2 ? ti2->instrumentKind : "";
                    std::string presetNow = ti2 ? ti2->instrumentPreset : "";
                    bool handledNative = false;
                    if (kindNow.rfind("dawai.", 0) == 0) {
                        // Instrumento nativo: siguiente preset via instrument.set_native.
                        std::string baseId = kindNow, srcPath;
                        size_t cpos = kindNow.find(':');
                        if (cpos != std::string::npos) {
                            baseId = kindNow.substr(0, cpos);
                            srcPath = kindNow.substr(cpos + 1);
                        }
                        std::string nextPreset;
                        const json::Value* defV = findNativeDef(baseId);
                        if (defV && defV->find("presets") && defV->find("presets")->isArray() &&
                            !defV->find("presets")->asArray().empty()) {
                            const auto& parr = defV->find("presets")->asArray();
                            size_t curIdx = 0;
                            for (size_t pi2 = 0; pi2 < parr.size(); ++pi2)
                                if (parr[pi2].asString() == presetNow) curIdx = pi2;
                            nextPreset = parr[(curIdx + 1) % parr.size()].asString();
                        }
                        auto p = obj();
                        p.set("trackId", json::Value::integer(t.id));
                        p.set("instrumentId", json::Value::str(baseId));
                        if (!nextPreset.empty()) p.set("preset", json::Value::str(nextPreset));
                        if (!srcPath.empty()) p.set("sourcePath", json::Value::str(srcPath));
                        auto r = exec("instrument.set_native", p);
                        setStatus(r.ok ? ("Preset nativo: " + (nextPreset.empty() ? baseId : nextPreset))
                                       : std::string("Error: ") + r.error.code + " " + r.error.message);
                        handledNative = true;
                    }
                    bool isSynth = (cur == "sine" || cur == "saw" || cur == "square");
                    if (handledNative) {
                        // ya gestionado arriba
                    } else if (isSynth) {
                        std::string nxt = (cur == "sine") ? "saw" : (cur == "saw" ? "square" : "sine");
                        auto p = obj();
                        p.set("trackId", json::Value::integer(t.id));
                        p.set("preset", json::Value::str(nxt));
                        auto r = exec("instrument.set_synth", p);
                        setStatus(r.ok ? ("Preset: " + nxt) : std::string("Error: ") + r.error.code);
                    } else if (!cur.empty() && cur != "(sin instr.)") {
                        auto p = obj();
                        p.set("trackId", json::Value::integer(t.id));
                        auto r = exec("plugin.open_editor", p);
                        setStatus(r.ok ? "Editor de plugin abierto" : std::string("Error: ") + r.error.code + " " + r.error.message);
                    } else setStatus("Pista sin instrumento asignable aqui (usa el Browser)");
                    refreshTracks();
                    InvalidateRect(hwnd, nullptr, TRUE);
                    return 0;
                }
                ry += 16;
                auto itSlot = g_mixSlots.find(t.id);
                int shownFx = 0;
                bool consumed = false;
                if (itSlot != g_mixSlots.end()) {
                    for (const auto& fx : itSlot->second.effects) {
                        if (shownFx >= 3) break;
                        if (my >= ry && my < ry + 13) {
                            auto p = obj();
                            p.set("trackId", json::Value::integer(t.id));
                            p.set("effectId", json::Value::integer(fx.id));
                            if (mx >= x0 + stripW - 26) {
                                auto r = exec("effects.remove", p);
                                setStatus(r.ok ? "Efecto eliminado" : std::string("Error: ") + r.error.code);
                            } else {
                                p.set("enabled", json::Value::boolean(!fx.enabled));
                                auto r = exec("effects.update", p);
                                setStatus(r.ok ? ("Efecto " + fx.label + (fx.enabled ? " desactivado" : " activado"))
                                               : std::string("Error: ") + r.error.code);
                            }
                            refreshMixerInfo();
                            consumed = true;
                            break;
                        }
                        ry += 13;
                        ++shownFx;
                    }
                    if (!consumed && static_cast<int>(itSlot->second.effects.size()) > shownFx) ry += 13; // fila "+n mas"
                    if (!consumed) {
                        // Fila de envios (+13 si hay "+n envios" no se pinta; la primera fila es la accionable)
                        if (my >= ry && my < ry + 13) {
                            const TrackInfo* bus = nullptr;
                            for (const auto& tt : g_tracks)
                                if (tt.kind == "bus") { bus = &tt; break; }
                            if (!bus) {
                                setStatus("Sin bus: crea una pista bus (track.create kind=bus) y reintenta");
                            } else {
                                bool hasSend = false;
                                for (const auto& si : itSlot->second.sends)
                                    if (si.busId == bus->id) hasSend = true;
                                auto p = obj();
                                p.set("trackId", json::Value::integer(t.id));
                                p.set("busTrackId", json::Value::integer(bus->id));
                                ExecResult r;
                                if (hasSend) {
                                    r = exec("mixer.delete_send", p);
                                    setStatus(r.ok ? "Envio eliminado" : std::string("Error: ") + r.error.code);
                                } else {
                                    p.set("gainDb", json::Value::number(-6.0));
                                    r = exec("mixer.create_send", p);
                                    setStatus(r.ok ? ("Envio creado a " + bus->name + " (-6 dB)") : std::string("Error: ") + r.error.code);
                                }
                                refreshMixerInfo();
                            }
                            consumed = true;
                        }
                    }
                }
                if (consumed) {
                    InvalidateRect(hwnd, nullptr, TRUE);
                    return 0;
                }
                return 0; // dentro de la caja de slots sin accion: no arrastrar fader
            }
        }
        if (my >= 36 && my <= 80) { g_mixDragPan = true; g_mixDragTrack = idx; }
        else { g_mixDragPan = false; g_mixDragTrack = idx; }
        SetCapture(hwnd);
        // Aplicar valor inmediato al clic en fader/pan
        SendMessageA(hwnd, WM_MOUSEMOVE, wp, lp);
        return 0;
    }
    if (msg == WM_MOUSEMOVE && g_mixDragTrack >= 0) {
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        if (g_mixDragTrack == static_cast<int>(g_tracks.size())) {
            int faderTop2 = 92, faderH2 = 210;
            double frac = 1.0 - static_cast<double>(my - faderTop2) / faderH2;
            frac = std::max(0.0, std::min(1.0, frac));
            double dbv = std::max(-60.0, std::min(12.0, -60.0 + frac * 72.0));
            if (std::fabs(dbv - g_lastMasterApplied) >= 0.2) {
                g_lastMasterApplied = dbv;
                g_masterGainDb = dbv;
                auto p = obj();
                p.set("gainDb", json::Value::number(dbv));
                exec("mixer.set_master_gain", p);
                char buf[64];
                std::snprintf(buf, sizeof(buf), "Master: %.1f dB", dbv);
                setStatus(buf);
            }
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        const auto& t = g_tracks[static_cast<size_t>(g_mixDragTrack)];
        int x0 = g_mixDragTrack * stripW + 8;
        if (g_mixDragPan) {
            int panX0 = x0 + 10, panX1 = x0 + stripW - 18;
            double v = static_cast<double>(mx - panX0) / std::max(1, panX1 - panX0) * 2.0 - 1.0;
            v = std::max(-1.0, std::min(1.0, v));
            auto p = obj();
            p.set("trackId", json::Value::integer(t.id));
            p.set("pan", json::Value::number(v));
            exec("mixer.set_pan", p);
        } else {
            int faderTop = 92, faderH = 210;
            double frac = 1.0 - static_cast<double>(my - faderTop) / faderH;
            frac = std::max(0.0, std::min(1.0, frac));
            double db = -60.0 + frac * 66.0;
            auto p = obj();
            p.set("trackId", json::Value::integer(t.id));
            p.set("gainDb", json::Value::number(db));
            exec("mixer.set_gain_db", p);
        }
        refreshTracks();
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }
    if (msg == WM_LBUTTONUP) {
        g_mixDragTrack = -1;
        ReleaseCapture();
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

// ---------------- Channel Rack (secuenciador por pasos) ----------------
// Cada fila = canal (pista MIDI) sobre su clip-patron (el primero, o el
// asignado con «Duplicar patron»). Resolucion y longitud configurables;
// los pasos escriben notas reales (midi.add/delete/update_note).
struct RackRow {
    int64_t trackId = 0, clipId = 0;
    std::string name;
    size_t trackIdx = 0;
    int64_t stepNotes[64][4] = {};
    int stepCount[64] = {};
    int stepVel[64] = {};
};
static std::vector<RackRow> g_rackRows;
static HWND g_rackCanvas = nullptr;
static int64_t g_rackStepTicks = 240;
static int g_rackSwingPctGlobal = 0;
static int g_rackPatternBars = 1;
static std::map<int64_t, int64_t> g_rackClipOverride; // trackId -> clipId de patron activo
static int64_t rackPatternTicks() { return std::max<int64_t>(1, barTicks()) * g_rackPatternBars; }
static int rackSteps() {
    int64_t n = rackPatternTicks() / std::max<int64_t>(1, g_rackStepTicks);
    return static_cast<int>(std::max<int64_t>(1, std::min<int64_t>(64, n)));
}
static void refreshRackCache() {
    g_rackRows.clear();
    int64_t patTicks = rackPatternTicks();
    for (size_t i = 0; i < g_tracks.size(); ++i) {
        const auto& t = g_tracks[i];
        if (t.kind != "midi") continue;
        RackRow row;
        row.trackId = t.id;
        row.name = t.name;
        row.trackIdx = i;
        auto ito = g_rackClipOverride.find(t.id);
        if (ito != g_rackClipOverride.end()) {
            for (const auto& c : g_clips)
                if (c.trackId == t.id && c.id == ito->second && !c.audio) row.clipId = c.id;
        }
        if (row.clipId == 0) {
            for (const auto& c : g_clips) {
                if (c.trackId == t.id && !c.audio) { row.clipId = c.id; break; }
            }
        }
        if (row.clipId != 0) {
            auto p = obj();
            p.set("trackId", json::Value::integer(t.id));
            p.set("clipId", json::Value::integer(row.clipId));
            auto r = exec("midi.get_clip", p);
            if (r.ok) {
                for (const auto& n : r.result.find("notes")->asArray()) {
                    int64_t rel = n.find("startTick")->asInt();
                    if (rel < 0 || rel >= patTicks) continue;
                    int step = static_cast<int>(rel / g_rackStepTicks);
                    if (step < 0 || step >= 64) continue;
                    if (row.stepCount[step] == 0) row.stepVel[step] = static_cast<int>(n.find("velocity")->asInt());
                    if (row.stepCount[step] < 4)
                        row.stepNotes[step][row.stepCount[step]++] = n.find("id")->asInt();
                }
            }
        }
        g_rackRows.push_back(row);
    }
}
static const int kRackHeadW = 190;
static int rackStepAtX(int mx, const RECT& rc, int steps) {
    int avail = std::max(100, static_cast<int>(rc.right) - kRackHeadW - 16);
    int gaps = (steps / 4) * 6;
    int stepW = std::max(4, (avail - gaps) / std::max(1, steps));
    int rel = mx - kRackHeadW;
    for (int s = 0; s < steps; ++s) {
        int sx = s * stepW + (s / 4) * 6;
        if (rel >= sx && rel < sx + stepW) return s;
    }
    return -1;
}
static int rackStepX(int s, const RECT& rc, int steps, int& stepWOut) {
    int avail = std::max(100, static_cast<int>(rc.right) - kRackHeadW - 16);
    int gaps = (steps / 4) * 6;
    int stepW = std::max(4, (avail - gaps) / std::max(1, steps));
    stepWOut = stepW;
    return kRackHeadW + s * stepW + (s / 4) * 6;
}

static LRESULT CALLBACK rackWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    const int rowH = 38;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC scrDc = BeginPaint(hwnd, &ps);
        RECT rcSafe; GetClientRect(hwnd, &rcSafe);
        DoubleBuffer dbuf;
        dbuf.begin(scrDc, rcSafe);
        HDC hdc = dbuf.mem;
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH bg = CreateSolidBrush(pal().bg);
        FillRect(hdc, &rc, bg);
        DeleteObject(bg);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, pal().text);
        HFONT oldF = g_fontBold ? static_cast<HFONT>(SelectObject(hdc, g_fontBold)) : nullptr;
        { const char* t = "CHANNEL RACK  -  clic: paso on/off | clic derecho: velocidad | cabecera der.: preset."; TextOutA(hdc, 12, 8, t, static_cast<int>(std::strlen(t))); }
        if (oldF && g_font) SelectObject(hdc, g_font);
        int steps = rackSteps();
        int stepW = 0;
        for (int s = 0; s < steps; ++s) {
            if (steps > 16 && (s % 4) != 0) continue;
            int sx = rackStepX(s, rc, steps, stepW);
            char nb[8];
            std::snprintf(nb, sizeof(nb), "%d", s + 1);
            TextOutA(hdc, sx + stepW / 2 - 3, 26, nb, static_cast<int>(std::strlen(nb)));
        }
        TextOutA(hdc, 12, 26, "Canal", 5);
        for (size_t i = 0; i < g_rackRows.size(); ++i) {
            const auto& row = g_rackRows[i];
            int y0 = 44 + static_cast<int>(i) * rowH;
            if (y0 + rowH > rc.bottom) break;
            COLORREF tc = trackColor(row.trackIdx);
            bool sel = row.trackId == g_selTrack;
            RECT hr{8, y0 + 2, kRackHeadW - 8, y0 + rowH - 4};
            roundRectFill(hdc, hr, 6, sel ? blendColor(pal().panel, tc, 0.22) : pal().panel, sel ? tc : pal().grid, sel ? 2 : 1);
            RECT stripe{12, y0 + 8, 20, y0 + rowH - 10};
            roundRectFill(hdc, stripe, 3, tc, tc, 1);
            TextOutA(hdc, 28, y0 + 11, row.name.c_str(), static_cast<int>(row.name.size()));
            if (row.clipId == 0) TextOutA(hdc, 28, y0 + 24, "(sin clip)", 10);
            const TrackInfo* ti2 = trackInfoById(row.trackId);
            if (ti2 && !ti2->instrument.empty() && g_fontTiny) {
                HFONT ot = static_cast<HFONT>(SelectObject(hdc, g_fontTiny));
                SetTextColor(hdc, pal().sel);
                std::string ins = ti2->instrument.substr(0, 12);
                TextOutA(hdc, kRackHeadW - 14 - static_cast<int>(ins.size()) * 6, y0 + 24, ins.c_str(), static_cast<int>(ins.size()));
                SetTextColor(hdc, pal().text);
                SelectObject(hdc, ot);
            }
            int playStep = -1;
            if (row.clipId != 0) {
                for (const auto& c : g_clips) {
                    if (c.id == row.clipId) {
                        int64_t rel = g_posTick - c.start;
                        if (rel >= 0) playStep = static_cast<int>((rel / g_rackStepTicks) % steps);
                        break;
                    }
                }
            }
            for (int s = 0; s < steps; ++s) {
                int sx = rackStepX(s, rc, steps, stepW);
                RECT sr{sx + 1, y0 + 5, sx + stepW - 1, y0 + rowH - 7};
                bool active = row.stepCount[s] > 0;
                COLORREF fill = active ? blendColor(tc, RGB(255, 255, 255),
                                                    static_cast<double>(row.stepVel[s]) / 127.0 * 0.30)
                                       : blendColor(pal().panel, RGB(0, 0, 0), 0.3);
                COLORREF pen = (s == playStep) ? pal().sel : pal().grid;
                roundRectFill(hdc, sr, 5, fill, pen, s == playStep ? 2 : 1);
                if (active) {
                    RECT inner{sr.left + 3, sr.top + 3, sr.right - 3, sr.bottom - 3};
                    roundRectFill(hdc, inner, 4, blendColor(tc, RGB(255, 255, 255), 0.35), tc, 1);
                }
            }
        }
        if (g_rackRows.empty()) {
            const char* t = "Sin canales MIDI. Crea una pista MIDI en Arrangement.";
            TextOutA(hdc, 12, 60, t, static_cast<int>(std::strlen(t)));
        }
        if (oldF) SelectObject(hdc, oldF);
        { if (dbuf.active) dbuf.blit(scrDc); } EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        int row = (my - 44) / rowH;
        if (row < 0 || row >= static_cast<int>(g_rackRows.size())) return 0;
        RackRow& r = g_rackRows[static_cast<size_t>(row)];
        g_selTrack = r.trackId;
        if (mx < kRackHeadW) {
            if (msg == WM_LBUTTONDOWN && mx > kRackHeadW - 64) {
                const TrackInfo* ti2 = trackInfoById(r.trackId);
                std::string cur = ti2 ? ti2->instrument : "";
                if (cur == "sine" || cur == "saw" || cur == "square") {
                    std::string nxt = (cur == "sine") ? "saw" : (cur == "saw" ? "square" : "sine");
                    auto p = obj();
                    p.set("trackId", json::Value::integer(r.trackId));
                    p.set("preset", json::Value::str(nxt));
                    auto rr = exec("instrument.set_synth", p);
                    setStatus(rr.ok ? ("Preset de " + r.name + ": " + nxt) : std::string("Error: ") + rr.error.code);
                    refreshTracks();
                } else setStatus("Preset: sintetizador interno para este canal (usa el Browser para plugins)");
            }
            refreshTracks();
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        int steps = rackSteps();
        int step = rackStepAtX(mx, rc, steps);
        if (step < 0) return 0;
        if (r.clipId == 0) {
            auto cp = obj();
            cp.set("trackId", json::Value::integer(r.trackId));
            cp.set("lengthTicks", json::Value::integer(rackPatternTicks()));
            auto cr = exec("midi.create_clip", cp);
            if (!cr.ok) { setStatus(std::string("Error: ") + cr.error.code); return 0; }
            r.clipId = cr.result.find("id")->asInt();
            refreshClipsCache();
        }
        if (msg == WM_RBUTTONDOWN) {
            if (r.stepCount[step] > 0) {
                int cur = r.stepVel[step];
                int nxt = cur > 110 ? 64 : (cur > 80 ? 127 : 100);
                for (int k = 0; k < r.stepCount[step]; ++k) {
                    auto p = obj();
                    p.set("trackId", json::Value::integer(r.trackId));
                    p.set("clipId", json::Value::integer(r.clipId));
                    p.set("noteId", json::Value::integer(r.stepNotes[step][k]));
                    p.set("velocity", json::Value::integer(nxt));
                    exec("midi.update_note", p);
                }
                setStatus("Paso " + std::to_string(step + 1) + " velocidad " + std::to_string(nxt) + " en " + r.name);
                refreshRackCache();
                InvalidateRect(hwnd, nullptr, TRUE);
            }
            return 0;
        }
        if (r.stepCount[step] > 0) {
            for (int k = 0; k < r.stepCount[step]; ++k) {
                auto p = obj();
                p.set("trackId", json::Value::integer(r.trackId));
                p.set("clipId", json::Value::integer(r.clipId));
                p.set("noteId", json::Value::integer(r.stepNotes[step][k]));
                exec("midi.delete_note", p);
            }
            setStatus("Paso " + std::to_string(step + 1) + " desactivado en " + r.name);
        } else {
            int64_t need = static_cast<int64_t>(step + 1) * g_rackStepTicks;
            int64_t clipLen = 0;
            for (const auto& c : g_clips)
                if (c.id == r.clipId) clipLen = c.len;
            if (clipLen < need) {
                auto rp = obj();
                rp.set("trackId", json::Value::integer(r.trackId));
                rp.set("clipId", json::Value::integer(r.clipId));
                rp.set("kind", json::Value::str("midi"));
                rp.set("newLengthTicks", json::Value::integer(rackPatternTicks()));
                exec("clip.resize", rp);
                refreshClipsCache();
            }
            auto p = obj();
            p.set("trackId", json::Value::integer(r.trackId));
            p.set("clipId", json::Value::integer(r.clipId));
            p.set("pitch", json::Value::integer(60));
            p.set("startTick", json::Value::integer(static_cast<int64_t>(step) * g_rackStepTicks));
            p.set("lengthTicks", json::Value::integer(std::max<int64_t>(60, g_rackStepTicks - 10)));
            p.set("velocity", json::Value::integer(100));
            auto ar = exec("midi.add_note", p);
            setStatus(ar.ok ? ("Paso " + std::to_string(step + 1) + " activado en " + r.name)
                            : std::string("Error: ") + ar.error.code);
        }
        refreshRackCache();
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

// ---------------- Automation ----------------
static int64_t g_autoDragPoint = 0;
static bool g_autoDragging = false;
static void autoRangeFor(const json::Value& lane, double& lo, double& hi) {
    std::string target = lane.find("target") ? lane.find("target")->asString() : "gainDb";
    double absLo = -60, absHi = 6;
    if (target == "pan") { absLo = -1; absHi = 1; }
    else if (target == "fxParam") { absLo = 0; absHi = 1; }
    else if (target == "masterGainDb" || target == "sendDb") { absLo = -60; absHi = 12; }
    lo = absLo;
    hi = absHi;
    if (!lane.find("points") || lane.find("points")->asArray().empty()) return;
    double mn = 1e30, mx = -1e30;
    for (const auto& pt : lane.find("points")->asArray()) {
        double v = pt.find("value")->asDouble();
        mn = std::min(mn, v);
        mx = std::max(mx, v);
    }
    double span = mx - mn;
    double full = absHi - absLo;
    if (span < full * 0.5) {
        double pad = std::max(span * 0.4, full * 0.04);
        lo = std::max(absLo, mn - pad);
        hi = std::min(absHi, mx + pad);
        if (hi - lo < full * 0.06) { lo = std::max(absLo, lo - full * 0.03); hi = std::min(absHi, hi + full * 0.03); }
    }
}
static bool g_autoSnapOn = true;
struct AutoPointSnap { int64_t id = 0, tick = 0; double value = 0; std::string curve = "linear"; };
static std::set<int64_t> g_selAutoPoints;
static std::vector<AutoPointSnap> g_autoDragSet;
static std::vector<AutoPointSnap> g_autoClipboard;
static LRESULT CALLBACK autoWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC scrDc = BeginPaint(hwnd, &ps);
        RECT rcSafe; GetClientRect(hwnd, &rcSafe);
        DoubleBuffer dbuf;
        dbuf.begin(scrDc, rcSafe);
        HDC hdc = dbuf.mem;
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH bg = CreateSolidBrush(pal().bg);
        FillRect(hdc, &rc, bg);
        DeleteObject(bg);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, pal().text);
        if (g_selLaneIdx < 0 || g_selLaneIdx >= static_cast<int>(g_autoLanes.asArray().size())) {
            TextOutA(hdc, 16, 16, "Selecciona o crea una lane (boton Nueva lane).", 45);
            { if (dbuf.active) dbuf.blit(scrDc); } EndPaint(hwnd, &ps);
            return 0;
        }
        const auto& lane = g_autoLanes.asArray()[static_cast<size_t>(g_selLaneIdx)];
        std::string target = lane.find("target")->asString();
        double lo = -60, hi = 6;
        autoRangeFor(lane, lo, hi);
        int64_t maxTick = 3840;
        for (const auto& pt : lane.find("points")->asArray())
            maxTick = std::max(maxTick, pt.find("tick")->asInt());
        auto tx = [&](int64_t t) { return static_cast<int>(20 + static_cast<double>(t) / static_cast<double>(maxTick) * (rc.right - 40)); };
        auto vy = [&](double v) { return static_cast<int>(20 + (1.0 - (v - lo) / (hi - lo)) * (rc.bottom - 40)); };
        HPEN grid = CreatePen(PS_SOLID, 1, pal().grid);
        HPEN ol = static_cast<HPEN>(SelectObject(hdc, grid));
        for (int g = 0; g <= 4; ++g) {
            int y = 20 + g * (rc.bottom - 40) / 4;
            MoveToEx(hdc, 20, y, nullptr);
            LineTo(hdc, rc.right - 20, y);
        }
        SelectObject(hdc, ol);
        DeleteObject(grid);
        // Curva
        HPEN pen = CreatePen(PS_SOLID, 2, pal().accent);
        HPEN op = static_cast<HPEN>(SelectObject(hdc, pen));
        bool first = true;
        int prevX = 0, prevY = 0;
        for (const auto& pt : lane.find("points")->asArray()) {
            int x = tx(pt.find("tick")->asInt());
            int y = vy(pt.find("value")->asDouble());
            if (!first) { MoveToEx(hdc, prevX, prevY, nullptr); LineTo(hdc, x, y); }
            first = false;
            prevX = x; prevY = y;
        }
        SelectObject(hdc, op);
        DeleteObject(pen);
        for (const auto& pt : lane.find("points")->asArray()) {
            int x = tx(pt.find("tick")->asInt());
            int y = vy(pt.find("value")->asDouble());
            int64_t pid = pt.find("id")->asInt();
            bool psel = g_selAutoPoints.count(pid) != 0 || pid == g_autoDragPoint;
            HBRUSH br = CreateSolidBrush(psel ? pal().accent : pal().panel);
            HPEN pp3 = CreatePen(PS_SOLID, 1, psel ? RGB(255, 255, 255) : pal().accent);
            HBRUSH obr = static_cast<HBRUSH>(SelectObject(hdc, br));
            HPEN opr = static_cast<HPEN>(SelectObject(hdc, pp3));
            Ellipse(hdc, x - 6, y - 6, x + 6, y + 6);
            SelectObject(hdc, obr);
            SelectObject(hdc, opr);
            DeleteObject(br);
            DeleteObject(pp3);
        }
        // Playhead sincronizado con el transporte
        {
            int px2 = tx(g_posTick);
            if (px2 >= 20 && px2 <= rc.right - 20) {
                HPEN ph2 = CreatePen(PS_SOLID, 2, pal().danger);
                HPEN oph2 = static_cast<HPEN>(SelectObject(hdc, ph2));
                MoveToEx(hdc, px2, 20, nullptr);
                LineTo(hdc, px2, rc.bottom - 20);
                SelectObject(hdc, oph2);
                DeleteObject(ph2);
            }
        }
        char label[128];
        std::snprintf(label, sizeof(label), "lane %s (tick 0..%lld)", target.c_str(), static_cast<long long>(maxTick));
        TextOutA(hdc, 20, 4, label, static_cast<int>(std::strlen(label)));
        { if (dbuf.active) dbuf.blit(scrDc); } EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN) {
        if (g_selLaneIdx < 0 || g_selLaneIdx >= static_cast<int>(g_autoLanes.asArray().size())) return 0;
        const auto& lane = g_autoLanes.asArray()[static_cast<size_t>(g_selLaneIdx)];
        std::string target = lane.find("target")->asString();
        double lo = -60, hi = 6;
        autoRangeFor(lane, lo, hi);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        int64_t maxTick = 3840;
        for (const auto& pt : lane.find("points")->asArray())
            maxTick = std::max(maxTick, pt.find("tick")->asInt());
        auto tx = [&](int64_t t) { return static_cast<int>(20 + static_cast<double>(t) / static_cast<double>(maxTick) * (rc.right - 40)); };
        auto vy = [&](double v) { return static_cast<int>(20 + (1.0 - (v - lo) / (hi - lo)) * (rc.bottom - 40)); };
        // hit en punto existente?
        for (const auto& pt : lane.find("points")->asArray()) {
            int x = tx(pt.find("tick")->asInt());
            int y = vy(pt.find("value")->asDouble());
            if (std::abs(mx - x) <= 8 && std::abs(my - y) <= 8) {
                if (msg == WM_RBUTTONDOWN) {
                    auto p = obj();
                    p.set("laneId", json::Value::integer(lane.find("id")->asInt()));
                    p.set("pointId", json::Value::integer(pt.find("id")->asInt()));
                    auto r = exec("automation.delete_point", p);
                    setStatus(r.ok ? "Punto eliminado" : std::string("Error: ") + r.error.code);
                    refreshAutomation();
                } else {
                    int64_t pid = pt.find("id")->asInt();
                    if (GetKeyState(VK_CONTROL) & 0x8000) {
                        if (g_selAutoPoints.count(pid)) g_selAutoPoints.erase(pid);
                        else g_selAutoPoints.insert(pid);
                        g_autoDragPoint = pid;
                        InvalidateRect(hwnd, nullptr, TRUE);
                        return 0;
                    }
                    if (!g_selAutoPoints.count(pid)) {
                        g_selAutoPoints.clear();
                        g_selAutoPoints.insert(pid);
                    }
                    g_autoDragPoint = pid;
                    g_autoDragging = true;
                    g_autoDragSet.clear();
                    for (const auto& q : lane.find("points")->asArray()) {
                        int64_t qid = q.find("id")->asInt();
                        if (g_selAutoPoints.count(qid))
                            g_autoDragSet.push_back({qid, q.find("tick")->asInt(), q.find("value")->asDouble(),
                                                     q.find("curve") ? q.find("curve")->asString() : std::string("linear")});
                    }
                    {
                        char pbuf[96];
                        std::snprintf(pbuf, sizeof(pbuf), "Punto tick %lld valor %.3f", static_cast<long long>(pt.find("tick")->asInt()),
                                      pt.find("value")->asDouble());
                        setStatus(pbuf);
                    }
                    SetCapture(hwnd);
                }
                return 0;
            }
        }
        if (msg == WM_RBUTTONDOWN) return 0;
        // Crear punto
        int64_t tick = static_cast<int64_t>(static_cast<double>(mx - 20) / std::max(1, static_cast<int>(rc.right - 40)) * static_cast<double>(maxTick));
        tick = std::max<int64_t>(0, g_autoSnapOn ? (tick / 480) * 480 : tick);
        double v = hi - (static_cast<double>(my - 20) / std::max(1, static_cast<int>(rc.bottom - 40))) * (hi - lo);
        v = std::max(lo, std::min(hi, v));
        auto p = obj();
        p.set("laneId", json::Value::integer(lane.find("id")->asInt()));
        p.set("tick", json::Value::integer(tick));
        p.set("value", json::Value::number(v));
        auto r = exec("automation.add_point", p);
        setStatus(r.ok ? "Punto de automatizacion creado" : std::string("Error: ") + r.error.code + " " + r.error.message);
        refreshAutomation();
        return 0;
    }
    if (msg == WM_MOUSEMOVE && g_autoDragging) { InvalidateRect(hwnd, nullptr, TRUE); return 0; }
    if (msg == WM_KEYDOWN && wp == VK_DELETE) {
        std::set<int64_t> targets = g_selAutoPoints;
        if (targets.empty() && g_autoDragPoint != 0) targets.insert(g_autoDragPoint);
        if (g_selLaneIdx >= 0 && g_selLaneIdx < static_cast<int>(g_autoLanes.asArray().size())) {
            const auto& lane = g_autoLanes.asArray()[static_cast<size_t>(g_selLaneIdx)];
            int deleted = 0;
            for (int64_t pid : targets) {
                auto p = obj();
                p.set("laneId", json::Value::integer(lane.find("id")->asInt()));
                p.set("pointId", json::Value::integer(pid));
                if (exec("automation.delete_point", p).ok) ++deleted;
            }
            g_selAutoPoints.clear();
            setStatus("Puntos eliminados: " + std::to_string(deleted));
            refreshAutomation();
        }
        return 0;
    }
    if (msg == WM_LBUTTONUP && g_autoDragging) {
        g_autoDragging = false;
        ReleaseCapture();
        if (g_selLaneIdx < 0 || g_selLaneIdx >= static_cast<int>(g_autoLanes.asArray().size())) return 0;
        const auto& lane = g_autoLanes.asArray()[static_cast<size_t>(g_selLaneIdx)];
        std::string target = lane.find("target")->asString();
        double lo = -60, hi = 6;
        autoRangeFor(lane, lo, hi);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        int64_t maxTick = 3840;
        for (const auto& pt : lane.find("points")->asArray())
            maxTick = std::max(maxTick, pt.find("tick")->asInt());
        int64_t tick = static_cast<int64_t>(static_cast<double>(mx - 20) / std::max(1, static_cast<int>(rc.right - 40)) * static_cast<double>(maxTick));
        tick = std::max<int64_t>(0, g_autoSnapOn ? (tick / 480) * 480 : tick);
        double v = hi - (static_cast<double>(my - 20) / std::max(1, static_cast<int>(rc.bottom - 40))) * (hi - lo);
        v = std::max(lo, std::min(hi, v));
        const AutoPointSnap* primary = nullptr;
        for (const auto& ref : g_autoDragSet)
            if (ref.id == g_autoDragPoint) primary = &ref;
        int moved = 0;
        if (primary) {
            int64_t dTick = tick - primary->tick;
            double dVal = v - primary->value;
            for (const auto& ref : g_autoDragSet) {
                int64_t nt = std::max<int64_t>(0, ref.tick + dTick);
                if (g_autoSnapOn) nt = (nt / 480) * 480;
                double nv = std::max(lo, std::min(hi, ref.value + dVal));
                auto p = obj();
                p.set("laneId", json::Value::integer(lane.find("id")->asInt()));
                p.set("pointId", json::Value::integer(ref.id));
                p.set("tick", json::Value::integer(nt));
                p.set("value", json::Value::number(nv));
                if (exec("automation.update_point", p).ok) ++moved;
            }
            char pbuf[128];
            std::snprintf(pbuf, sizeof(pbuf), "%d puntos movidos (tick %lld valor %.3f)", moved,
                          static_cast<long long>(tick), v);
            setStatus(pbuf);
        }
        refreshAutomation();
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

// ---------------- IDs de control ----------------
enum {
    IDC_PLAY = 1001, IDC_STOP, IDC_RECORD, IDC_ADDTRACK, IDC_SAVE, IDC_LOAD, IDC_RENDER, IDC_EDITOR, IDC_SETTINGS,
    IDC_TRACKS, IDC_CLIPS,
    IDC_TAB0 = 1100, IDC_TAB1, IDC_TAB2, IDC_TAB3, IDC_TAB4, IDC_TAB5, IDC_TAB6,
    IDC_SCANPLUGINS, IDC_BROWSERLIST, IDC_INSINST, IDC_INSFx, IDC_IDXINFRA,
    IDC_AUTOLANES, IDC_NEWLANE,
    IDC_LEARNLIST, IDC_LEARNSTART, IDC_LEARNCHECK, IDC_LEARNSKIP, IDC_LEARNRESET, IDC_LEARNPAUSE,
    IDC_TUTORQ, IDC_TUTORASK, IDC_TUTORAPPLY, IDC_TUTORA,
    IDC_SAMPLES,
    IDC_ZOOMIN, IDC_ZOOMOUT, IDC_ZOOMFIT, IDC_SNAP,
    IDC_DUPCLIP, IDC_DELCLIP, IDC_MARKER, IDC_ROWDN, IDC_ROWUP,
    IDC_TOOL_DRAW, IDC_TOOL_SELECT, IDC_TOOL_ERASE, IDC_QUANTIZE, IDC_SCALE, IDC_ROLLSNAP,
    IDC_DUPNOTE, IDC_UNDO, IDC_REDO, IDC_RZOOMIN, IDC_RZOOMOUT, IDC_RVDN, IDC_RVUP,
    IDC_RACKRES, IDC_RACKPAT, IDC_RACKSWING, IDC_RACKVAR, IDC_RACKDUP,
    IDC_BRCAT_PLUGINS, IDC_BRCAT_SAMPLES, IDC_BRCAT_FAVS, IDC_BRCAT_RECENT,
    IDC_BRSEARCH, IDC_PREVIEW, IDC_FAVBR, IDC_BRINFO,
    IDC_NEWMASTERLANE, IDC_NEWSENDLANE, IDC_AUTOSNAP, IDC_AUTOCURVE, IDC_AUTODUP,
    IDC_AUTOCOPY, IDC_AUTOPASTE, IDC_AUNDO, IDC_AREDO,
    IDC_LEARNSTEP
};

struct WsVisibilityCtx {
    int active;
};
static BOOL CALLBACK wsEnumProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<WsVisibilityCtx*>(lp);
    int id = GetDlgCtrlID(hwnd);
    int wsOfControl = -1;
    // Sidebar (browser + listas) siempre visible: sin ws asignado.
    if (id == IDC_ZOOMIN || id == IDC_ZOOMOUT || id == IDC_ZOOMFIT || id == IDC_SNAP ||
        id == IDC_DUPCLIP || id == IDC_DELCLIP || id == IDC_MARKER || id == IDC_ROWDN || id == IDC_ROWUP ||
        hwnd == g_arrCanvas || hwnd == g_arrHint) wsOfControl = 0;
    else if (id == IDC_RACKRES || id == IDC_RACKPAT || id == IDC_RACKSWING || id == IDC_RACKVAR ||
             id == IDC_RACKDUP || hwnd == g_rackCanvas) wsOfControl = 1;
    else if (id == IDC_TOOL_DRAW || id == IDC_TOOL_SELECT || id == IDC_TOOL_ERASE || id == IDC_QUANTIZE ||
             id == IDC_SCALE || id == IDC_ROLLSNAP || id == IDC_DUPNOTE || id == IDC_UNDO || id == IDC_REDO ||
             id == IDC_RZOOMIN || id == IDC_RZOOMOUT || id == IDC_RVDN || id == IDC_RVUP ||
             hwnd == g_roll) wsOfControl = 2;
    else if (hwnd == g_mixCanvas) wsOfControl = 3;
    else if (id == IDC_AUTOLANES || id == IDC_NEWLANE || hwnd == g_autoCanvas ||
             id == IDC_NEWMASTERLANE || id == IDC_NEWSENDLANE || id == IDC_AUTOSNAP || id == IDC_AUTOCURVE ||
             id == IDC_AUTODUP || id == IDC_AUTOCOPY || id == IDC_AUTOPASTE || id == IDC_AUNDO || id == IDC_AREDO) wsOfControl = 4;
    else if (id == IDC_LEARNLIST || id == IDC_LEARNSTART || id == IDC_LEARNCHECK || id == IDC_LEARNPAUSE ||
             id == IDC_LEARNSKIP || id == IDC_LEARNRESET || id == IDC_TUTORQ || id == IDC_TUTORASK ||
             id == IDC_TUTORAPPLY || id == IDC_TUTORA || hwnd == g_learnStep || hwnd == g_tutorLbl || hwnd == g_learnProgress) wsOfControl = 5;
    if (wsOfControl >= 0) ShowWindow(hwnd, wsOfControl == ctx->active ? SW_SHOW : SW_HIDE);
    return TRUE;
}

static void setWorkspace(int idx) {
    g_wsActive = idx;
    for (int i = 0; i < 6; ++i) {
        if (g_tabs[i]) {
            bool on = i == idx;
            SendMessageA(g_tabs[i], BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
            InvalidateRect(g_tabs[i], nullptr, FALSE);
        }
    }
    WsVisibilityCtx ctx{idx};
    if (g_main) EnumChildWindows(g_main, wsEnumProc, reinterpret_cast<LPARAM>(&ctx));
    if (idx == 0) { refreshTracks(); refreshClipsCache(); refreshMarkers(); }
    if (idx == 1) { refreshTracks(); refreshClipsCache(); refreshRackCache(); if (g_rackCanvas) InvalidateRect(g_rackCanvas, nullptr, TRUE); }
    if (idx == 2 && g_roll) InvalidateRect(g_roll, nullptr, TRUE);
    if (idx == 3) { refreshTracks(); refreshMixerInfo(); if (g_mixCanvas) InvalidateRect(g_mixCanvas, nullptr, TRUE); }
    if (idx == 4) refreshAutomation();
}

// ---------------- Diálogos (Ajustes / Bienvenida) ----------------
static HWND g_settingsWin = nullptr;
static HWND g_welcomeWin = nullptr;
static HWND g_setTempo = nullptr;

static LRESULT CALLBACK settingsProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CREATE) {
        CreateWindowA("STATIC", "Tempo (BPM):", WS_CHILD | WS_VISIBLE, 16, 18, 110, 22, hwnd, nullptr, nullptr, nullptr);
        g_setTempo = CreateWindowA("EDIT", "120", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_NUMBER, 140, 16, 70, 24, hwnd, nullptr, nullptr, nullptr);
        CreateWindowA("STATIC", "Atajos: Espacio = reproducir/parar - Supr = borrar nota/punto", WS_CHILD | WS_VISIBLE, 16, 56, 360, 22, hwnd, nullptr, nullptr, nullptr);
        CreateWindowA("BUTTON", "Aplicar", WS_CHILD | WS_VISIBLE, 220, 96, 90, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(3001)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Cerrar", WS_CHILD | WS_VISIBLE, 320, 96, 90, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(3002)), nullptr, nullptr);
        auto tr = exec("transport.get", obj());
        if (tr.ok && g_setTempo) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%g", tr.result.find("tempoBpm")->asDouble());
            SetWindowTextA(g_setTempo, buf);
        }
        return 0;
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == 3001) {
            char buf[64] = {};
            if (g_setTempo) GetWindowTextA(g_setTempo, buf, sizeof(buf));
            double bpm = std::atof(buf);
            if (bpm >= 20 && bpm <= 300) {
                auto p = obj();
                p.set("bpm", json::Value::number(bpm));
                auto r = exec("transport.set_tempo", p);
                setStatus(r.ok ? "Tempo actualizado" : std::string("Error: ") + r.error.code);
            }
            DestroyWindow(hwnd);
            g_settingsWin = nullptr;
            return 0;
        }
        if (id == 3002) { DestroyWindow(hwnd); g_settingsWin = nullptr; return 0; }
    }
    if (msg == WM_CLOSE) { DestroyWindow(hwnd); g_settingsWin = nullptr; return 0; }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK welcomeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CREATE) {
        CreateWindowA("STATIC", "Bienvenido a DAWAI: produccion musical con IA de primera clase.", WS_CHILD | WS_VISIBLE, 16, 14, 430, 22, hwnd, nullptr, nullptr, nullptr);
        CreateWindowA("STATIC", "Puedes aprender con tutoriales interactivos paso a paso, o saltarlo y explorar.", WS_CHILD | WS_VISIBLE, 16, 40, 430, 22, hwnd, nullptr, nullptr, nullptr);
        CreateWindowA("STATIC", "La IA puede hacer todo lo que hace la interfaz (MCP/API/SDK).", WS_CHILD | WS_VISIBLE, 16, 66, 430, 22, hwnd, nullptr, nullptr, nullptr);
        CreateWindowA("BUTTON", "Empezar tutorial", WS_CHILD | WS_VISIBLE, 16, 104, 140, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(4001)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Omitir", WS_CHILD | WS_VISIBLE, 166, 104, 100, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(4002)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Mas tarde", WS_CHILD | WS_VISIBLE, 276, 104, 100, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(4003)), nullptr, nullptr);
        {
            std::string dev = g_d.transport.deviceName ? g_d.transport.deviceName() : std::string();
            std::string txt = dev.empty() ? "Audio: sin dispositivo (modo silencioso)" : ("Audio: " + dev);
            CreateWindowA("STATIC", txt.c_str(), WS_CHILD | WS_VISIBLE, 16, 142, 430, 18, hwnd, nullptr, nullptr, nullptr);
        }
        return 0;
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == 4001) {
            exec("learn.start", [] { auto p = obj(); p.set("lessonId", json::Value::str("first_production")); return p; }());
            setWorkspace(5);
        } else if (id == 4002) {
            exec("learn.start", [] { auto p = obj(); p.set("lessonId", json::Value::str("first_production")); return p; }());
            exec("learn.skip", obj());
        }
        DestroyWindow(hwnd);
        g_welcomeWin = nullptr;
        setStatus("Asistente de bienvenida cerrado");
        return 0;
    }
    if (msg == WM_CLOSE) { DestroyWindow(hwnd); g_welcomeWin = nullptr; return 0; }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

// Medidor MASTER de la barra superior (maximo de picos por pista, en vivo).
static LRESULT CALLBACK masterMeterProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC scrDc = BeginPaint(hwnd, &ps);
        RECT rcSafe; GetClientRect(hwnd, &rcSafe);
        DoubleBuffer dbuf;
        dbuf.begin(scrDc, rcSafe);
        HDC dc = dbuf.mem;
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH bg = CreateSolidBrush(RGB(10, 10, 14));
        FillRect(dc, &rc, bg);
        DeleteObject(bg);
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(90, 90, 105));
        HPEN old = static_cast<HPEN>(SelectObject(dc, pen));
        HBRUSH hollow = static_cast<HBRUSH>(GetStockObject(NULL_BRUSH));
        HBRUSH ob = static_cast<HBRUSH>(SelectObject(dc, hollow));
        Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
        SelectObject(dc, ob);
        SelectObject(dc, old);
        DeleteObject(pen);
        HFONT of = g_fontTiny ? static_cast<HFONT>(SelectObject(dc, g_fontTiny)) : nullptr;
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(180, 184, 196));
        const char* tl = "MASTER";
        TextOutA(dc, 5, 9, tl, 6);
        float peak = 0.0f;
        for (float v : g_meterPeaks) peak = std::max(peak, v);
        double db = peak > 1e-6f ? 20.0 * std::log10(static_cast<double>(peak)) : -60.0;
        int lit = static_cast<int>(std::max(0.0, std::min(48.0, db + 48.0)) / 48.0 * 18.0);
        int mx0 = 48, mx1 = std::max(mx0 + 10, static_cast<int>(rc.right) - 6);
        int segW = std::max(2, (mx1 - mx0) / 18);
        for (int sgi = 0; sgi < 18; ++sgi) {
            COLORREF cOn = sgi < 13 ? RGB(60, 205, 95) : (sgi < 16 ? RGB(245, 200, 60) : RGB(240, 80, 80));
            COLORREF c = (sgi < lit) ? cOn : RGB(42, 44, 54);
            HBRUSH bb = CreateSolidBrush(c);
            RECT sr{mx0 + sgi * segW + 1, 8, mx0 + (sgi + 1) * segW - 1, static_cast<int>(rc.bottom) - 8};
            if (sr.right > sr.left) FillRect(dc, &sr, bb);
            DeleteObject(bb);
        }
        SetTextColor(dc, pal().text);
        if (of) SelectObject(dc, of);
        { if (dbuf.active) dbuf.blit(scrDc); } EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

// Pantalla LCD del transporte (inserto oscuro, texto mono naranja).
static LRESULT CALLBACK lcdProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC scrDc = BeginPaint(hwnd, &ps);
        RECT rcSafe; GetClientRect(hwnd, &rcSafe);
        DoubleBuffer dbuf;
        dbuf.begin(scrDc, rcSafe);
        HDC dc = dbuf.mem;
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH bg = CreateSolidBrush(RGB(10, 10, 14));
        FillRect(dc, &rc, bg);
        DeleteObject(bg);
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(90, 90, 105));
        HPEN old = static_cast<HPEN>(SelectObject(dc, pen));
        HBRUSH hollow = static_cast<HBRUSH>(GetStockObject(NULL_BRUSH));
        HBRUSH ob = static_cast<HBRUSH>(SelectObject(dc, hollow));
        Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
        SelectObject(dc, ob);
        SelectObject(dc, old);
        DeleteObject(pen);
        static HFONT lcdFont = CreateFontA(-15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                           FIXED_PITCH | FF_MODERN, "Consolas");
        HFONT of = static_cast<HFONT>(SelectObject(dc, lcdFont));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 160, 60));
        if (hwnd == g_tempoLcd) {
            TextOutA(dc, 8, 6, g_tempoText.c_str(), static_cast<int>(g_tempoText.size()));
        } else {
            TextOutA(dc, 8, 4, g_statusText.c_str(), static_cast<int>(g_statusText.size()));
        }
        SelectObject(dc, of);
        { if (dbuf.active) dbuf.blit(scrDc); } EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static BOOL CALLBACK styleControlsProc(HWND h, LPARAM) {
    char cls[32] = {};
    GetClassNameA(h, cls, sizeof(cls));
    if (_stricmp(cls, "BUTTON") == 0) {
        LONG_PTR st = GetWindowLongPtrA(h, GWL_STYLE);
        SetWindowLongPtrA(h, GWL_STYLE, st | BS_OWNERDRAW);
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        if (g_font) SendMessageA(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    } else if (_stricmp(cls, "LISTBOX") == 0) {
        LONG_PTR st = GetWindowLongPtrA(h, GWL_STYLE);
        SetWindowLongPtrA(h, GWL_STYLE, st | LBS_OWNERDRAWFIXED);
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        SendMessageA(h, LB_SETITEMHEIGHT, 0, 22);
        if (g_font) SendMessageA(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    } else if (_stricmp(cls, "EDIT") == 0) {
        if (g_font) SendMessageA(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    }
    return TRUE;
}

// ---------------- Main ----------------
static LRESULT CALLBACK mainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    static const char* kTabNames[6] = {"Playlist", "Channel Rack", "Piano Roll", "Mixer", "Automation", "Learn"};
    if (msg == WM_CREATE) {
        // Logo (identidad propia, naranja DAWAI)
        g_logo = CreateWindowA("STATIC", "DAWAI", WS_CHILD | WS_VISIBLE, 10, 11, 80, 24, hwnd, nullptr, nullptr, nullptr);
        // Fila 1: transporte y proyecto
        CreateWindowA("BUTTON", "Reproducir", WS_CHILD | WS_VISIBLE, 94, 8, 100, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PLAY)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Parar", WS_CHILD | WS_VISIBLE, 202, 8, 80, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_STOP)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Grabar", WS_CHILD | WS_VISIBLE, 290, 8, 80, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RECORD)), nullptr, nullptr);
        CreateWindowA("BUTTON", "+ Pista MIDI", WS_CHILD | WS_VISIBLE, 378, 8, 110, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ADDTRACK)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Guardar", WS_CHILD | WS_VISIBLE, 496, 8, 84, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SAVE)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Cargar", WS_CHILD | WS_VISIBLE, 588, 8, 84, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LOAD)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Render WAV", WS_CHILD | WS_VISIBLE, 680, 8, 100, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RENDER)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Editor", WS_CHILD | WS_VISIBLE, 788, 8, 76, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_EDITOR)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Ajustes", WS_CHILD | WS_VISIBLE, 872, 8, 84, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SETTINGS)), nullptr, nullptr);
        g_tempoLcd = CreateWindowA("DawLCD", "120 BPM", WS_CHILD | WS_VISIBLE, 964, 8, 150, 28, hwnd, nullptr, nullptr, nullptr);
        g_masterMeter = CreateWindowA("DawMasterMeter", "", WS_CHILD | WS_VISIBLE, 1122, 8, 118, 28, hwnd, nullptr, nullptr, nullptr);
        // Fila 2: pestanas de espacio de trabajo
        for (int i = 0; i < 6; ++i) {
            g_tabs[i] = CreateWindowA("BUTTON", kTabNames[i],
                                      WS_CHILD | WS_VISIBLE | BS_PUSHLIKE, 10 + i * 118, 44, 112, 26, hwnd,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TAB0 + i)), nullptr, nullptr);
        }
        g_status = CreateWindowA("DawLCD", "Listo", WS_CHILD | WS_VISIBLE, 10, 700, 1200, 24, hwnd, nullptr, nullptr, nullptr);

        // Contenedores de workspace (legacy, sin uso visual)
        for (int i = 0; i < 7; ++i) {
            g_ws[i] = CreateWindowA("STATIC", "", WS_CHILD, 0, 78, 1260, 620, hwnd, nullptr, nullptr, nullptr);
        }
        // Sidebar global: Browser profesional + listas de pista/clip (siempre visible)
        g_sidebar = CreateWindowA("STATIC", "", WS_CHILD | WS_VISIBLE | WS_BORDER, 8, 78, 208, 600, hwnd, nullptr, nullptr, nullptr);
        g_lblBrowser = CreateWindowA("STATIC", "BROWSER", WS_CHILD | WS_VISIBLE, 16, 86, 192, 18, hwnd, nullptr, nullptr, nullptr);
        g_brCatBtns[0] = CreateWindowA("BUTTON", "Plugins", WS_CHILD | WS_VISIBLE | BS_PUSHLIKE, 16, 106, 45, 22, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BRCAT_PLUGINS)), nullptr, nullptr);
        g_brCatBtns[1] = CreateWindowA("BUTTON", "Samples", WS_CHILD | WS_VISIBLE | BS_PUSHLIKE, 64, 106, 45, 22, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BRCAT_SAMPLES)), nullptr, nullptr);
        g_brCatBtns[2] = CreateWindowA("BUTTON", "Favs", WS_CHILD | WS_VISIBLE | BS_PUSHLIKE, 112, 106, 45, 22, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BRCAT_FAVS)), nullptr, nullptr);
        g_brCatBtns[3] = CreateWindowA("BUTTON", "Recent", WS_CHILD | WS_VISIBLE | BS_PUSHLIKE, 160, 106, 45, 22, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BRCAT_RECENT)), nullptr, nullptr);
        g_brSearch = CreateWindowA("EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER, 16, 132, 192, 22, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BRSEARCH)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Escanear", WS_CHILD | WS_VISIBLE, 16, 158, 94, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SCANPLUGINS)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Indexar", WS_CHILD | WS_VISIBLE, 114, 158, 94, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SAMPLES)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Insertar instr.", WS_CHILD | WS_VISIBLE, 16, 186, 94, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_INSINST)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Insertar efecto", WS_CHILD | WS_VISIBLE, 114, 186, 94, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_INSFx)), nullptr, nullptr);
        g_browserList = CreateWindowA("LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_BORDER | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, 16, 214, 192, 170, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BROWSERLIST)), nullptr, nullptr);
        g_brInfo = CreateWindowA("EDIT", "(selecciona un elemento del Browser)", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_READONLY, 16, 390, 192, 32, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BRINFO)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Previsualizar", WS_CHILD | WS_VISIBLE, 16, 426, 94, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PREVIEW)), nullptr, nullptr);
        g_favBtn = CreateWindowA("BUTTON", "Favorito", WS_CHILD | WS_VISIBLE | BS_PUSHLIKE, 114, 426, 94, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_FAVBR)), nullptr, nullptr);
        g_lblTrack = CreateWindowA("STATIC", "PISTA", WS_CHILD | WS_VISIBLE, 16, 456, 192, 16, hwnd, nullptr, nullptr, nullptr);
        g_trackList = CreateWindowA("LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_BORDER | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, 16, 474, 192, 84, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TRACKS)), nullptr, nullptr);
        g_lblClip = CreateWindowA("STATIC", "CLIP", WS_CHILD | WS_VISIBLE, 16, 562, 192, 16, hwnd, nullptr, nullptr, nullptr);
        g_clipList = CreateWindowA("LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_BORDER | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, 16, 580, 192, 74, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CLIPS)), nullptr, nullptr);
        // Playlist: barra de zoom/snap + lienzo
        CreateWindowA("BUTTON", "-", WS_CHILD | WS_VISIBLE, kContentX, 76, 28, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ZOOMOUT)), nullptr, nullptr);
        CreateWindowA("BUTTON", "+", WS_CHILD | WS_VISIBLE, kContentX + 32, 76, 28, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ZOOMIN)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Ajustar", WS_CHILD | WS_VISIBLE, kContentX + 64, 76, 80, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ZOOMFIT)), nullptr, nullptr);
        g_snapBtn = CreateWindowA("BUTTON", kArrSnapNames[g_arrSnapIdx], WS_CHILD | WS_VISIBLE, kContentX + 148, 76, 88, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SNAP)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Duplicar", WS_CHILD | WS_VISIBLE, kContentX + 240, 76, 76, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DUPCLIP)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Borrar", WS_CHILD | WS_VISIBLE, kContentX + 320, 76, 64, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DELCLIP)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Marcador", WS_CHILD | WS_VISIBLE, kContentX + 388, 76, 84, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MARKER)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Filas -", WS_CHILD | WS_VISIBLE, kContentX + 476, 76, 56, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ROWDN)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Filas +", WS_CHILD | WS_VISIBLE, kContentX + 536, 76, 56, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ROWUP)), nullptr, nullptr);
        g_arrHint = CreateWindowA("STATIC", "Rueda: desplazar | Mayus+rueda: filas | Ctrl+rueda: zoom", WS_CHILD | WS_VISIBLE, kContentX + 600, 80, 400, 18, hwnd, nullptr, nullptr, nullptr);
        g_arrCanvas = CreateWindowA("DawArrangement", "", WS_CHILD | WS_VISIBLE | WS_BORDER, kContentX, 104, 1020, 480, hwnd, nullptr, nullptr, nullptr);
        // Barra de herramientas del Channel Rack (ws 1)
        g_rackResBtn = CreateWindowA("BUTTON", "Res: 1/16", WS_CHILD | WS_VISIBLE, kContentX, 76, 84, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RACKRES)), nullptr, nullptr);
        g_rackPatBtn = CreateWindowA("BUTTON", "Patron: 1 compas", WS_CHILD | WS_VISIBLE, kContentX + 88, 76, 120, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RACKPAT)), nullptr, nullptr);
        g_rackSwingBtn = CreateWindowA("BUTTON", "Swing: 0%", WS_CHILD | WS_VISIBLE, kContentX + 212, 76, 84, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RACKSWING)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Variar vel.", WS_CHILD | WS_VISIBLE, kContentX + 300, 76, 84, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RACKVAR)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Duplicar patron", WS_CHILD | WS_VISIBLE, kContentX + 388, 76, 116, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RACKDUP)), nullptr, nullptr);
        // Barra de herramientas del Piano Roll (ws 2)
        CreateWindowA("BUTTON", "Dibujar", WS_CHILD | WS_VISIBLE | BS_PUSHLIKE, kContentX, 76, 64, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TOOL_DRAW)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Seleccionar", WS_CHILD | WS_VISIBLE | BS_PUSHLIKE, kContentX + 68, 76, 84, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TOOL_SELECT)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Borrar", WS_CHILD | WS_VISIBLE | BS_PUSHLIKE, kContentX + 156, 76, 56, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TOOL_ERASE)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Cuantizar", WS_CHILD | WS_VISIBLE, kContentX + 216, 76, 76, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_QUANTIZE)), nullptr, nullptr);
        g_scaleBtn = CreateWindowA("BUTTON", "Escala: C mayor", WS_CHILD | WS_VISIBLE, kContentX + 296, 76, 124, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SCALE)), nullptr, nullptr);
        g_rollSnapBtn = CreateWindowA("BUTTON", "Snap 1/16", WS_CHILD | WS_VISIBLE, kContentX + 424, 76, 80, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ROLLSNAP)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Duplicar", WS_CHILD | WS_VISIBLE, kContentX + 508, 76, 68, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DUPNOTE)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Deshacer", WS_CHILD | WS_VISIBLE, kContentX + 580, 76, 72, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_UNDO)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Rehacer", WS_CHILD | WS_VISIBLE, kContentX + 656, 76, 64, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_REDO)), nullptr, nullptr);
        CreateWindowA("BUTTON", "-", WS_CHILD | WS_VISIBLE, kContentX + 724, 76, 28, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RZOOMOUT)), nullptr, nullptr);
        CreateWindowA("BUTTON", "+", WS_CHILD | WS_VISIBLE, kContentX + 756, 76, 28, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RZOOMIN)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Filas -", WS_CHILD | WS_VISIBLE, kContentX + 788, 76, 52, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RVDN)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Filas +", WS_CHILD | WS_VISIBLE, kContentX + 844, 76, 52, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RVUP)), nullptr, nullptr);
        // Barra de herramientas de Automation (ws 4)
        CreateWindowA("BUTTON", "Lane master", WS_CHILD | WS_VISIBLE, kContentX, 76, 96, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_NEWMASTERLANE)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Lane envio", WS_CHILD | WS_VISIBLE, kContentX + 100, 76, 88, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_NEWSENDLANE)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Snap: si", WS_CHILD | WS_VISIBLE, kContentX + 192, 76, 72, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_AUTOSNAP)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Curva: lineal", WS_CHILD | WS_VISIBLE, kContentX + 268, 76, 108, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_AUTOCURVE)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Duplicar pts", WS_CHILD | WS_VISIBLE, kContentX + 380, 76, 92, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_AUTODUP)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Copiar", WS_CHILD | WS_VISIBLE, kContentX + 476, 76, 64, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_AUTOCOPY)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Pegar", WS_CHILD | WS_VISIBLE, kContentX + 544, 76, 64, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_AUTOPASTE)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Deshacer", WS_CHILD | WS_VISIBLE, kContentX + 612, 76, 72, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_AUNDO)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Rehacer", WS_CHILD | WS_VISIBLE, kContentX + 688, 76, 64, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_AREDO)), nullptr, nullptr);
        // Channel Rack
        g_rackCanvas = CreateWindowA("DawChannelRack", "", WS_CHILD | WS_BORDER, kContentX, 104, 1020, 520, hwnd, nullptr, nullptr, nullptr);
        // Piano Roll
        g_roll = CreateWindowA("DawPianoRoll", "", WS_CHILD | WS_BORDER, kContentX, 104, 1020, 520, hwnd, nullptr, nullptr, nullptr);
        // Mixer
        g_mixCanvas = CreateWindowA("DawMixer", "", WS_CHILD | WS_BORDER, kContentX, 88, 1020, 520, hwnd, nullptr, nullptr, nullptr);
        // Automation
        g_autoLaneList = CreateWindowA("LISTBOX", "", WS_CHILD | WS_BORDER | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, kContentX, 104, 230, 200, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_AUTOLANES)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Nueva lane gainDb", WS_CHILD, kContentX, 310, 230, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_NEWLANE)), nullptr, nullptr);
        g_autoCanvas = CreateWindowA("DawAutomation", "", WS_CHILD | WS_BORDER, kContentX + 242, 104, 780, 520, hwnd, nullptr, nullptr, nullptr);
        // Learn + Tutor
        g_learnList = CreateWindowA("LISTBOX", "", WS_CHILD | WS_BORDER | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, kContentX, 88, 300, 150, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LEARNLIST)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Empezar", WS_CHILD, kContentX, 246, 90, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LEARNSTART)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Comprobar paso", WS_CHILD, kContentX + 98, 246, 120, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LEARNCHECK)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Pausar", WS_CHILD, kContentX + 226, 246, 80, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LEARNPAUSE)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Omitir", WS_CHILD, kContentX, 282, 90, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LEARNSKIP)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Reiniciar", WS_CHILD, kContentX + 98, 282, 100, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LEARNRESET)), nullptr, nullptr);
        g_learnStep = CreateWindowA("EDIT", "(sin leccion activa)", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_READONLY, kContentX + 322, 92, 700, 60, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LEARNSTEP)), nullptr, nullptr);
        g_learnProgress = CreateWindowA("STATIC", "", WS_CHILD | WS_VISIBLE, kContentX + 322, 156, 700, 16, hwnd, nullptr, nullptr, nullptr);
        g_tutorLbl = CreateWindowA("STATIC", "Tutor IA - pregunta:", WS_CHILD | WS_VISIBLE, kContentX + 322, 176, 220, 20, hwnd, nullptr, nullptr, nullptr);
        g_tutorQ = CreateWindowA("EDIT", "", WS_CHILD | WS_BORDER, kContentX + 322, 200, 560, 26, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TUTORQ)), nullptr, nullptr);
        g_tutorAskBtn = CreateWindowA("BUTTON", "Preguntar", WS_CHILD, kContentX + 890, 200, 110, 26, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TUTORASK)), nullptr, nullptr);
        g_tutorA = CreateWindowA("EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_READONLY | WS_VSCROLL, kContentX + 322, 234, 740, 220, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TUTORA)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Aplicar recomendacion", WS_CHILD, kContentX + 322, 464, 200, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TUTORAPPLY)), nullptr, nullptr);

        EnumChildWindows(hwnd, styleControlsProc, 0);
        if (HWND tb0 = GetDlgItem(hwnd, IDC_TOOL_DRAW)) SendMessageA(tb0, BM_SETCHECK, BST_CHECKED, 0);
        SetWindowSubclass(g_browserList, brDragSubclassProc, 1, 0);
        setBrowserCategory(0);
        if (g_fontTiny) {
            if (HWND ib = GetDlgItem(hwnd, IDC_INSINST)) SendMessageA(ib, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontTiny), TRUE);
            if (HWND ib2 = GetDlgItem(hwnd, IDC_INSFx)) SendMessageA(ib2, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontTiny), TRUE);
        }
        if (g_logo && g_fontLogo) SendMessageA(g_logo, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontLogo), TRUE);
        if (g_lblBrowser && g_fontBold) SendMessageA(g_lblBrowser, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBold), TRUE);
        if (g_lblTrack && g_fontBold) SendMessageA(g_lblTrack, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBold), TRUE);
        if (g_lblClip && g_fontBold) SendMessageA(g_lblClip, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBold), TRUE);
        SetTimer(hwnd, 1, 100, nullptr);
        return 0;
    }
    if (msg == WM_CTLCOLORSTATIC) {
        static HBRUSH brMain = CreateSolidBrush(RGB(26, 26, 32));
        static HBRUSH brSide = CreateSolidBrush(RGB(32, 34, 44));
        HDC dc = reinterpret_cast<HDC>(wp);
        HWND ctl = reinterpret_cast<HWND>(lp);
        bool side = (ctl == g_sidebar || ctl == g_lblBrowser || ctl == g_lblTrack || ctl == g_lblClip);
        SetTextColor(dc, ctl == g_logo ? pal().accent : pal().text);
        SetBkColor(dc, side ? RGB(32, 34, 44) : RGB(26, 26, 32));
        return reinterpret_cast<LRESULT>(side ? brSide : brMain);
    }
    if (msg == WM_CTLCOLORLISTBOX || msg == WM_CTLCOLOREDIT) {
        static HBRUSH ctlBrush = CreateSolidBrush(RGB(40, 40, 52));
        HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, pal().text);
        SetBkColor(dc, pal().panel);
        return reinterpret_cast<LRESULT>(ctlBrush);
    }
    if (msg == WM_DRAWITEM) {
        DRAWITEMSTRUCT* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
HDC origDc = dis->hDC;
            RECT itemRc = dis->rcItem;
            DoubleBuffer dbuf;
            dbuf.begin(origDc, itemRc);
            if (dbuf.active) {
                dis->hDC = dbuf.mem;
                SetViewportOrgEx(dbuf.mem, -itemRc.left, -itemRc.top, nullptr);
            }
        if (dis->CtlType == ODT_LISTBOX) {
            RECT rc = dis->rcItem;
            bool selected = (dis->itemState & ODS_SELECTED) != 0;
            COLORREF base = selected ? pal().accent : ((dis->itemID % 2 == 0) ? pal().panel : blendColor(pal().panel, pal().bg, 0.5));
            HBRUSH br = CreateSolidBrush(base);
            FillRect(dis->hDC, &rc, br);
            DeleteObject(br);
            if (selected) {
                HPEN ep = CreatePen(PS_SOLID, 1, pal().sel);
                HPEN oe = static_cast<HPEN>(SelectObject(dis->hDC, ep));
                HBRUSH hollow3 = static_cast<HBRUSH>(GetStockObject(NULL_BRUSH));
                HBRUSH ob3 = static_cast<HBRUSH>(SelectObject(dis->hDC, hollow3));
                Rectangle(dis->hDC, rc.left, rc.top, rc.right - 1, rc.bottom - 1);
                SelectObject(dis->hDC, ob3);
                SelectObject(dis->hDC, oe);
                DeleteObject(ep);
            }
            char txt[256] = {};
            LRESULT got = SendMessageA(dis->hwndItem, LB_GETTEXT, dis->itemID, reinterpret_cast<LPARAM>(txt));
            if ((got == 0 || txt[0] == '\0')) {
                wchar_t wtxt[256] = {};
                SendMessageW(dis->hwndItem, LB_GETTEXT, dis->itemID, reinterpret_cast<LPARAM>(wtxt));
                WideCharToMultiByte(CP_ACP, 0, wtxt, -1, txt, sizeof(txt), nullptr, nullptr);
            }
            if (txt[0] == '\0') std::snprintf(txt, sizeof(txt), "[%u]", dis->itemID);
            HFONT of3 = g_font ? static_cast<HFONT>(SelectObject(dis->hDC, g_font)) : nullptr;
            SetBkMode(dis->hDC, TRANSPARENT);
            SetTextColor(dis->hDC, selected ? RGB(20, 14, 8) : pal().text);
            int textY = rc.top + std::max(0, static_cast<int>(rc.bottom - rc.top - 14) / 2);
            TextOutA(dis->hDC, rc.left + 6, textY, txt, static_cast<int>(std::strlen(txt)));
            SetTextColor(dis->hDC, pal().text);
            if (of3) SelectObject(dis->hDC, of3);
            goto wmDrawDone;
        }
        if (dis->CtlType == ODT_BUTTON) {
            RECT rc = dis->rcItem;
            bool selected = (dis->itemState & ODS_SELECTED) != 0;
            int id = static_cast<int>(dis->CtlID);
            bool isTab = id >= IDC_TAB0 && id < IDC_TAB0 + 6;
            bool tabActive = isTab && (id - IDC_TAB0) == g_wsActive;
            COLORREF base = tabActive ? pal().accent : pal().panel;
            if (id == IDC_RECORD && g_recording) base = pal().danger;
            if (id == IDC_PLAY) base = blendColor(base, RGB(60, 205, 95), 0.35);
            if ((id == IDC_TOOL_DRAW || id == IDC_TOOL_SELECT || id == IDC_TOOL_ERASE ||
                 (id >= IDC_BRCAT_PLUGINS && id <= IDC_BRCAT_RECENT) || id == IDC_FAVBR) &&
                SendMessageA(dis->hwndItem, BM_GETCHECK, 0, 0) == BST_CHECKED)
                base = pal().accent;
            if (selected) base = RGB(GetRValue(base) * 3 / 4, GetGValue(base) * 3 / 4, GetBValue(base) * 3 / 4);
            // Degradado en dos bandas
            HBRUSH top = CreateSolidBrush(RGB(std::min(255, GetRValue(base) + 28), std::min(255, GetGValue(base) + 28), std::min(255, GetBValue(base) + 28)));
            HBRUSH bot = CreateSolidBrush(base);
            RECT rt = rc; rt.bottom = rc.top + (rc.bottom - rc.top) / 2 + 1;
            RECT rb = rc; rb.top = rt.bottom;
            FillRect(dis->hDC, &rt, top);
            FillRect(dis->hDC, &rb, bot);
            DeleteObject(top);
            DeleteObject(bot);
            HPEN borde = CreatePen(PS_SOLID, tabActive ? 2 : 1, tabActive ? pal().sel : pal().grid);
            HPEN ob2 = static_cast<HPEN>(SelectObject(dis->hDC, borde));
            HBRUSH hollow2 = static_cast<HBRUSH>(GetStockObject(NULL_BRUSH));
            HBRUSH obb = static_cast<HBRUSH>(SelectObject(dis->hDC, hollow2));
            RoundRect(dis->hDC, rc.left, rc.top, rc.right, rc.bottom, 7, 7);
            SelectObject(dis->hDC, obb);
            SelectObject(dis->hDC, ob2);
            DeleteObject(borde);
            // Glifos de transporte e iconos de pestana (dibujados, identidad propia)
            {
                COLORREF glyphCol = tabActive ? RGB(20, 14, 8) : pal().text;
                int cy2 = (rc.top + rc.bottom) / 2;
                HDC hdc2 = dis->hDC;
                auto rectF = [&](int x0, int y0, int x1, int y1, COLORREF col) {
                    HBRUSH bb = CreateSolidBrush(col);
                    RECT rr2{x0, y0, x1, y1};
                    FillRect(hdc2, &rr2, bb);
                    DeleteObject(bb);
                };
                if (id == IDC_PLAY) {
                    int gx = rc.left + 9;
                    HBRUSH bb = CreateSolidBrush(RGB(235, 240, 235));
                    POINT tri[3] = {{gx, cy2 - 6}, {gx, cy2 + 6}, {gx + 10, cy2}};
                    HBRUSH obb2 = static_cast<HBRUSH>(SelectObject(hdc2, bb));
                    Polygon(hdc2, tri, 3);
                    SelectObject(hdc2, obb2);
                    DeleteObject(bb);
                } else if (id == IDC_STOP) {
                    rectF(rc.left + 10, cy2 - 5, rc.left + 20, cy2 + 5, RGB(235, 238, 245));
                } else if (id == IDC_RECORD) {
                    HBRUSH bb = CreateSolidBrush(g_recording ? RGB(255, 230, 230) : pal().danger);
                    HBRUSH obb2 = static_cast<HBRUSH>(SelectObject(hdc2, bb));
                    Ellipse(hdc2, rc.left + 9, cy2 - 5, rc.left + 19, cy2 + 5);
                    SelectObject(hdc2, obb2);
                    DeleteObject(bb);
                } else if (isTab) {
                    int tabIdx = id - IDC_TAB0;
                    int gx = rc.left + 8;
                    if (tabIdx == 0) { // Playlist: filas
                        for (int r2 = 0; r2 < 3; ++r2) rectF(gx, cy2 - 6 + r2 * 5, gx + 13, cy2 - 3 + r2 * 5, glyphCol);
                    } else if (tabIdx == 1) { // Rack: rejilla 2x2
                        for (int r2 = 0; r2 < 2; ++r2)
                            for (int c2 = 0; c2 < 2; ++c2)
                                rectF(gx + c2 * 7, cy2 - 6 + r2 * 7, gx + c2 * 7 + 5, cy2 - 1 + r2 * 7, glyphCol);
                    } else if (tabIdx == 2) { // Piano: teclas
                        for (int c2 = 0; c2 < 3; ++c2) rectF(gx + c2 * 5, cy2 - 6, gx + c2 * 5 + 3, cy2 + 6, glyphCol);
                        rectF(gx + 3, cy2 - 6, gx + 5, cy2 - 1, blendColor(glyphCol, RGB(0, 0, 0), 0.3));
                    } else if (tabIdx == 3) { // Mixer: faders
                        for (int c2 = 0; c2 < 3; ++c2) {
                            int fx = gx + 2 + c2 * 5;
                            rectF(fx, cy2 - 6, fx + 1, cy2 + 6, glyphCol);
                            rectF(fx - 2, cy2 - 2 + (c2 - 1) * 3, fx + 3, cy2 + (c2 - 1) * 3, glyphCol);
                        }
                    } else if (tabIdx == 4) { // Automation: curva
                        HPEN gp = CreatePen(PS_SOLID, 2, glyphCol);
                        HPEN og2 = static_cast<HPEN>(SelectObject(hdc2, gp));
                        MoveToEx(hdc2, gx, cy2 + 4, nullptr);
                        LineTo(hdc2, gx + 5, cy2 - 4);
                        LineTo(hdc2, gx + 9, cy2 + 1);
                        LineTo(hdc2, gx + 14, cy2 - 5);
                        SelectObject(hdc2, og2);
                        DeleteObject(gp);
                    } else if (tabIdx == 5) { // Learn: interrogacion
                        HFONT ofq = g_fontBold ? static_cast<HFONT>(SelectObject(hdc2, g_fontBold)) : nullptr;
                        SetBkMode(hdc2, TRANSPARENT);
                        SetTextColor(hdc2, glyphCol);
                        TextOutA(hdc2, gx + 2, cy2 - 7, "?", 1);
                        SetTextColor(hdc2, pal().text);
                        if (ofq) SelectObject(hdc2, ofq);
                    }
                }
            }
            char txt[128] = {};
            GetWindowTextA(dis->hwndItem, txt, sizeof(txt));
            HFONT useFont = (isTab && g_fontBold) ? g_fontBold : (g_font ? g_font : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT)));
            HFONT of2 = static_cast<HFONT>(SelectObject(dis->hDC, useFont));
            SetBkMode(dis->hDC, TRANSPARENT);
            SetTextColor(dis->hDC, tabActive ? RGB(20, 14, 8) : pal().text);
            RECT trc = rc;
            if (selected) OffsetRect(&trc, 1, 1);
            if (isTab || id == IDC_PLAY || id == IDC_STOP || id == IDC_RECORD) trc.left += 16;
            DrawTextA(dis->hDC, txt, -1, &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dis->hDC, of2);
            goto wmDrawDone;
        }
wmDrawDone:
        if (dbuf.active) {
            SetViewportOrgEx(dbuf.mem, 0, 0, nullptr);
            BitBlt(origDc, itemRc.left, itemRc.top, itemRc.right - itemRc.left,
                   itemRc.bottom - itemRc.top, dbuf.mem, 0, 0, SRCCOPY);
            SelectObject(dbuf.mem, dbuf.oldBmp);
            DeleteObject(dbuf.bmp);
            DeleteDC(dbuf.mem);
        }
        dis->hDC = origDc;
        return TRUE;
    }
    if (msg == WM_TIMER) {
        refreshTransportLabel();
        if (g_recording) {
            auto st = exec("recording.status", obj());
            if (st.ok && st.result.find("active") && !st.result.find("active")->asBool()) g_recording = false;
        }
        // Medidores LED en vivo desde el motor WASAPI (picos por pista)
        if (g_engine) {
            g_meterPeaks = g_engine->trackPeaksSnapshot();
            if (g_peakHoldDb.size() != g_meterPeaks.size())
                g_peakHoldDb.assign(g_meterPeaks.size(), -60.0f);
            for (size_t i = 0; i < g_meterPeaks.size(); ++i) {
                float pk = g_meterPeaks[i];
                float db = pk > 1e-6f ? static_cast<float>(20.0 * std::log10(static_cast<double>(pk))) : -60.0f;
                if (db >= g_peakHoldDb[i]) g_peakHoldDb[i] = db;
                else g_peakHoldDb[i] = std::max(-60.0f, g_peakHoldDb[i] - 1.5f);
            }
            // Latch de clipping (>=0 dBFS) por pista y master
            if (g_clipLatch.size() != g_meterPeaks.size()) g_clipLatch.assign(g_meterPeaks.size(), 0);
            float masterPeak = 0.0f;
            for (size_t i = 0; i < g_meterPeaks.size(); ++i) {
                masterPeak = std::max(masterPeak, g_meterPeaks[i]);
                if (g_meterPeaks[i] >= 0.99f && i < g_clipLatch.size()) g_clipLatch[i] = 1;
            }
            if (masterPeak >= 0.99f) g_masterClipLatch = true;
        }
        // Anti-parpadeo: la Playlist/Rack/Piano solo se repintan si el playhead se mueve.
        static int64_t lastPos = -1;
        bool posChanged = (g_posTick != lastPos);
        lastPos = g_posTick;
        if (posChanged) {
            if (g_arrCanvas && g_wsActive == 0) InvalidateRect(g_arrCanvas, nullptr, FALSE);
            if (g_rackCanvas && g_wsActive == 1) InvalidateRect(g_rackCanvas, nullptr, FALSE);
            if (g_roll && g_wsActive == 2) InvalidateRect(g_roll, nullptr, FALSE);
        }
        if (g_mixCanvas && g_wsActive == 3) InvalidateRect(g_mixCanvas, nullptr, FALSE);
        if (g_masterMeter) InvalidateRect(g_masterMeter, nullptr, FALSE);
        return 0;
    }
    if (msg == WM_KEYDOWN) {
        if ((GetKeyState(VK_CONTROL) & 0x8000) && (wp == 'Z' || wp == 'Y')) {
            char cls2[64] = {};
            HWND focus2 = GetFocus();
            if (focus2) GetClassNameA(focus2, cls2, sizeof(cls2));
            if (std::strcmp(cls2, "EDIT") != 0) {
                auto r = exec(wp == 'Z' ? "history.undo" : "history.redo", obj());
                if (r.ok) {
                    refreshTracks();
                    refreshClipsCache();
                    refreshAutomation();
                    refreshMixerInfo();
                    refreshRackCache();
                    if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
                    if (g_arrCanvas) InvalidateRect(g_arrCanvas, nullptr, TRUE);
                    setStatus(wp == 'Z' ? "Deshecho" : "Rehecho");
                } else setStatus(std::string("Error: ") + r.error.code + " " + r.error.message);
                return 0;
            }
        }
        if (wp == VK_SPACE) {
            char cls[64] = {};
            HWND focus = GetFocus();
            if (focus) GetClassNameA(focus, cls, sizeof(cls));
            if (std::strcmp(cls, "EDIT") != 0 && std::strcmp(cls, "COMBOBOX") != 0) {
                auto tr = exec("transport.get", obj());
                bool playing = tr.ok && tr.result.find("playing")->asBool();
                if (playing) exec("transport.stop", obj());
                else {
                    auto r = exec("transport.play", obj());
                    setStatus(r.ok ? "Reproduciendo" : std::string("Error: ") + r.error.code);
                }
                return 0;
            }
        }
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id >= IDC_TAB0 && id < IDC_TAB0 + 6) {
            setWorkspace(id - IDC_TAB0);
            if (g_wsActive == 3) refreshTracks();
            if (g_wsActive == 5) {
                // refrescar lecciones
                auto lst = exec("learn.list", obj());
                if (lst.ok && g_learnList) {
                    SendMessageA(g_learnList, LB_RESETCONTENT, 0, 0);
                    g_lessonIds.clear();
                    int idx = 0;
                    int doneCount = 0;
                    for (const auto& l : lst.result.asArray()) {
                        std::string label = l.find("level") ? ("[" + l.find("level")->asString() + "] ") : "";
                        label += l.find("title")->asString();
                        if (l.find("completed")->asBool()) { label += " [completada]"; ++doneCount; }
                        int w = static_cast<int>(SendMessageA(g_learnList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())));
                        SendMessageA(g_learnList, LB_SETITEMDATA, w, idx);
                        g_lessonIds.push_back(l.find("id")->asString());
                        ++idx;
                    }
                    if (g_learnProgress) {
                        char pb2[96];
                        std::snprintf(pb2, sizeof(pb2), "Progreso: %d de %d lecciones completadas", doneCount, idx);
                        SetWindowTextA(g_learnProgress, pb2);
                    }
                }
                auto st = exec("learn.state", obj());
                if (st.ok && g_learnStep) {
                    std::string txt = "(sin leccion activa)";
                    if (st.result.find("active") && st.result.find("active")->asBool() && st.result.find("step"))
                        txt = st.result.find("step")->find("instruction")->asString();
                    SetWindowTextA(g_learnStep, txt.c_str());
                }
            }
            return 0;
        }
        if (id == IDC_TOOL_DRAW || id == IDC_TOOL_SELECT || id == IDC_TOOL_ERASE) {
            g_rollTool = (id == IDC_TOOL_DRAW) ? 0 : (id == IDC_TOOL_SELECT ? 1 : 2);
            const int toolIds[3] = {IDC_TOOL_DRAW, IDC_TOOL_SELECT, IDC_TOOL_ERASE};
            for (int ti3 = 0; ti3 < 3; ++ti3) {
                HWND b = GetDlgItem(hwnd, toolIds[ti3]);
                if (b) {
                    SendMessageA(b, BM_SETCHECK, ti3 == g_rollTool ? BST_CHECKED : BST_UNCHECKED, 0);
                    InvalidateRect(b, nullptr, FALSE);
                }
            }
            setStatus(g_rollTool == 0 ? "Herramienta: Dibujar" : (g_rollTool == 1 ? "Herramienta: Seleccionar (marco)" : "Herramienta: Borrar (clic o arrastra)"));
        } else if (id == IDC_QUANTIZE) {
            if (g_selClip == 0) setStatus("Selecciona un clip MIDI primero");
            else {
                auto p = obj();
                p.set("trackId", json::Value::integer(g_selTrack));
                p.set("clipId", json::Value::integer(g_selClip));
                p.set("gridTicks", json::Value::integer(kRollSnaps[g_rollSnapIdx]));
                auto r = exec("midi.quantize", p);
                setStatus(r.ok ? "Clip cuantizado" : std::string("Error: ") + r.error.code);
                refreshClipsCache();
                if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
            }
        } else if (id == IDC_SCALE) {
            g_scaleIdx = (g_scaleIdx + 1) % 4;
            if (g_scaleBtn) SetWindowTextA(g_scaleBtn, ("Escala: " + std::string(kScales[g_scaleIdx].name)).c_str());
            setStatus(std::string("Escala resaltada: ") + kScales[g_scaleIdx].name);
            if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
        } else if (id == IDC_ROLLSNAP) {
            g_rollSnapIdx = (g_rollSnapIdx + 1) % 4;
            if (g_rollSnapBtn) SetWindowTextA(g_rollSnapBtn, ("Snap " + std::string(kRollSnapNames[g_rollSnapIdx])).c_str());
            setStatus(std::string("Snap del Piano Roll: ") + kRollSnapNames[g_rollSnapIdx]);
        } else if (id == IDC_DUPNOTE) {
            auto arr = json::Value::array();
            std::set<int64_t> src = g_selNotes;
            if (src.empty() && g_selNote != 0) src.insert(g_selNote);
            for (int64_t nid : src) arr.push(json::Value::integer(nid));
            if (arr.asArray().empty() || g_selClip == 0) setStatus("Selecciona notas en el Piano Roll primero");
            else {
                auto p = obj();
                p.set("trackId", json::Value::integer(g_selTrack));
                p.set("clipId", json::Value::integer(g_selClip));
                p.set("noteIds", arr);
                auto r = exec("midi.duplicate_notes", p);
                if (r.ok) {
                    g_selNotes.clear();
                    for (const auto& v : r.result.find("newIds")->asArray()) g_selNotes.insert(v.asInt());
                    setStatus("Notas duplicadas: " + std::to_string(r.result.find("newIds")->asArray().size()));
                } else setStatus(std::string("Error: ") + r.error.code);
                refreshClipsCache();
                if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
            }
        } else if (id == IDC_UNDO || id == IDC_REDO || id == IDC_AUNDO || id == IDC_AREDO) {
            auto r = exec((id == IDC_UNDO || id == IDC_AUNDO) ? "history.undo" : "history.redo", obj());
            if (r.ok) {
                refreshTracks();
                refreshClipsCache();
                refreshAutomation();
                refreshMixerInfo();
                refreshRackCache();
                if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
                if (g_arrCanvas) InvalidateRect(g_arrCanvas, nullptr, TRUE);
                setStatus((id == IDC_UNDO || id == IDC_AUNDO) ? "Deshecho" : "Rehecho");
            } else setStatus(std::string("Error: ") + r.error.code + " " + r.error.message);
        } else if (id == IDC_RZOOMIN || id == IDC_RZOOMOUT) {
            int64_t view = rollWinTicks();
            double f = id == IDC_RZOOMIN ? 0.75 : 1.3333;
            view = static_cast<int64_t>(view * f);
            g_rollViewTicks = std::max<int64_t>(480, std::min(view, rollVisibleTicks() * 2));
            rollClampView();
            if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
        } else if (id == IDC_RVUP || id == IDC_RVDN) {
            int span = g_pitchHi - g_pitchLo + (id == IDC_RVUP ? -6 : 6);
            span = std::max(12, std::min(60, span));
            g_pitchHi = std::min(127, 60 + span / 2);
            g_pitchLo = std::max(0, g_pitchHi - span);
            if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
        } else if (id == IDC_RACKRES) {
            g_rackStepTicks = (g_rackStepTicks == 120) ? 240 : (g_rackStepTicks == 240 ? 480 : 120);
            const char* nm = g_rackStepTicks == 120 ? "1/32" : (g_rackStepTicks == 240 ? "1/16" : "1/8");
            if (g_rackResBtn) SetWindowTextA(g_rackResBtn, ("Res: " + std::string(nm)).c_str());
            setStatus(std::string("Resolucion del Rack: ") + nm);
            refreshRackCache();
            if (g_rackCanvas) InvalidateRect(g_rackCanvas, nullptr, TRUE);
        } else if (id == IDC_RACKPAT) {
            g_rackPatternBars = g_rackPatternBars == 1 ? 2 : 1;
            if (g_rackPatBtn) SetWindowTextA(g_rackPatBtn, g_rackPatternBars == 1 ? "Patron: 1 compas" : "Patron: 2 compases");
            setStatus(g_rackPatternBars == 1 ? "Longitud de patron: 1 compas" : "Longitud de patron: 2 compases");
            refreshRackCache();
            if (g_rackCanvas) InvalidateRect(g_rackCanvas, nullptr, TRUE);
        } else if (id == IDC_RACKSWING) {
            static const int swingVals[4] = {0, 15, 30, 45};
            int curIdx = 0;
            for (int si = 0; si < 4; ++si) if (swingVals[si] == g_rackSwingPctGlobal) curIdx = si;
            int next = swingVals[(curIdx + 1) % 4];
            g_rackSwingPctGlobal = next;
            if (g_rackSwingBtn) SetWindowTextA(g_rackSwingBtn, ("Swing: " + std::to_string(next) + "%").c_str());
            // Aplicar al canal seleccionado (o el primero)
            refreshRackCache();
            const RackRow* row = nullptr;
            for (const auto& r2 : g_rackRows) if (r2.trackId == g_selTrack) row = &r2;
            if (!row && !g_rackRows.empty()) row = &g_rackRows[0];
            if (!row || row->clipId == 0) setStatus("Swing: sin canal MIDI con clip");
            else {
                auto p = obj();
                p.set("trackId", json::Value::integer(row->trackId));
                p.set("clipId", json::Value::integer(row->clipId));
                p.set("gridTicks", json::Value::integer(g_rackStepTicks));
                p.set("swingPercent", json::Value::integer(next));
                auto r = exec("midi.swing_notes", p);
                setStatus(r.ok ? ("Swing " + std::to_string(next) + "% en " + row->name + " (" + std::to_string(r.result.find("swungCount")->asInt()) + " notas)")
                               : std::string("Error: ") + r.error.code);
                refreshRackCache();
                if (g_rackCanvas) InvalidateRect(g_rackCanvas, nullptr, TRUE);
            }
        } else if (id == IDC_RACKVAR) {
            refreshRackCache();
            const RackRow* row = nullptr;
            for (const auto& r2 : g_rackRows) if (r2.trackId == g_selTrack) row = &r2;
            if (!row && !g_rackRows.empty()) row = &g_rackRows[0];
            if (!row || row->clipId == 0) setStatus("Variar: sin canal MIDI con clip");
            else {
                auto gp = obj();
                gp.set("trackId", json::Value::integer(row->trackId));
                gp.set("clipId", json::Value::integer(row->clipId));
                auto gr = exec("midi.get_clip", gp);
                int changed = 0;
                if (gr.ok) {
                    unsigned rngState = static_cast<unsigned>(GetTickCount64() ^ 0x9E3779B9u);
                    for (const auto& n : gr.result.find("notes")->asArray()) {
                        rngState = rngState * 1664525u + 1013904223u;
                        int vel = 64 + static_cast<int>((rngState >> 8) % 64);
                        auto p = obj();
                        p.set("trackId", json::Value::integer(row->trackId));
                        p.set("clipId", json::Value::integer(row->clipId));
                        p.set("noteId", *n.find("id"));
                        p.set("velocity", json::Value::integer(vel));
                        if (exec("midi.update_note", p).ok) ++changed;
                    }
                }
                setStatus("Velocidades variadas en " + row->name + ": " + std::to_string(changed) + " notas");
                refreshRackCache();
                if (g_rackCanvas) InvalidateRect(g_rackCanvas, nullptr, TRUE);
            }
        } else if (id == IDC_RACKDUP) {
            refreshRackCache();
            const RackRow* row = nullptr;
            for (const auto& r2 : g_rackRows) if (r2.trackId == g_selTrack) row = &r2;
            if (!row && !g_rackRows.empty()) row = &g_rackRows[0];
            if (!row || row->clipId == 0) setStatus("Duplicar patron: sin canal MIDI con clip");
            else {
                int64_t cstart = 0, clen = 0;
                for (const auto& c : g_clips) if (c.id == row->clipId) { cstart = c.start; clen = c.len; }
                auto p = obj();
                p.set("trackId", json::Value::integer(row->trackId));
                p.set("clipId", json::Value::integer(row->clipId));
                p.set("kind", json::Value::str("midi"));
                p.set("newStartTick", json::Value::integer(cstart + clen));
                auto r = exec("clip.duplicate", p);
                if (r.ok) {
                    g_rackClipOverride[row->trackId] = r.result.find("id")->asInt();
                    setStatus("Patron duplicado en " + row->name + " (activo en el Rack y visible en Playlist)");
                } else setStatus(std::string("Error: ") + r.error.code);
                refreshClipsCache();
                refreshRackCache();
                if (g_rackCanvas) InvalidateRect(g_rackCanvas, nullptr, TRUE);
            }
        } else if (id >= IDC_BRCAT_PLUGINS && id <= IDC_BRCAT_RECENT) {
            setBrowserCategory(id - IDC_BRCAT_PLUGINS);
        } else if (id == IDC_BRSEARCH && HIWORD(wp) == EN_CHANGE) {
            refreshBrowserList();
        } else if (id == IDC_PREVIEW) {
            int idx = g_browserList ? static_cast<int>(SendMessageA(g_browserList, LB_GETCURSEL, 0, 0)) : -1;
            if (idx < 0 || idx >= static_cast<int>(g_brItems.size())) {
                setStatus("Selecciona primero un elemento del Browser");
            } else {
                const auto& item = g_brItems[static_cast<size_t>(idx)];
                if (!brItemIsSample(item)) {
                    setStatus("La previsualizacion es solo para samples de audio");
                } else {
                    std::string path = item.find("path")->asString();
                    auto p = obj();
                    p.set("path", json::Value::str(path));
                    auto r = exec("audio.preview", p);
                    setStatus(r.ok ? ("Preview: " + item.find("label")->asString()) : std::string("Preview error: ") + r.error.code + " " + r.error.message);
                    if (r.ok) {
                        brTouchRecent(item);
                        saveClipColors();
                    }
                }
            }
        } else if (id == IDC_FAVBR) {
            int idx = g_browserList ? static_cast<int>(SendMessageA(g_browserList, LB_GETCURSEL, 0, 0)) : -1;
            if (idx < 0 || idx >= static_cast<int>(g_brItems.size())) {
                setStatus("Selecciona primero un elemento del Browser");
            } else {
                const auto& item = g_brItems[static_cast<size_t>(idx)];
                std::string idStr = brItemId(item);
                bool was = brIsFavorite(idStr);
                if (was) {
                    g_brFavorites.erase(std::remove_if(g_brFavorites.begin(), g_brFavorites.end(),
                                                       [&](const json::Value& v) { return brItemId(v) == idStr; }),
                                        g_brFavorites.end());
                } else {
                    g_brFavorites.push_back(item);
                }
                saveClipColors();
                // Sincronizar favorito con la biblioteca registrada si el sample lo es.
                if (brItemIsSample(item) && item.find("path")) {
                    auto fp = obj();
                    fp.set("path", json::Value::str(item.find("path")->asString()));
                    fp.set("favorite", json::Value::boolean(!was));
                    exec("library.set_favorite", fp); // best-effort: NOT_FOUND si no esta registrado
                }
                setBrowserCategory(g_brCat);
                setStatus(was ? "Quitado de favoritos" : "Anadido a favoritos");
            }
        } else if (id == IDC_DUPCLIP || id == IDC_DELCLIP) {
            if (g_selClips.empty()) {
                setStatus("Selecciona primero un clip en la Playlist");
            } else if (id == IDC_DUPCLIP) {
                std::set<std::pair<int64_t, int64_t>> fresh;
                int made = 0;
                for (const auto& pr : std::vector<std::pair<int64_t, int64_t>>(g_selClips.begin(), g_selClips.end())) {
                    const ClipInfo* ci = arrClipAt(pr.first, pr.second);
                    if (!ci) continue;
                    auto p = obj();
                    p.set("trackId", json::Value::integer(pr.first));
                    p.set("clipId", json::Value::integer(pr.second));
                    p.set("kind", json::Value::str(ci->audio ? "audio" : "midi"));
                    p.set("newStartTick", json::Value::integer(ci->start + ci->len));
                    auto r = exec("clip.duplicate", p);
                    if (r.ok) { fresh.insert({pr.first, r.result.find("id")->asInt()}); ++made; }
                }
                g_selClips = fresh;
                refreshClipsCache();
                setStatus("Clips duplicados: " + std::to_string(made));
            } else {
                int deleted = 0;
                for (const auto& pr : std::vector<std::pair<int64_t, int64_t>>(g_selClips.begin(), g_selClips.end())) {
                    const ClipInfo* ci = arrClipAt(pr.first, pr.second);
                    if (!ci) continue;
                    auto p = obj();
                    p.set("trackId", json::Value::integer(pr.first));
                    p.set("clipId", json::Value::integer(pr.second));
                    p.set("kind", json::Value::str(ci->audio ? "audio" : "midi"));
                    if (exec("clip.delete", p).ok) ++deleted;
                }
                g_selClips.clear();
                g_selClip = 0;
                refreshClipsCache();
                setStatus("Clips eliminados: " + std::to_string(deleted));
            }
        } else if (id == IDC_MARKER) {
            auto p = obj();
            p.set("name", json::Value::str("Marca " + std::to_string(g_markersCache.size() + 1)));
            p.set("tick", json::Value::integer(g_posTick));
            auto r = exec("marker.create", p);
            setStatus(r.ok ? "Marcador creado en tick " + std::to_string(g_posTick) : std::string("Error: ") + r.error.code);
            refreshMarkers();
            if (g_arrCanvas) InvalidateRect(g_arrCanvas, nullptr, TRUE);
        } else if (id == IDC_ROWDN || id == IDC_ROWUP) {
            g_arrRowH = std::max(40, std::min(88, g_arrRowH + (id == IDC_ROWUP ? 8 : -8)));
            if (g_arrCanvas) InvalidateRect(g_arrCanvas, nullptr, TRUE);
        } else if (id == IDC_ZOOMIN || id == IDC_ZOOMOUT) {
            RECT rc{};
            if (g_arrCanvas) GetClientRect(g_arrCanvas, &rc);
            int64_t fit = arrFitTicks();
            int64_t view = arrViewTicks();
            int64_t minView = std::max<int64_t>(240, barTicks() / 4);
            view = (id == IDC_ZOOMIN) ? std::max(minView, view * 3 / 4) : std::min(fit * 2, view * 4 / 3);
            g_arrViewTicks = view;
            arrClampScroll(rc);
            if (g_arrCanvas) InvalidateRect(g_arrCanvas, nullptr, TRUE);
        } else if (id == IDC_ZOOMFIT) {
            g_arrViewTicks = 0;
            g_arrStartTick = 0;
            if (g_arrCanvas) InvalidateRect(g_arrCanvas, nullptr, TRUE);
        } else if (id == IDC_SNAP) {
            g_arrSnapIdx = (g_arrSnapIdx + 1) % 4;
            if (g_snapBtn) SetWindowTextA(g_snapBtn, kArrSnapNames[g_arrSnapIdx]);
            setStatus(std::string("Snap de Playlist: ") + kArrSnapNames[g_arrSnapIdx]);
        } else if (id == IDC_PLAY) {
            auto r = exec("transport.play", obj());
            setStatus(r.ok ? "Reproduciendo" : std::string("Error: ") + r.error.code + " " + r.error.message);
        } else if (id == IDC_STOP) {
            exec("transport.stop", obj());
            setStatus("Parado");
        } else if (id == IDC_RECORD) {
            if (!g_recording) {
                int64_t recTrack = g_armedTrack != 0 ? g_armedTrack : g_selTrack;
                if (recTrack == 0) { setStatus("Selecciona una pista o arma una con R"); return 0; }
                auto p = obj();
                p.set("trackId", json::Value::integer(recTrack));
                p.set("monitor", json::Value::boolean(false));
                auto r = exec("recording.start", p);
                g_recording = r.ok;
                if (r.ok) g_recTrackId = recTrack;
                setStatus(r.ok ? "Grabando..." : std::string("Error: ") + r.error.code + " " + r.error.message);
            } else {
                auto p = obj();
                p.set("trackId", json::Value::integer(g_recTrackId != 0 ? g_recTrackId : g_selTrack));
                auto r = exec("recording.stop", p);
                g_recording = false;
                setStatus(r.ok ? "Toma guardada" : std::string("Error: ") + r.error.code + " " + r.error.message);
                refreshClipsCache();
            }
        } else if (id == IDC_ADDTRACK) {
            auto p = obj();
            p.set("kind", json::Value::str("midi"));
            p.set("name", json::Value::str("Pista GUI"));
            auto r = exec("track.create", p);
            if (r.ok) {
                g_selTrack = r.result.find("id")->asInt();
                auto cp = obj();
                cp.set("trackId", json::Value::integer(g_selTrack));
                cp.set("lengthTicks", json::Value::integer(3840));
                auto cr = exec("midi.create_clip", cp);
                if (cr.ok) g_selClip = cr.result.find("id")->asInt();
                refreshTracks();
                refreshClipsCache();
            }
        } else if (id == IDC_TRACKS && HIWORD(wp) == LBN_SELCHANGE) {
            int idx = static_cast<int>(SendMessageA(g_trackList, LB_GETCURSEL, 0, 0));
            if (idx >= 0) {
                g_selTrack = static_cast<int64_t>(SendMessageA(g_trackList, LB_GETITEMDATA, idx, 0));
                g_selClip = 0;
                g_selClips.clear();
                g_selNote = 0;
                g_selLaneIdx = -1;
                refreshClipsCache();
                refreshAutomation();
                if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
                if (g_arrCanvas) InvalidateRect(g_arrCanvas, nullptr, TRUE);
                if (g_mixCanvas) InvalidateRect(g_mixCanvas, nullptr, TRUE);
            }
        } else if (id == IDC_CLIPS && HIWORD(wp) == LBN_SELCHANGE) {
            int idx = static_cast<int>(SendMessageA(g_clipList, LB_GETCURSEL, 0, 0));
            if (idx >= 0) {
                g_selClip = static_cast<int64_t>(SendMessageA(g_clipList, LB_GETITEMDATA, idx, 0));
                g_selClips = {{g_selTrack, g_selClip}};
                g_selNote = 0;
                if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
                if (g_arrCanvas) InvalidateRect(g_arrCanvas, nullptr, TRUE);
            }
        } else if (id == IDC_SAVE) {
            char buf[MAX_PATH] = "proyecto.daw.json";
            OPENFILENAMEA ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = "Proyecto DAW (*.daw.json)\0*.daw.json\0Todos\0*.*\0";
            ofn.lpstrFile = buf;
            ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_OVERWRITEPROMPT;
            if (GetSaveFileNameA(&ofn)) {
                allowParentDir(buf);
                auto p = obj();
                p.set("path", json::Value::str(buf));
                auto r = exec("project.save", p);
                setStatus(r.ok ? "Guardado" : std::string("Error: ") + r.error.code);
            }
        } else if (id == IDC_LOAD) {
            char buf[MAX_PATH] = "";
            OPENFILENAMEA ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = "Proyecto DAW (*.daw.json)\0*.daw.json\0Todos\0*.*\0";
            ofn.lpstrFile = buf;
            ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_FILEMUSTEXIST;
            if (GetOpenFileNameA(&ofn)) {
                allowParentDir(buf);
                auto p = obj();
                p.set("path", json::Value::str(buf));
                auto r = exec("project.load", p);
                if (r.ok) {
                    g_waveCache.clear();
                    setStatus("Cargado");
                    g_selTrack = 0; g_selClip = 0; g_selNote = 0; g_selLaneIdx = -1;
                    refreshTracks();
                    refreshClipsCache();
                    refreshAutomation();
                } else setStatus(std::string("Error: ") + r.error.code + " " + r.error.message);
            }
        } else if (id == IDC_RENDER) {
            char buf[MAX_PATH] = "mezcla.wav";
            OPENFILENAMEA ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = "WAV (*.wav)\0*.wav\0Todos\0*.*\0";
            ofn.lpstrFile = buf;
            ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_OVERWRITEPROMPT;
            if (GetSaveFileNameA(&ofn)) {
                allowParentDir(buf);
                auto p = obj();
                p.set("outputPath", json::Value::str(buf));
                auto r = exec("render.offline", p);
                setStatus(r.ok ? "Render listo" : std::string("Error: ") + r.error.code);
            }
        } else if (id == IDC_EDITOR) {
            if (g_selTrack == 0) {
                setStatus("Selecciona una pista con instrumento VST3 primero");
            } else {
                auto p = obj();
                p.set("trackId", json::Value::integer(g_selTrack));
                p.set("parentHwnd", json::Value::integer(0));
                auto r = exec("plugin.open_editor", p);
                setStatus(r.ok ? "Editor abierto" : std::string("Error: ") + r.error.code + " " + r.error.message);
            }
        } else if (id == IDC_SETTINGS) {
            if (!g_settingsWin) {
                g_settingsWin = CreateWindowExA(WS_EX_DLGMODALFRAME, "DawSettings", "Ajustes", WS_POPUP | WS_CAPTION | WS_SYSMENU,
                                                CW_USEDEFAULT, CW_USEDEFAULT, 440, 180, hwnd, nullptr, nullptr, nullptr);
                if (g_settingsWin) ShowWindow(g_settingsWin, SW_SHOW);
            }
        } else if (id == IDC_SCANPLUGINS) {
            setStatus("Escaneando plugins (workers aislados)...");
            // Accion explicita del usuario: concede solo los directorios estandar de plugins.
            g_d.allowDir("C:\\Program Files\\Common Files\\CLAP");
            g_d.allowDir("C:\\Program Files\\Common Files\\VST3");
            g_d.allowDir("C:\\Program Files\\VSTPlugins");
            auto r = exec("plugin.scan", obj());
            g_brPlugins.clear();
            if (r.ok) {
                for (const auto& e : r.result.find("plugins")->asArray()) g_brPlugins.push_back(e);
                if (g_brCat == 0) refreshBrowserList();
                setStatus("Escaneo completo: " + std::to_string(g_brPlugins.size()) + " clases");
            } else setStatus(std::string("Error de escaneo: ") + r.error.code);
        } else if (id == IDC_INSINST || id == IDC_INSFx) {
            int idx = g_browserList ? static_cast<int>(SendMessageA(g_browserList, LB_GETCURSEL, 0, 0)) : -1;
            if (idx < 0 || idx >= static_cast<int>(g_brItems.size())) {
                setStatus("Selecciona primero un elemento del Browser");
            } else {
                const auto& item = g_brItems[static_cast<size_t>(idx)];
                if (brItemIsSample(item)) {
                    int64_t at = 0;
                    const TrackInfo* selT = trackInfoById(g_selTrack);
                    if (selT && selT->kind == "audio") at = g_selTrack;
                    else {
                        for (const auto& tt : g_tracks)
                            if (tt.kind == "audio") { at = tt.id; break; }
                    }
                    if (!at) setStatus("Sin pista de audio: crea una pista de audio (track.create kind=audio)");
                    else {
                        auto r = insertSampleToTrack(item, at, g_posTick);
                        setStatus(r.ok ? "Sample insertado como clip en el playhead" : std::string("Error: ") + r.error.code + " " + r.error.message);
                        if (r.ok) {
                            g_selTrack = at;
                            brTouchRecent(item);
                            saveClipColors();
                            refreshClipsCache();
                        }
                    }
                } else if (g_selTrack == 0) {
                    setStatus("Selecciona una pista primero");
                } else if (item.find("kind") && item.find("kind")->isString() && item.find("kind")->asString() == "native") {
                    if (id == IDC_INSFx) {
                        setStatus("Un instrumento nativo no es un efecto: usa Insertar instrumento");
                    } else {
                        std::string nid = item.find("nativeId") ? item.find("nativeId")->asString() : "";
                        auto p = obj();
                        p.set("trackId", json::Value::integer(g_selTrack));
                        p.set("instrumentId", json::Value::str(nid));
                        auto r = exec("instrument.set_native", p);
                        setStatus(r.ok ? ("Instrumento nativo insertado: " + nid) : std::string("Error: ") + r.error.code + " " + r.error.message);
                        if (r.ok) {
                            brTouchRecent(item);
                            saveClipColors();
                            refreshTracks();
                        }
                    }
                } else {
                    std::string fmt = item.find("format") ? item.find("format")->asString() : "vst3";
                    std::string path = item.find("path") ? item.find("path")->asString() : "";
                    std::string classId = item.find("classId") ? item.find("classId")->asString() : "";
                    json::Value p = obj();
                    p.set("trackId", json::Value::integer(g_selTrack));
                    p.set("path", json::Value::str(path));
                    if (!classId.empty()) p.set("classId", json::Value::str(classId));
                    auto r = (id == IDC_INSINST) ? exec(fmt == "clap" ? "instrument.set_clap" : "instrument.set_vst3", p)
                                                : exec("effects.add_plugin", [&] {
                                                      auto q = p;
                                                      q.set("format", json::Value::str(fmt));
                                                      return q;
                                                  }());
                    setStatus(r.ok ? "Insertado en la pista" : std::string("Error: ") + r.error.code + " " + r.error.message);
                    if (r.ok) {
                        brTouchRecent(item);
                        saveClipColors();
                    }
                }
            }
        } else if (id == IDC_SAMPLES) {
            char exeBuf[MAX_PATH] = {};
            GetModuleFileNameA(nullptr, exeBuf, MAX_PATH);
            std::string exeDir = fs::path(exeBuf).parent_path().string();
            auto p = obj();
            json::Value dirs = json::Value::array();
            dirs.push(json::Value::str(exeDir));
            p.set("directories", std::move(dirs));
            g_d.allowDir(exeDir); // accion explicita: indexar samples junto al ejecutable
            auto r = exec("library.index", p);
            if (r.ok) {
                g_brSamples.clear();
                if (r.result.find("entries"))
                    for (const auto& e : r.result.find("entries")->asArray()) g_brSamples.push_back(e);
                int64_t adHocCount = r.result.find("count") ? r.result.find("count")->asInt() : 0;
                // Fusionar bibliotecas registradas (persistentes) si las hay.
                int64_t libCount = 0;
                auto sp = obj();
                sp.set("limit", json::Value::integer(5000));
                auto srch = exec("library.search", sp);
                if (srch.ok && srch.result.isArray()) {
                    for (const auto& e : srch.result.asArray()) {
                        std::string ep = e.find("path") ? e.find("path")->asString() : "";
                        bool dup = false;
                        for (const auto& cur : g_brSamples)
                            if (cur.find("path") && cur.find("path")->asString() == ep) dup = true;
                        if (!dup && e.find("libraryId")) {
                            g_brSamples.push_back(e);
                            ++libCount;
                        }
                    }
                }
                setBrowserCategory(1);
                setStatus("Samples: " + std::to_string(adHocCount) + " ad-hoc, " +
                          std::to_string(libCount) + " de bibliotecas registradas");
            } else setStatus("Error: " + r.error.code);
        } else if (id == IDC_NEWMASTERLANE) {
            auto p = obj();
            p.set("trackId", json::Value::integer(0));
            p.set("target", json::Value::str("masterGainDb"));
            auto r = exec("automation.create", p);
            setStatus(r.ok ? "Lane master creada" : std::string("Error: ") + r.error.code + " " + r.error.message);
            refreshAutomation();
        } else if (id == IDC_NEWSENDLANE) {
            if (g_selTrack == 0) setStatus("Selecciona una pista primero");
            else {
                const TrackInfo* bus = nullptr;
                for (const auto& tt : g_tracks) if (tt.kind == "bus") { bus = &tt; break; }
                if (!bus) setStatus("Sin bus: crea una pista bus (track.create kind=bus) primero");
                else {
                    auto p = obj();
                    p.set("trackId", json::Value::integer(g_selTrack));
                    p.set("target", json::Value::str("sendDb"));
                    p.set("effectId", json::Value::integer(bus->id));
                    auto r = exec("automation.create", p);
                    setStatus(r.ok ? ("Lane de envio a " + bus->name + " creada") : std::string("Error: ") + r.error.code + " " + r.error.message);
                    refreshAutomation();
                }
            }
        } else if (id == IDC_AUTOSNAP) {
            g_autoSnapOn = !g_autoSnapOn;
            if (HWND sb = GetDlgItem(hwnd, IDC_AUTOSNAP)) SetWindowTextA(sb, g_autoSnapOn ? "Snap: si" : "Snap: no");
            setStatus(g_autoSnapOn ? "Snap de puntos: activado (rejilla 480)" : "Snap de puntos: desactivado");
        } else if (id == IDC_AUTOCURVE) {
            if (g_selLaneIdx < 0 || g_selLaneIdx >= static_cast<int>(g_autoLanes.asArray().size())) {
                setStatus("Selecciona una lane primero");
            } else {
                const auto& lane = g_autoLanes.asArray()[static_cast<size_t>(g_selLaneIdx)];
                std::set<int64_t> targets = g_selAutoPoints;
                if (targets.empty() && g_autoDragPoint != 0) targets.insert(g_autoDragPoint);
                std::string cur = "linear";
                for (const auto& pt : lane.find("points")->asArray())
                    if (targets.count(pt.find("id")->asInt())) { cur = pt.find("curve") ? pt.find("curve")->asString() : std::string("linear"); break; }
                std::string nxt = cur == "linear" ? "smooth" : (cur == "smooth" ? "step" : "linear");
                if (HWND cb = GetDlgItem(hwnd, IDC_AUTOCURVE))
                    SetWindowTextA(cb, nxt == "linear" ? "Curva: lineal" : (nxt == "smooth" ? "Curva: suave" : "Curva: escalonada"));
                int changed = 0;
                for (int64_t pid : targets) {
                    auto p = obj();
                    p.set("laneId", json::Value::integer(lane.find("id")->asInt()));
                    p.set("pointId", json::Value::integer(pid));
                    p.set("curve", json::Value::str(nxt));
                    if (exec("automation.update_point", p).ok) ++changed;
                }
                setStatus("Curva: " + nxt + " (" + std::to_string(changed) + " puntos)");
                refreshAutomation();
            }
        } else if (id == IDC_AUTODUP) {
            if (g_selLaneIdx < 0 || g_selLaneIdx >= static_cast<int>(g_autoLanes.asArray().size())) {
                setStatus("Selecciona una lane primero");
            } else {
                const auto& lane = g_autoLanes.asArray()[static_cast<size_t>(g_selLaneIdx)];
                int made = 0;
                for (const auto& pt : lane.find("points")->asArray()) {
                    int64_t pid = pt.find("id")->asInt();
                    if (!g_selAutoPoints.empty() && !g_selAutoPoints.count(pid)) continue;
                    auto p = obj();
                    p.set("laneId", json::Value::integer(lane.find("id")->asInt()));
                    p.set("tick", json::Value::integer(pt.find("tick")->asInt() + 1920));
                    p.set("value", json::Value::number(pt.find("value")->asDouble()));
                    if (pt.find("curve")) p.set("curve", *pt.find("curve"));
                    if (exec("automation.add_point", p).ok) ++made;
                }
                setStatus("Puntos duplicados (+1920 ticks): " + std::to_string(made));
                refreshAutomation();
            }
        } else if (id == IDC_AUTOCOPY) {
            if (g_selLaneIdx < 0 || g_selLaneIdx >= static_cast<int>(g_autoLanes.asArray().size())) {
                setStatus("Selecciona una lane primero");
            } else {
                const auto& lane = g_autoLanes.asArray()[static_cast<size_t>(g_selLaneIdx)];
                g_autoClipboard.clear();
                for (const auto& pt : lane.find("points")->asArray()) {
                    int64_t pid = pt.find("id")->asInt();
                    if (!g_selAutoPoints.empty() && !g_selAutoPoints.count(pid)) continue;
                    g_autoClipboard.push_back({pid, pt.find("tick")->asInt(), pt.find("value")->asDouble(),
                                               pt.find("curve") ? pt.find("curve")->asString() : std::string("linear")});
                }
                setStatus("Copiados " + std::to_string(g_autoClipboard.size()) + " puntos");
            }
        } else if (id == IDC_AUTOPASTE) {
            if (g_autoClipboard.empty()) setStatus("Nada que pegar (copia puntos primero)");
            else if (g_selLaneIdx < 0 || g_selLaneIdx >= static_cast<int>(g_autoLanes.asArray().size())) setStatus("Selecciona una lane destino");
            else {
                const auto& lane = g_autoLanes.asArray()[static_cast<size_t>(g_selLaneIdx)];
                int64_t delta = g_posTick - g_autoClipboard[0].tick;
                int made = 0;
                for (const auto& cp : g_autoClipboard) {
                    auto p = obj();
                    p.set("laneId", json::Value::integer(lane.find("id")->asInt()));
                    p.set("tick", json::Value::integer(std::max<int64_t>(0, cp.tick + delta)));
                    p.set("value", json::Value::number(cp.value));
                    p.set("curve", json::Value::str(cp.curve));
                    if (exec("automation.add_point", p).ok) ++made;
                }
                setStatus("Puntos pegados en el playhead: " + std::to_string(made));
                refreshAutomation();
            }
        } else if (id == IDC_NEWLANE) {
            if (g_selTrack == 0) { setStatus("Selecciona una pista primero"); return 0; }
            auto p = obj();
            p.set("trackId", json::Value::integer(g_selTrack));
            p.set("target", json::Value::str("gainDb"));
            auto r = exec("automation.create", p);
            setStatus(r.ok ? "Lane creada" : std::string("Error: ") + r.error.code + " " + r.error.message);
            refreshAutomation();
        } else if (id == IDC_BROWSERLIST && HIWORD(wp) == LBN_SELCHANGE) {
            int idx = g_browserList ? static_cast<int>(SendMessageA(g_browserList, LB_GETCURSEL, 0, 0)) : -1;
            updateBrowserInfo(idx);
        } else if (id == IDC_BROWSERLIST && HIWORD(wp) == LBN_DBLCLK) {
            int idx = g_browserList ? static_cast<int>(SendMessageA(g_browserList, LB_GETCURSEL, 0, 0)) : -1;
            if (idx >= 0 && idx < static_cast<int>(g_brItems.size())) {
                const auto& item = g_brItems[static_cast<size_t>(idx)];
                if (brItemIsSample(item)) {
                    auto p = obj();
                    p.set("path", json::Value::str(item.find("path")->asString()));
                    auto r = exec("audio.preview", p);
                    setStatus(r.ok ? ("Preview: " + item.find("label")->asString()) : std::string("Preview error: ") + r.error.code);
                } else if (HWND ib = GetDlgItem(hwnd, IDC_INSINST)) {
                    PostMessageA(ib, BM_CLICK, 0, 0);
                }
            }
        } else if (id == IDC_AUTOLANES && HIWORD(wp) == LBN_SELCHANGE) {
            int idx = static_cast<int>(SendMessageA(g_autoLaneList, LB_GETCURSEL, 0, 0));
            g_selLaneIdx = idx;
            if (g_autoCanvas) InvalidateRect(g_autoCanvas, nullptr, TRUE);
        } else if (id == IDC_LEARNSTART) {
            int idx = g_learnList ? static_cast<int>(SendMessageA(g_learnList, LB_GETCURSEL, 0, 0)) : -1;
            if (idx >= 0 && idx < static_cast<int>(g_lessonIds.size())) {
                auto p = obj();
                p.set("lessonId", json::Value::str(g_lessonIds[static_cast<size_t>(idx)]));
                auto r = exec("learn.start", p);
                if (r.ok && g_learnStep && r.result.find("step"))
                    SetWindowTextA(g_learnStep, r.result.find("step")->find("instruction")->asString().c_str());
                setStatus(r.ok ? "Leccion iniciada" : std::string("Error: ") + r.error.code);
            }
        } else if (id == IDC_LEARNCHECK) {
            auto r = exec("learn.check", obj());
            if (r.ok) {
                if (r.result.find("lessonComplete") && r.result.find("lessonComplete")->asBool()) {
                    if (g_learnStep) SetWindowTextA(g_learnStep, "Leccion completada. Enhorabuena!");
                    setStatus("Leccion completada");
                } else if (r.result.find("stepComplete") && r.result.find("stepComplete")->asBool()) {
                    if (g_learnStep && r.result.find("step"))
                        SetWindowTextA(g_learnStep, r.result.find("step")->find("instruction")->asString().c_str());
                    setStatus("Paso superado");
                } else {
                    if (g_learnStep && r.result.find("step"))
                        SetWindowTextA(g_learnStep, ("Sigue: " + r.result.find("step")->find("hint")->asString()).c_str());
                    setStatus("Paso aun no completado");
                }
            } else setStatus(std::string("Error: ") + r.error.code);
        } else if (id == IDC_LEARNPAUSE) {
            auto st = exec("learn.state", obj());
            bool paused = st.ok && st.result.find("paused") && st.result.find("paused")->asBool();
            auto p = obj();
            p.set("paused", json::Value::boolean(!paused));
            exec("learn.pause", p);
            setStatus(!paused ? "Leccion pausada" : "Leccion reanudada");
        } else if (id == IDC_LEARNSKIP) {
            exec("learn.skip", obj());
            setStatus("Leccion omitida");
        } else if (id == IDC_LEARNRESET) {
            int idx = g_learnList ? static_cast<int>(SendMessageA(g_learnList, LB_GETCURSEL, 0, 0)) : -1;
            if (idx >= 0 && idx < static_cast<int>(g_lessonIds.size())) {
                auto p = obj();
                p.set("lessonId", json::Value::str(g_lessonIds[static_cast<size_t>(idx)]));
                exec("learn.reset", p);
                setStatus("Leccion reiniciada");
            }
        } else if (id == IDC_TUTORASK) {
            char buf[512] = {};
            if (g_tutorQ) GetWindowTextA(g_tutorQ, buf, sizeof(buf));
            auto p = obj();
            p.set("question", json::Value::str(buf));
            const char* moduleNames[6] = {"playlist", "rack", "piano", "mixer", "automation", "learn"};
            p.set("module", json::Value::str(moduleNames[std::max(0, std::min(5, g_wsActive))]));
            auto r = std::move(exec("tutor.ask", p));
            if (r.ok) {
                g_tutorProposals = r.result.find("proposals") ? *r.result.find("proposals") : json::Value::array();
                std::string txt = r.result.find("answer")->asString();
                txt += "\r\n\r\n[modo: " + r.result.find("mode")->asString() + "]";
                if (!g_tutorProposals.asArray().empty())
                    txt += "\r\nPropuesta: " + g_tutorProposals.asArray()[0].find("label")->asString();
                if (g_tutorA) SetWindowTextA(g_tutorA, txt.c_str());
                setStatus("Tutor (" + r.result.find("mode")->asString() + ")");
            } else setStatus(std::string("Error del tutor: ") + r.error.code);
        } else if (id == IDC_TUTORAPPLY) {
            if (g_tutorProposals.asArray().empty()) {
                setStatus("Pregunta primero al tutor");
            } else {
                const auto& prop = g_tutorProposals.asArray()[0];
                auto p = obj();
                p.set("command", json::Value::str(prop.find("command")->asString()));
                p.set("params", *prop.find("params"));
                auto r = exec("tutor.apply", p);
                setStatus(r.ok ? "Recomendacion aplicada" : std::string("Error: ") + r.error.code + " " + r.error.message);
                refreshTracks();
                refreshClipsCache();
            }
        }
        return 0;
    }
    if (msg == WM_SIZE) {
        int w = LOWORD(lp), h = HIWORD(lp);
        int contentW = std::max(200, w - kContentX - 10);
        int contentH = std::max(120, h - 118);
        if (g_status) MoveWindow(g_status, 10, std::max(80, h - 30), std::max(100, w - 20), 22, TRUE);
        for (auto& c : g_ws) if (c) MoveWindow(c, 0, 78, w, std::max(100, h - 108), TRUE);
        if (g_tempoLcd) MoveWindow(g_tempoLcd, std::max(970, w - 318), 8, 150, 28, TRUE);
        if (g_masterMeter) MoveWindow(g_masterMeter, std::max(1128, w - 160), 8, 152, 28, TRUE);
        // Sidebar: browser arriba, listas abajo (se estiran con la altura)
        int sbBottom = std::max(300, h - 38);
        if (g_sidebar) MoveWindow(g_sidebar, 8, 78, 208, sbBottom - 78, TRUE);
        if (g_clipList) MoveWindow(g_clipList, 16, sbBottom - 122, 192, 104, TRUE);
        if (g_lblClip) MoveWindow(g_lblClip, 16, sbBottom - 140, 192, 16, TRUE);
        if (g_trackList) MoveWindow(g_trackList, 16, sbBottom - 240, 192, 84, TRUE);
        if (g_lblTrack) MoveWindow(g_lblTrack, 16, sbBottom - 258, 192, 16, TRUE);
        if (HWND pvb = GetDlgItem(hwnd, IDC_PREVIEW)) MoveWindow(pvb, 16, sbBottom - 286, 94, 24, TRUE);
        if (HWND fvb = GetDlgItem(hwnd, IDC_FAVBR)) MoveWindow(fvb, 114, sbBottom - 286, 94, 24, TRUE);
        if (g_brInfo) MoveWindow(g_brInfo, 16, sbBottom - 332, 192, 44, TRUE);
        if (g_browserList) MoveWindow(g_browserList, 16, 214, 192, std::max(50, sbBottom - 332 - 6 - 214), TRUE);
        // Lienzos de workspace
        if (g_arrCanvas) MoveWindow(g_arrCanvas, kContentX, 104, contentW, std::max(120, h - 134), TRUE);
        if (g_roll) MoveWindow(g_roll, kContentX, 104, contentW, std::max(120, h - 134), TRUE);
        if (g_rackCanvas) MoveWindow(g_rackCanvas, kContentX, 104, contentW, std::max(120, h - 134), TRUE);
        if (g_mixCanvas) MoveWindow(g_mixCanvas, kContentX, 88, contentW, contentH, TRUE);
        if (g_autoCanvas) MoveWindow(g_autoCanvas, kContentX + 242, 104, std::max(200, contentW - 242), std::max(120, h - 134), TRUE);
        if (g_tutorA) MoveWindow(g_tutorA, kContentX + 322, 234, std::max(200, w - kContentX - 340), std::max(120, h - 270), TRUE);
        if (g_tutorQ) MoveWindow(g_tutorQ, kContentX + 322, 200, std::max(180, w - kContentX - 460), 26, TRUE);
        if (g_tutorAskBtn) MoveWindow(g_tutorAskBtn, std::max(kContentX + 322, w - 128), 200, 110, 26, TRUE);
        if (g_learnStep) MoveWindow(g_learnStep, kContentX + 322, 92, std::max(200, w - kContentX - 340), 66, TRUE);
        return 0;
    }
    if (msg == WM_DESTROY) {
        KillTimer(hwnd, 1);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static std::unique_ptr<daw::audio::WasapiEngine> g_previewEngine;
static void attachAudioHooks() {
    g_engine = std::make_unique<daw::audio::WasapiEngine>();
    daw::audio::WasapiEngine* eng = g_engine.get();
    g_d.transport.publish = [eng](const Project& proj) -> std::optional<std::string> {
        std::string e;
        if (!eng->publish(proj, ".", e)) return e;
        return std::nullopt;
    };
    g_d.transport.play = [eng]() -> std::optional<std::string> {
        std::string e;
        if (!eng->play(e)) return e;
        return std::nullopt;
    };
    g_d.transport.stop = [eng]() { eng->stopPlayback(); };
    g_d.transport.isPlaying = [eng]() { return eng->isPlaying(); };
    g_d.transport.positionTicks = [eng]() -> int64_t {
        int sr = eng->sampleRate();
        return sr > 0 ? daw::audio::samplesToTicks(g_d.project(), eng->positionSamples(), sr) : 0;
    };
    g_d.transport.seekTicks = [eng](int64_t tick) {
        int sr = eng->sampleRate();
        if (sr > 0) eng->seekSamples(daw::audio::ticksToSamples(g_d.project(), tick, sr));
    };
    g_d.transport.setMonitorRing = [eng](std::shared_ptr<daw::audio::SampleRing> ring) { eng->setMonitorRing(ring); };
    g_d.transport.openEditor = [eng](int64_t trackId, int64_t effectId, uint64_t parentHwnd) -> std::optional<std::string> {
        std::string e;
        if (!eng->openEditorFor(trackId, effectId, reinterpret_cast<void*>(static_cast<uintptr_t>(parentHwnd)), e)) return e;
        return std::nullopt;
    };
    g_d.transport.closeEditor = [eng](int64_t trackId, int64_t effectId) { return eng->closeEditorFor(trackId, effectId); };
    g_d.transport.capturePluginState = [eng](int64_t trackId, int64_t effectId, std::string& out, std::string& e) {
        return eng->capturePluginStateFor(trackId, effectId, out, e);
    };
    // Preview de audio: instancia WASAPI separada (no interrumpe el transporte principal).
    g_d.transport.previewPlay = [](const std::string& path) -> std::optional<std::string> {
        daw::audio::WavData wav;
        std::string werr;
        if (!daw::audio::readWav(path, wav, werr)) return werr;
        if (!g_previewEngine) g_previewEngine = std::make_unique<daw::audio::WasapiEngine>();
        Project pr;
        pr.sampleRate = wav.sampleRate > 0 ? wav.sampleRate : 48000;
        Track t;
        t.kind = TrackKind::Audio;
        t.name = "Preview";
        AudioClip c;
        c.id = 1000000;
        c.name = fs::path(path).filename().string();
        c.sourcePath = path;
        c.lengthTicks = std::max<int64_t>(1, pr.secondsToTicks(wav.durationSeconds()));
        t.audioClips.push_back(c);
        pr.tracks.push_back(std::move(t));
        std::string err;
        if (!g_previewEngine->publish(pr, ".", err)) return err;
        if (!g_previewEngine->play(err)) return err;
        return std::nullopt;
    };
    g_d.transport.previewStop = []() {
        if (g_previewEngine) g_previewEngine->stopPlayback();
    };
    g_d.transport.previewIsPlaying = []() {
        return g_previewEngine && g_previewEngine->isPlaying();
    };
    g_d.transport.deviceName = [eng]() { return eng->deviceName(); };
    g_d.transport.sampleRate = [eng]() { return eng->sampleRate(); };
    std::string err;
    if (eng->start(-1, err)) g_d.transport.publish(g_d.project());
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR lpCmdLine, int nShow) {
    loadClipColors();
    // Progreso de aprendizaje persistente por usuario (%LOCALAPPDATA%\DAWAI).
    {
        char buf[MAX_PATH] = {};
        if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buf))) {
            std::string dir = std::string(buf) + "\\DAWAI";
            CreateDirectoryA(dir.c_str(), nullptr);
            _putenv_s("DAWAI_LEARN_PROGRESS", (dir + "\\learn-progress.json").c_str());
        }
    }
    WNDCLASSA wc{};
    wc.lpfnWndProc = rollWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = "DawPianoRoll";
    RegisterClassA(&wc);
    WNDCLASSA ac{};
    ac.lpfnWndProc = arrWndProc;
    ac.hInstance = hInstance;
    ac.lpszClassName = "DawArrangement";
    RegisterClassA(&ac);
    WNDCLASSA mc{};
    mc.lpfnWndProc = mixWndProc;
    mc.hInstance = hInstance;
    mc.lpszClassName = "DawMixer";
    RegisterClassA(&mc);
    WNDCLASSA rkc{};
    rkc.lpfnWndProc = rackWndProc;
    rkc.hInstance = hInstance;
    rkc.lpszClassName = "DawChannelRack";
    RegisterClassA(&rkc);
    WNDCLASSA auc{};
    auc.lpfnWndProc = autoWndProc;
    auc.hInstance = hInstance;
    auc.lpszClassName = "DawAutomation";
    RegisterClassA(&auc);
    WNDCLASSA sc{};
    sc.lpfnWndProc = settingsProc;
    sc.hInstance = hInstance;
    sc.lpszClassName = "DawSettings";
    RegisterClassA(&sc);
    WNDCLASSA wcw{};
    wcw.lpfnWndProc = welcomeProc;
    wcw.hInstance = hInstance;
    wcw.lpszClassName = "DawWelcome";
    RegisterClassA(&wcw);
    WNDCLASSA mmwc{};
    mmwc.lpfnWndProc = masterMeterProc;
    mmwc.hInstance = hInstance;
    mmwc.lpszClassName = "DawMasterMeter";
    RegisterClassA(&mmwc);
    WNDCLASSA lcdwc{};
    lcdwc.lpfnWndProc = lcdProc;
    lcdwc.hInstance = hInstance;
    lcdwc.lpszClassName = "DawLCD";
    RegisterClassA(&lcdwc);
    g_font = CreateFontA(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_fontBold = CreateFontA(-12, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_fontTiny = CreateFontA(-9, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_fontLogo = CreateFontA(-19, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    WNDCLASSA mainwc{};
    mainwc.lpfnWndProc = mainWndProc;
    mainwc.hInstance = hInstance;
    mainwc.lpszClassName = "DawMainWindow";
    mainwc.hbrBackground = CreateSolidBrush(RGB(26, 26, 32));
    RegisterClassA(&mainwc);

    attachAudioHooks();
    // Proyecto de demostración editable (creado por comandos, como haría un agente).
    {
        auto p = obj();
        p.set("kind", json::Value::str("midi"));
        p.set("name", json::Value::str("Lead GUI"));
        auto tr = exec("track.create", p);
        if (tr.ok) {
            g_selTrack = tr.result.find("id")->asInt();
            auto cp = obj();
            cp.set("trackId", json::Value::integer(g_selTrack));
            cp.set("lengthTicks", json::Value::integer(3840));
            auto cr = exec("midi.create_clip", cp);
            if (cr.ok) {
                g_selClip = cr.result.find("id")->asInt();
                const int pitches[4] = {69, 72, 76, 79};
                for (int i = 0; i < 4; ++i) {
                    auto np = obj();
                    np.set("trackId", json::Value::integer(g_selTrack));
                    np.set("clipId", json::Value::integer(g_selClip));
                    np.set("pitch", json::Value::integer(pitches[i]));
                    np.set("startTick", json::Value::integer(i * 960));
                    np.set("lengthTicks", json::Value::integer(480));
                    np.set("velocity", json::Value::integer(110));
                    exec("midi.add_note", np);
                }
            }
        }
        // Segunda pista de demostracion (bajo) para ver Playlist/Rack/Mixer con varios canales.
        auto p2 = obj();
        p2.set("kind", json::Value::str("midi"));
        p2.set("name", json::Value::str("Bajo GUI"));
        auto tr2 = exec("track.create", p2);
        if (tr2.ok && g_selTrack != 0) {
            int64_t tid2 = tr2.result.find("id")->asInt();
            auto cp2 = obj();
            cp2.set("trackId", json::Value::integer(tid2));
            cp2.set("lengthTicks", json::Value::integer(3840));
            auto cr2 = exec("midi.create_clip", cp2);
            if (cr2.ok) {
                int64_t cid2 = cr2.result.find("id")->asInt();
                const int bassNotes[4] = {45, 45, 48, 43};
                for (int i = 0; i < 4; ++i) {
                    auto np = obj();
                    np.set("trackId", json::Value::integer(tid2));
                    np.set("clipId", json::Value::integer(cid2));
                    np.set("pitch", json::Value::integer(bassNotes[i]));
                    np.set("startTick", json::Value::integer(i * 960));
                    np.set("lengthTicks", json::Value::integer(700));
                    np.set("velocity", json::Value::integer(105));
                    exec("midi.add_note", np);
                }
            }
            // Automation de demostracion en la pista principal (gainDb).
            auto ap = obj();
            ap.set("trackId", json::Value::integer(g_selTrack));
            ap.set("target", json::Value::str("gainDb"));
            auto ar = exec("automation.create", ap);
            if (ar.ok && ar.result.find("id")) {
                int64_t laneId = ar.result.find("id")->asInt();
                const int64_t at[3] = {0, 1920, 3840};
                const double av[3] = {0.0, -6.0, 0.0};
                for (int i = 0; i < 3; ++i) {
                    auto pp = obj();
                    pp.set("laneId", json::Value::integer(laneId));
                    pp.set("tick", json::Value::integer(at[i]));
                    pp.set("value", json::Value::number(av[i]));
                    exec("automation.add_point", pp);
                }
            }
        }
    }

    g_main = CreateWindowA("DawMainWindow", "DAWAI - AI-Native DAW",
                           WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1280, 740,
                           nullptr, nullptr, hInstance, nullptr);
    if (!g_main) return 1;
    ShowWindow(g_main, nShow);
    UpdateWindow(g_main);
    setWorkspace(0);
    refreshTracks();
    refreshClipsCache();
    refreshAutomation();
    setStatus("GUI por dispatcher: todo lo que ves existe tambien en MCP/API. Espacio = reproducir/parar.");
    // Abrir proyecto pasado como argumento: daw-gui.exe proyecto.daw.json
    {
        std::string arg = lpCmdLine ? lpCmdLine : "";
        std::string path;
        if (!arg.empty()) {
            if (arg[0] == '"') {
                size_t end = arg.find('"', 1);
                if (end != std::string::npos) path = arg.substr(1, end - 1);
            } else {
                size_t end = arg.find(' ');
                path = arg.substr(0, end == std::string::npos ? arg.size() : end);
            }
        }
        if (!path.empty()) {
            allowParentDir(path);
            auto p = obj();
            p.set("path", json::Value::str(path));
            auto r = exec("project.load", p);
            if (r.ok) {
                g_waveCache.clear();
                g_selTrack = 0;
                g_selClip = 0;
                g_selClips.clear();
                g_selNote = 0;
                g_selLaneIdx = -1;
                refreshTracks();
                refreshClipsCache();
                refreshAutomation();
                refreshMarkers();
                if (!g_tracks.empty()) {
                    g_selTrack = g_tracks[0].id;
                    refreshTracks();
                    refreshClipsCache();
                }
                setStatus("Proyecto cargado: " + path);
            } else {
                setStatus(std::string("No se pudo cargar ") + path + ": " + r.error.code + " " + r.error.message);
            }
        }
    }

    // Bienvenida solo en la primera ejecucion (sin progreso guardado).
    {
        auto st = exec("learn.state", obj());
        bool firstRun = st.ok && st.result.find("completedLessons") &&
                        st.result.find("completedLessons")->asArray().empty() &&
                        st.result.find("skippedLessons") &&
                        st.result.find("skippedLessons")->asArray().empty();
        if (firstRun && !g_welcomeWin) {
            g_welcomeWin = CreateWindowExA(WS_EX_DLGMODALFRAME, "DawWelcome", "Bienvenido a DAWAI",
                                           WS_POPUP | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, 470, 180,
                                           g_main, nullptr, hInstance, nullptr);
            if (g_welcomeWin) ShowWindow(g_welcomeWin, SW_SHOW);
        }
    }

    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return static_cast<int>(msg.wParam);
}
