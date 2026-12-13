// GUI Win32 profesional (Fase 5): espacios de trabajo sobre el dispatcher.
// Toda acción pasa por exec() -> Dispatcher (paridad GUI/API §5): la GUI es
// un cliente más de la misma API que MCP, API JSONL, scripting y extensiones.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <filesystem>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>
#include "audio/Wasapi.hpp"
#include "core/Commands.hpp"

#pragma comment(linker, "/SUBSYSTEM:WINDOWS")
#pragma comment(lib, "comdlg32.lib")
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
static HWND g_learnList = nullptr;
static HWND g_learnStep = nullptr;
static HWND g_tutorQ = nullptr;
static HWND g_tutorA = nullptr;
static HWND g_tabs[6] = {};
static HWND g_ws[6] = {};
static int g_wsActive = 0; // 0 Arrangement 1 PianoRoll 2 Mixer 3 Automation 4 Browser 5 Learn

static int64_t g_selTrack = 0;
static int64_t g_selClip = 0;
static int64_t g_selNote = 0;
static int64_t g_posTick = 0;
static bool g_recording = false;

struct Palette { COLORREF bg, panel, text, accent, grid, midi, audio, sel, danger; };
static const Palette kDark{ RGB(24,26,32), RGB(34,37,46), RGB(225,228,235), RGB(80,160,255), RGB(52,56,68), RGB(80,160,255), RGB(90,200,140), RGB(255,190,60), RGB(240,90,90) };
static const Palette kLight{ RGB(243,244,247), RGB(255,255,255), RGB(30,32,38), RGB(30,110,220), RGB(200,205,215), RGB(30,120,230), RGB(30,160,90), RGB(230,150,20), RGB(210,50,50) };
static bool g_darkTheme = true;
static const Palette& pal() { return g_darkTheme ? kDark : kLight; }

struct TrackInfo {
    int64_t id = 0;
    std::string name, kind;
    double gainDb = 0, pan = 0;
    bool mute = false, solo = false;
};
static std::vector<TrackInfo> g_tracks;
struct ClipInfo {
    int64_t trackId = 0, id = 0;
    bool audio = false;
    std::string name;
    int64_t start = 0, len = 0;
};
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
static json::Value obj() { return json::Value::object(); }
static void setStatus(const std::string& s) {
    if (g_status) SetWindowTextA(g_status, s.c_str());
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
    char buf[384];
    std::snprintf(buf, sizeof(buf), "stateVersion=%lld  posicion=%lld ticks  tempo=%.1f  %s%s",
                  static_cast<long long>(g_d.stateVersion()),
                  static_cast<long long>(g_posTick),
                  r.result.find("tempoBpm")->asDouble(),
                  r.result.find("playing")->asBool() ? "[reproduciendo] " : "",
                  g_recording ? "[GRABANDO]" : "");
    setStatus(buf);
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
    if (g_selTrack != 0) {
        auto p = obj();
        p.set("trackId", json::Value::integer(g_selTrack));
        auto r = exec("automation.list", p);
        if (r.ok) g_autoLanes = r.result;
    }
    if (g_autoLaneList) {
        SendMessageA(g_autoLaneList, LB_RESETCONTENT, 0, 0);
        int idx = 0;
        for (const auto& l : g_autoLanes.asArray()) {
            std::string label = l.find("target")->asString();
            if (label == "fxParam")
                label += " fx" + std::to_string(l.find("effectId")->asInt()) + " p" + std::to_string(l.find("paramId")->asInt());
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

// ---------------- Piano Roll ----------------
static const int kPitchHi = 84;
static const int kPitchLo = 36;
static int64_t rollStartTick() {
    for (const auto& c : g_clips) if (c.id == g_selClip) return c.start;
    return 0;
}
static int64_t rollVisibleTicks() {
    for (const auto& c : g_clips) if (c.id == g_selClip) return std::max<int64_t>(1920, c.len);
    return 3840;
}
static int tickToX(int64_t tick, const RECT& rc) {
    double t = static_cast<double>(tick - rollStartTick()) / static_cast<double>(rollVisibleTicks());
    return static_cast<int>(rc.left + t * (rc.right - rc.left));
}
static int64_t xToTick(int x, const RECT& rc) {
    double t = (rc.right > rc.left) ? static_cast<double>(x - rc.left) / (rc.right - rc.left) : 0;
    return rollStartTick() + static_cast<int64_t>(t * static_cast<double>(rollVisibleTicks()));
}
static int pitchToY(int pitch, const RECT& rc) {
    int rows = kPitchHi - kPitchLo + 1;
    double t = static_cast<double>(kPitchHi - pitch) / rows;
    return static_cast<int>(rc.top + t * (rc.bottom - rc.top));
}
static int yToPitch(int y, const RECT& rc) {
    int rows = kPitchHi - kPitchLo + 1;
    double t = (rc.bottom > rc.top) ? static_cast<double>(y - rc.top) / (rc.bottom - rc.top) : 0;
    int p = kPitchHi - static_cast<int>(t * rows);
    return std::max(kPitchLo, std::min(kPitchHi, p));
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
static bool g_dragging = false;
static int64_t g_dragNote = 0;
static int64_t g_dragStartTick = 0;
static int g_dragStartPitch = 0;
static int g_dragMouseX = 0, g_dragMouseY = 0;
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
static LRESULT CALLBACK rollWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH bg = CreateSolidBrush(pal().bg);
        FillRect(hdc, &rc, bg);
        DeleteObject(bg);
        HPEN grid = CreatePen(PS_SOLID, 1, pal().grid);
        HPEN oldPen = static_cast<HPEN>(SelectObject(hdc, grid));
        for (int p2 = kPitchLo; p2 <= kPitchHi; p2 += 12) {
            int y = pitchToY(p2, rc);
            MoveToEx(hdc, rc.left, y, nullptr);
            LineTo(hdc, rc.right, y);
        }
        int64_t startT = rollStartTick();
        int64_t vis = rollVisibleTicks();
        for (int64_t t = (startT / 960) * 960; t <= startT + vis; t += 960) {
            int x = tickToX(t, rc);
            MoveToEx(hdc, x, rc.top, nullptr);
            LineTo(hdc, x, rc.bottom);
        }
        SelectObject(hdc, oldPen);
        DeleteObject(grid);
        int64_t clipStart = rollStartTick();
        for (const auto& n : currentNotes()) {
            int x1 = tickToX(clipStart + n.startTick, rc);
            int x2 = tickToX(clipStart + n.startTick + n.lengthTicks, rc);
            int y1 = pitchToY(n.pitch + 1, rc);
            int y2 = pitchToY(n.pitch, rc);
            bool sel = (n.id == g_selNote);
            HBRUSH br = CreateSolidBrush(sel ? pal().sel : pal().midi);
            RECT nr{x1 + 1, y1 + 1, std::max(x1 + 2, x2 - 1), std::max(y1 + 2, y2 - 1)};
            FillRect(hdc, &nr, br);
            DeleteObject(br);
        }
        // Playhead
        int px = tickToX(g_posTick, rc);
        if (px >= rc.left && px <= rc.right) {
            HPEN ph = CreatePen(PS_SOLID, 2, pal().danger);
            HPEN op = static_cast<HPEN>(SelectObject(hdc, ph));
            MoveToEx(hdc, px, rc.top, nullptr);
            LineTo(hdc, px, rc.bottom);
            SelectObject(hdc, op);
            DeleteObject(ph);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_DELETE && g_selNote != 0) {
        auto p = obj();
        p.set("trackId", json::Value::integer(g_selTrack));
        p.set("clipId", json::Value::integer(g_selClip));
        p.set("noteId", json::Value::integer(g_selNote));
        exec("midi.delete_note", p);
        g_selNote = 0;
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        SetFocus(hwnd);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        int pitch = 0;
        int64_t tickRel = 0;
        if (MidiNote* hit = hitNote(mx, my, rc, pitch, tickRel)) {
            g_selNote = hit->id;
            g_dragging = true;
            g_dragNote = hit->id;
            g_dragStartTick = hit->startTick;
            g_dragStartPitch = hit->pitch;
            g_dragMouseX = mx;
            g_dragMouseY = my;
            SetCapture(hwnd);
        } else if (g_selClip != 0) {
            int64_t tick = xToTick(mx, rc) - rollStartTick();
            tick = (tick / 120) * 120;
            int newPitch = yToPitch(my, rc);
            auto p = obj();
            p.set("trackId", json::Value::integer(g_selTrack));
            p.set("clipId", json::Value::integer(g_selClip));
            p.set("pitch", json::Value::integer(newPitch));
            p.set("startTick", json::Value::integer(std::max<int64_t>(0, tick)));
            p.set("lengthTicks", json::Value::integer(480));
            p.set("velocity", json::Value::integer(100));
            auto r = exec("midi.add_note", p);
            setStatus(r.ok ? "Nota añadida (pitch " + std::to_string(newPitch) + ")" : std::string("Error: ") + r.error.code);
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        return 0;
    }
    if (msg == WM_MOUSEMOVE && g_dragging) { InvalidateRect(hwnd, nullptr, TRUE); return 0; }
    if (msg == WM_LBUTTONUP && g_dragging) {
        g_dragging = false;
        ReleaseCapture();
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        int64_t newTickRel = g_dragStartTick + (xToTick(mx, rc) - xToTick(g_dragMouseX, rc));
        int newPitch = std::max(kPitchLo, std::min(kPitchHi, g_dragStartPitch + (yToPitch(g_dragMouseY, rc) - yToPitch(my, rc))));
        if (newTickRel != g_dragStartTick || newPitch != g_dragStartPitch) {
            auto p = obj();
            p.set("trackId", json::Value::integer(g_selTrack));
            p.set("clipId", json::Value::integer(g_selClip));
            p.set("noteId", json::Value::integer(g_dragNote));
            p.set("pitch", json::Value::integer(newPitch));
            p.set("startTick", json::Value::integer(std::max<int64_t>(0, newTickRel)));
            auto r = exec("midi.update_note", p);
            setStatus(r.ok ? "Nota movida" : std::string("Error: ") + r.error.code);
        }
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
            auto p = obj();
            p.set("trackId", json::Value::integer(g_selTrack));
            p.set("clipId", json::Value::integer(g_selClip));
            p.set("noteId", json::Value::integer(hit->id));
            auto r = exec("midi.delete_note", p);
            setStatus(r.ok ? "Nota eliminada" : std::string("Error: ") + r.error.code);
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

// ---------------- Arrangement ----------------
static const int kArrHeaderW = 170;
static int64_t arrMaxTick() {
    int64_t m = 3840;
    for (const auto& c : g_clips) m = std::max(m, c.start + c.len);
    return m;
}
static bool g_arrDrag = false;
static int64_t g_arrDragClip = 0;
static int64_t g_arrDragStart = 0;
static int g_arrDragX = 0;
static LRESULT CALLBACK arrWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    const int rowH = 34;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH bg = CreateSolidBrush(pal().bg);
        FillRect(hdc, &rc, bg);
        DeleteObject(bg);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, pal().text);
        int64_t maxTick = arrMaxTick();
        auto tickToX = [&](int64_t t) {
            double f = maxTick > 0 ? static_cast<double>(t) / static_cast<double>(maxTick) : 0;
            return static_cast<int>(kArrHeaderW + f * (rc.right - kArrHeaderW - 4));
        };
        // Cabecera de pista + lane
        for (size_t i = 0; i < g_tracks.size(); ++i) {
            int y0 = static_cast<int>(i) * rowH;
            if (y0 > rc.bottom) break;
            RECT hr{kArrHeaderW, y0, rc.right, y0 + rowH - 2};
            HBRUSH lane = CreateSolidBrush(g_tracks[i].id == g_selTrack ? pal().panel : pal().bg);
            FillRect(hdc, &hr, lane);
            DeleteObject(lane);
            TextOutA(hdc, 8, y0 + 9, g_tracks[i].name.c_str(), static_cast<int>(g_tracks[i].name.size()));
            for (const auto& c : g_clips) {
                if (c.trackId != g_tracks[i].id) continue;
                int x1 = tickToX(c.start), x2 = tickToX(c.start + c.len);
                bool sel = (c.id == g_selClip && c.trackId == g_selTrack);
                HBRUSH br = CreateSolidBrush(sel ? pal().sel : (c.audio ? pal().audio : pal().midi));
                RECT cr{x1 + 1, y0 + 3, std::max(x1 + 2, x2 - 1), y0 + rowH - 5};
                FillRect(hdc, &cr, br);
                DeleteObject(br);
                if (x2 - x1 > 60) TextOutA(hdc, x1 + 6, y0 + 9, c.name.c_str(), static_cast<int>(c.name.size()));
            }
        }
        int px = tickToX(g_posTick);
        if (px >= kArrHeaderW && px <= rc.right) {
            HPEN ph = CreatePen(PS_SOLID, 2, pal().danger);
            HPEN op = static_cast<HPEN>(SelectObject(hdc, ph));
            MoveToEx(hdc, px, 0, nullptr);
            LineTo(hdc, px, rc.bottom);
            SelectObject(hdc, op);
            DeleteObject(ph);
        }
        char hint[64];
        std::snprintf(hint, sizeof(hint), "ticks 0..%lld", static_cast<long long>(maxTick));
        TextOutA(hdc, kArrHeaderW + 6, 2, hint, static_cast<int>(std::strlen(hint)));
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        int row = my / rowH;
        if (row < 0 || row >= static_cast<int>(g_tracks.size())) return 0;
        int64_t tid = g_tracks[static_cast<size_t>(row)].id;
        int64_t maxTick = arrMaxTick();
        int64_t tick = static_cast<int64_t>(static_cast<double>(mx - kArrHeaderW) /
                                            std::max(1, static_cast<int>(rc.right - kArrHeaderW - 4)) * static_cast<double>(maxTick));
        if (mx > kArrHeaderW) {
            for (const auto& c : g_clips) {
                if (c.trackId == tid && tick >= c.start && tick < c.start + c.len) {
                    g_selTrack = tid;
                    g_selClip = c.id;
                    g_dragging = false;
                    g_arrDrag = true;
                    g_arrDragClip = c.id;
                    g_arrDragStart = c.start;
                    g_arrDragX = mx;
                    SetCapture(hwnd);
                    refreshTracks();
                    refreshClipsCache();
                    InvalidateRect(hwnd, nullptr, TRUE);
                    if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
                    return 0;
                }
            }
            // Doble clic se trata en LBUTTONDBLCLK; aqui: seleccionar pista.
            g_selTrack = tid;
            g_selClip = 0;
            refreshTracks();
            refreshClipsCache();
            refreshAutomation();
            InvalidateRect(hwnd, nullptr, TRUE);
            if (g_roll) InvalidateRect(g_roll, nullptr, TRUE);
        }
        return 0;
    }
    if (msg == WM_LBUTTONDBLCLK) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        int row = my / rowH;
        if (row < 0 || row >= static_cast<int>(g_tracks.size())) return 0;
        const auto& t = g_tracks[static_cast<size_t>(row)];
        if (t.kind != "midi") { setStatus("Doble clic: crea un clip solo en pistas MIDI"); return 0; }
        int64_t maxTick = arrMaxTick();
        int64_t tick = static_cast<int64_t>(static_cast<double>(mx - kArrHeaderW) /
                                            std::max(1, static_cast<int>(rc.right - kArrHeaderW - 4)) * static_cast<double>(maxTick));
        tick = (tick / 1920) * 1920;
        auto p = obj();
        p.set("trackId", json::Value::integer(t.id));
        p.set("startTick", json::Value::integer(std::max<int64_t>(0, tick)));
        p.set("lengthTicks", json::Value::integer(3840));
        auto r = exec("midi.create_clip", p);
        if (r.ok) {
            g_selTrack = t.id;
            g_selClip = r.result.find("id")->asInt();
            setStatus("Clip creado en " + t.name);
        } else setStatus(std::string("Error: ") + r.error.code);
        refreshTracks();
        refreshClipsCache();
        return 0;
    }
    if (msg == WM_MOUSEMOVE && g_arrDrag) { InvalidateRect(hwnd, nullptr, TRUE); return 0; }
    if (msg == WM_LBUTTONUP && g_arrDrag) {
        g_arrDrag = false;
        ReleaseCapture();
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int64_t maxTick = arrMaxTick();
        int64_t delta = static_cast<int64_t>(static_cast<double>(mx - g_arrDragX) /
                                             std::max(1, static_cast<int>(rc.right - kArrHeaderW - 4)) * static_cast<double>(maxTick));
        int64_t newStart = std::max<int64_t>(0, g_arrDragStart + delta);
        newStart = (newStart / 120) * 120;
        const ClipInfo* clip = nullptr;
        for (const auto& c : g_clips) if (c.id == g_arrDragClip) clip = &c;
        if (clip && newStart != g_arrDragStart) {
            auto p = obj();
            p.set("trackId", json::Value::integer(clip->trackId));
            p.set("clipId", json::Value::integer(clip->id));
            p.set("kind", json::Value::str(clip->audio ? "audio" : "midi"));
            p.set("newStartTick", json::Value::integer(newStart));
            auto r = exec("clip.move", p);
            setStatus(r.ok ? "Clip movido" : std::string("Error: ") + r.error.code);
            refreshClipsCache();
        }
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

// ---------------- Mixer ----------------
static int g_mixDragTrack = -1;
static bool g_mixDragPan = false;
static LRESULT CALLBACK mixWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    const int stripW = 96;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH bg = CreateSolidBrush(pal().bg);
        FillRect(hdc, &rc, bg);
        DeleteObject(bg);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, pal().text);
        int faderTop = 70, faderH = 220;
        for (size_t i = 0; i < g_tracks.size(); ++i) {
            const auto& t = g_tracks[i];
            int x0 = static_cast<int>(i) * stripW + 8;
            if (x0 + stripW > rc.right) break;
            bool sel = t.id == g_selTrack;
            HBRUSH panel = CreateSolidBrush(sel ? pal().panel : pal().bg);
            RECT pr{x0, 4, x0 + stripW - 8, rc.bottom - 8};
            FillRect(hdc, &pr, panel);
            DeleteObject(panel);
            std::string nm = t.name.substr(0, 12);
            TextOutA(hdc, x0 + 6, 10, nm.c_str(), static_cast<int>(nm.size()));
            // Pan (horizontal)
            int panX0 = x0 + 10, panX1 = x0 + stripW - 18;
            int panKnob = panX0 + static_cast<int>((t.pan + 1.0) / 2.0 * (panX1 - panX0));
            HBRUSH knob = CreateSolidBrush(t.mute ? pal().danger : pal().accent);
            RECT kr{panKnob - 5, 34, panKnob + 5, 48};
            FillRect(hdc, &kr, knob);
            DeleteObject(knob);
            TextOutA(hdc, x0 + 6, 52, t.solo ? "PAN S" : "PAN", 5);
            // Fader (vertical, -60..+6 dB)
            double frac = (t.gainDb + 60.0) / 66.0;
            frac = std::max(0.0, std::min(1.0, frac));
            int fy = faderTop + static_cast<int>((1.0 - frac) * faderH);
            HPEN ln = CreatePen(PS_SOLID, 2, pal().grid);
            HPEN ol = static_cast<HPEN>(SelectObject(hdc, ln));
            MoveToEx(hdc, x0 + stripW / 2, faderTop, nullptr);
            LineTo(hdc, x0 + stripW / 2, faderTop + faderH);
            SelectObject(hdc, ol);
            DeleteObject(ln);
            HBRUSH fh = CreateSolidBrush(t.mute ? pal().danger : pal().sel);
            RECT fr{x0 + stripW / 2 - 16, fy - 7, x0 + stripW / 2 + 16, fy + 7};
            FillRect(hdc, &fr, fh);
            DeleteObject(fh);
            char db[32];
            std::snprintf(db, sizeof(db), "%.1f dB", t.gainDb);
            TextOutA(hdc, x0 + 14, faderTop + faderH + 12, db, static_cast<int>(std::strlen(db)));
            // M / S
            const char* labels[2] = {"M", "S"};
            for (int k = 0; k < 2; ++k) {
                bool on = k == 0 ? t.mute : t.solo;
                HBRUSH bb = CreateSolidBrush(on ? pal().sel : pal().panel);
                RECT br{x0 + 12 + k * 30, faderTop + faderH + 34, x0 + 38 + k * 30, faderTop + faderH + 56};
                FillRect(hdc, &br, bb);
                DeleteObject(bb);
                TextOutA(hdc, br.left + 9, br.top + 4, labels[k], 1);
            }
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        int idx = (mx - 8) / stripW;
        if (idx < 0 || idx >= static_cast<int>(g_tracks.size())) return 0;
        const auto& t = g_tracks[static_cast<size_t>(idx)];
        g_selTrack = t.id;
        int x0 = idx * stripW + 8;
        // Botones M/S
        int faderTop = 70, faderH = 220;
        for (int k = 0; k < 2; ++k) {
            RECT br{x0 + 12 + k * 30, faderTop + faderH + 34, x0 + 38 + k * 30, faderTop + faderH + 56};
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
        if (my >= 30 && my <= 52) { g_mixDragPan = true; g_mixDragTrack = idx; }
        else { g_mixDragPan = false; g_mixDragTrack = idx; }
        SetCapture(hwnd);
        // Aplicar valor inmediato al clic en fader/pan
        SendMessageA(hwnd, WM_MOUSEMOVE, wp, lp);
        return 0;
    }
    if (msg == WM_MOUSEMOVE && g_mixDragTrack >= 0) {
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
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
            int faderTop = 70, faderH = 220;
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

// ---------------- Automation ----------------
static int64_t g_autoDragPoint = 0;
static bool g_autoDragging = false;
static void autoRange(const std::string& target, double& lo, double& hi) {
    if (target == "pan") { lo = -1; hi = 1; }
    else if (target == "fxParam") { lo = 0; hi = 1; }
    else { lo = -60; hi = 6; }
}
static LRESULT CALLBACK autoWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH bg = CreateSolidBrush(pal().bg);
        FillRect(hdc, &rc, bg);
        DeleteObject(bg);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, pal().text);
        if (g_selLaneIdx < 0 || g_selLaneIdx >= static_cast<int>(g_autoLanes.asArray().size())) {
            TextOutA(hdc, 16, 16, "Selecciona o crea una lane (boton Nueva lane).", 45);
            EndPaint(hwnd, &ps);
            return 0;
        }
        const auto& lane = g_autoLanes.asArray()[static_cast<size_t>(g_selLaneIdx)];
        std::string target = lane.find("target")->asString();
        double lo = -60, hi = 6;
        autoRange(target, lo, hi);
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
            HBRUSH br = CreateSolidBrush(pal().sel);
            Ellipse(hdc, x - 6, y - 6, x + 6, y + 6);
            DeleteObject(br);
        }
        char label[128];
        std::snprintf(label, sizeof(label), "lane %s (tick 0..%lld)", target.c_str(), static_cast<long long>(maxTick));
        TextOutA(hdc, 20, 4, label, static_cast<int>(std::strlen(label)));
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN) {
        if (g_selLaneIdx < 0 || g_selLaneIdx >= static_cast<int>(g_autoLanes.asArray().size())) return 0;
        const auto& lane = g_autoLanes.asArray()[static_cast<size_t>(g_selLaneIdx)];
        std::string target = lane.find("target")->asString();
        double lo = -60, hi = 6;
        autoRange(target, lo, hi);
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
                    g_autoDragPoint = pt.find("id")->asInt();
                    g_autoDragging = true;
                    SetCapture(hwnd);
                }
                return 0;
            }
        }
        if (msg == WM_RBUTTONDOWN) return 0;
        // Crear punto
        int64_t tick = static_cast<int64_t>(static_cast<double>(mx - 20) / std::max(1, static_cast<int>(rc.right - 40)) * static_cast<double>(maxTick));
        tick = std::max<int64_t>(0, (tick / 120) * 120);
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
    if (msg == WM_LBUTTONUP && g_autoDragging) {
        g_autoDragging = false;
        ReleaseCapture();
        if (g_selLaneIdx < 0 || g_selLaneIdx >= static_cast<int>(g_autoLanes.asArray().size())) return 0;
        const auto& lane = g_autoLanes.asArray()[static_cast<size_t>(g_selLaneIdx)];
        std::string target = lane.find("target")->asString();
        double lo = -60, hi = 6;
        autoRange(target, lo, hi);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int mx = static_cast<short>(LOWORD(lp));
        int my = static_cast<short>(HIWORD(lp));
        int64_t maxTick = 3840;
        for (const auto& pt : lane.find("points")->asArray())
            maxTick = std::max(maxTick, pt.find("tick")->asInt());
        int64_t tick = static_cast<int64_t>(static_cast<double>(mx - 20) / std::max(1, static_cast<int>(rc.right - 40)) * static_cast<double>(maxTick));
        tick = std::max<int64_t>(0, (tick / 120) * 120);
        double v = hi - (static_cast<double>(my - 20) / std::max(1, static_cast<int>(rc.bottom - 40))) * (hi - lo);
        v = std::max(lo, std::min(hi, v));
        auto p = obj();
        p.set("laneId", json::Value::integer(lane.find("id")->asInt()));
        p.set("pointId", json::Value::integer(g_autoDragPoint));
        p.set("tick", json::Value::integer(tick));
        p.set("value", json::Value::number(v));
        auto r = exec("automation.update_point", p);
        setStatus(r.ok ? "Punto movido" : std::string("Error: ") + r.error.code);
        refreshAutomation();
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

// ---------------- IDs de control ----------------
enum {
    IDC_PLAY = 1001, IDC_STOP, IDC_RECORD, IDC_ADDTRACK, IDC_SAVE, IDC_LOAD, IDC_RENDER, IDC_EDITOR, IDC_SETTINGS,
    IDC_TRACKS, IDC_CLIPS,
    IDC_TAB0 = 1100, IDC_TAB1, IDC_TAB2, IDC_TAB3, IDC_TAB4, IDC_TAB5,
    IDC_SCANPLUGINS, IDC_BROWSERLIST, IDC_INSINST, IDC_INSFx, IDC_IDXINFRA,
    IDC_AUTOLANES, IDC_NEWLANE,
    IDC_LEARNLIST, IDC_LEARNSTART, IDC_LEARNCHECK, IDC_LEARNSKIP, IDC_LEARNRESET, IDC_LEARNPAUSE,
    IDC_TUTORQ, IDC_TUTORASK, IDC_TUTORAPPLY, IDC_TUTORA,
    IDC_SAMPLES
};

struct WsVisibilityCtx {
    int active;
};
static BOOL CALLBACK wsEnumProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<WsVisibilityCtx*>(lp);
    int id = GetDlgCtrlID(hwnd);
    int wsOfControl = -1;
    if (id == IDC_TRACKS || id == IDC_CLIPS || hwnd == g_arrCanvas) wsOfControl = 0;
    else if (hwnd == g_roll) wsOfControl = 1;
    else if (hwnd == g_mixCanvas) wsOfControl = 2;
    else if (id == IDC_AUTOLANES || id == IDC_NEWLANE || hwnd == g_autoCanvas) wsOfControl = 3;
    else if (id == IDC_SCANPLUGINS || id == IDC_INSINST || id == IDC_INSFx || id == IDC_SAMPLES || id == IDC_BROWSERLIST) wsOfControl = 4;
    else if (id == IDC_LEARNLIST || id == IDC_LEARNSTART || id == IDC_LEARNCHECK || id == IDC_LEARNPAUSE ||
             id == IDC_LEARNSKIP || id == IDC_LEARNRESET || id == IDC_TUTORQ || id == IDC_TUTORASK ||
             id == IDC_TUTORAPPLY || id == IDC_TUTORA || hwnd == g_learnStep) wsOfControl = 5;
    if (wsOfControl >= 0) ShowWindow(hwnd, wsOfControl == ctx->active ? SW_SHOW : SW_HIDE);
    return TRUE;
}

static void setWorkspace(int idx) {
    g_wsActive = idx;
    for (int i = 0; i < 6; ++i) {
        if (g_tabs[i]) {
            bool on = i == idx;
            SendMessageA(g_tabs[i], BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
        }
    }
    WsVisibilityCtx ctx{idx};
    if (g_main) EnumChildWindows(g_main, wsEnumProc, reinterpret_cast<LPARAM>(&ctx));
    if (idx == 0) { refreshTracks(); refreshClipsCache(); }
    if (idx == 2) { refreshTracks(); if (g_mixCanvas) InvalidateRect(g_mixCanvas, nullptr, TRUE); }
    if (idx == 3) refreshAutomation();
    if (g_roll && idx == 1) InvalidateRect(g_roll, nullptr, TRUE);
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

// ---------------- Main ----------------
static LRESULT CALLBACK mainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    static const char* kTabNames[6] = {"Arrangement", "Piano Roll", "Mixer", "Automation", "Browser", "Learn"};
    if (msg == WM_CREATE) {
        // Fila 1: transporte y proyecto
        CreateWindowA("BUTTON", "Reproducir", WS_CHILD | WS_VISIBLE, 10, 8, 100, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PLAY)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Parar", WS_CHILD | WS_VISIBLE, 118, 8, 80, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_STOP)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Grabar", WS_CHILD | WS_VISIBLE, 206, 8, 80, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RECORD)), nullptr, nullptr);
        CreateWindowA("BUTTON", "+ Pista MIDI", WS_CHILD | WS_VISIBLE, 294, 8, 110, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ADDTRACK)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Guardar", WS_CHILD | WS_VISIBLE, 412, 8, 84, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SAVE)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Cargar", WS_CHILD | WS_VISIBLE, 504, 8, 84, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LOAD)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Render WAV", WS_CHILD | WS_VISIBLE, 596, 8, 100, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RENDER)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Editor", WS_CHILD | WS_VISIBLE, 704, 8, 76, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_EDITOR)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Ajustes", WS_CHILD | WS_VISIBLE, 788, 8, 84, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SETTINGS)), nullptr, nullptr);
        // Fila 2: pestanas de espacio de trabajo
        for (int i = 0; i < 6; ++i) {
            g_tabs[i] = CreateWindowA("BUTTON", kTabNames[i],
                                      WS_CHILD | WS_VISIBLE | BS_PUSHLIKE, 10 + i * 118, 44, 112, 26, hwnd,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TAB0 + i)), nullptr, nullptr);
        }
        g_status = CreateWindowA("STATIC", "Listo", WS_CHILD | WS_VISIBLE, 10, 700, 1200, 22, hwnd, nullptr, nullptr, nullptr);

        // Contenedores de workspace
        const char* wsNames[6] = {"Arrangement", "PianoRoll", "Mixer", "Automation", "Browser", "Learn"};
        for (int i = 0; i < 6; ++i) {
            g_ws[i] = CreateWindowA("STATIC", "", WS_CHILD, 0, 78, 1260, 620, hwnd, nullptr, nullptr, nullptr);
            (void)wsNames[i];
        }
        // Arrangement
        g_trackList = CreateWindowA("LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_BORDER | LBS_NOTIFY, 10, 88, 220, 220, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TRACKS)), nullptr, nullptr);
        g_clipList = CreateWindowA("LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_BORDER | LBS_NOTIFY, 10, 318, 220, 170, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CLIPS)), nullptr, nullptr);
        g_arrCanvas = CreateWindowA("DawArrangement", "", WS_CHILD | WS_VISIBLE | WS_BORDER, 242, 88, 1000, 400, hwnd, nullptr, nullptr, nullptr);
        // Piano Roll
        g_roll = CreateWindowA("DawPianoRoll", "", WS_CHILD | WS_BORDER, 10, 88, 1240, 520, hwnd, nullptr, nullptr, nullptr);
        // Mixer
        g_mixCanvas = CreateWindowA("DawMixer", "", WS_CHILD | WS_BORDER, 10, 88, 1240, 520, hwnd, nullptr, nullptr, nullptr);
        // Automation
        g_autoLaneList = CreateWindowA("LISTBOX", "", WS_CHILD | WS_BORDER | LBS_NOTIFY, 10, 88, 240, 200, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_AUTOLANES)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Nueva lane gainDb", WS_CHILD, 10, 296, 240, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_NEWLANE)), nullptr, nullptr);
        g_autoCanvas = CreateWindowA("DawAutomation", "", WS_CHILD | WS_BORDER, 262, 88, 990, 520, hwnd, nullptr, nullptr, nullptr);
        // Browser
        CreateWindowA("BUTTON", "Escanear plugins", WS_CHILD, 10, 88, 150, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SCANPLUGINS)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Insertar instrumento", WS_CHILD, 170, 88, 170, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_INSINST)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Insertar efecto", WS_CHILD, 350, 88, 140, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_INSFx)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Indexar samples", WS_CHILD, 500, 88, 150, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SAMPLES)), nullptr, nullptr);
        g_browserList = CreateWindowA("LISTBOX", "", WS_CHILD | WS_BORDER | LBS_NOTIFY, 10, 126, 1050, 420, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BROWSERLIST)), nullptr, nullptr);
        // Learn + Tutor
        g_learnList = CreateWindowA("LISTBOX", "", WS_CHILD | WS_BORDER | LBS_NOTIFY, 10, 88, 300, 150, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LEARNLIST)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Empezar", WS_CHILD, 10, 246, 90, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LEARNSTART)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Comprobar paso", WS_CHILD, 108, 246, 120, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LEARNCHECK)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Pausar", WS_CHILD, 236, 246, 80, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LEARNPAUSE)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Omitir", WS_CHILD, 10, 282, 90, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LEARNSKIP)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Reiniciar", WS_CHILD, 108, 282, 100, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LEARNRESET)), nullptr, nullptr);
        g_learnStep = CreateWindowA("STATIC", "(sin leccion activa)", WS_CHILD | WS_VISIBLE, 330, 92, 700, 60, hwnd, nullptr, nullptr, nullptr);
        CreateWindowA("STATIC", "Tutor IA - pregunta:", WS_CHILD, 330, 180, 200, 22, hwnd, nullptr, nullptr, nullptr);
        g_tutorQ = CreateWindowA("EDIT", "", WS_CHILD | WS_BORDER, 330, 206, 620, 26, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TUTORQ)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Preguntar", WS_CHILD, 960, 206, 110, 26, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TUTORASK)), nullptr, nullptr);
        g_tutorA = CreateWindowA("EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_READONLY | WS_VSCROLL, 330, 240, 740, 220, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TUTORA)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Aplicar recomendacion", WS_CHILD, 330, 470, 200, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TUTORAPPLY)), nullptr, nullptr);

        SetTimer(hwnd, 1, 300, nullptr);
        return 0;
    }
    if (msg == WM_TIMER) {
        refreshTransportLabel();
        if (g_recording) {
            auto st = exec("recording.status", obj());
            if (st.ok && st.result.find("active") && !st.result.find("active")->asBool()) g_recording = false;
        }
        if (g_arrCanvas && g_wsActive == 0) InvalidateRect(g_arrCanvas, nullptr, FALSE);
        if (g_roll && g_wsActive == 1) InvalidateRect(g_roll, nullptr, FALSE);
        return 0;
    }
    if (msg == WM_KEYDOWN) {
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
            if (g_wsActive == 2) refreshTracks();
            if (g_wsActive == 5) {
                // refrescar lecciones
                auto lst = exec("learn.list", obj());
                if (lst.ok && g_learnList) {
                    SendMessageA(g_learnList, LB_RESETCONTENT, 0, 0);
                    g_lessonIds.clear();
                    int idx = 0;
                    for (const auto& l : lst.result.asArray()) {
                        std::string label = l.find("title")->asString();
                        if (l.find("completed")->asBool()) label += " [completada]";
                        int w = static_cast<int>(SendMessageA(g_learnList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())));
                        SendMessageA(g_learnList, LB_SETITEMDATA, w, idx);
                        g_lessonIds.push_back(l.find("id")->asString());
                        ++idx;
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
        if (id == IDC_PLAY) {
            auto r = exec("transport.play", obj());
            setStatus(r.ok ? "Reproduciendo" : std::string("Error: ") + r.error.code + " " + r.error.message);
        } else if (id == IDC_STOP) {
            exec("transport.stop", obj());
            setStatus("Parado");
        } else if (id == IDC_RECORD) {
            if (!g_recording) {
                if (g_selTrack == 0) { setStatus("Selecciona una pista para grabar"); return 0; }
                auto p = obj();
                p.set("trackId", json::Value::integer(g_selTrack));
                p.set("monitor", json::Value::boolean(false));
                auto r = exec("recording.start", p);
               g_recording = r.ok;
                setStatus(r.ok ? "Grabando..." : std::string("Error: ") + r.error.code + " " + r.error.message);
            } else {
                auto p = obj();
                p.set("trackId", json::Value::integer(g_selTrack));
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
                auto p = obj();
                p.set("path", json::Value::str(buf));
                auto r = exec("project.load", p);
                if (r.ok) {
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
            auto r = exec("plugin.scan", obj());
            g_browserItems.clear();
            if (g_browserList) SendMessageA(g_browserList, LB_RESETCONTENT, 0, 0);
            if (r.ok) {
                for (const auto& e : r.result.find("plugins")->asArray()) {
                    std::string label = e.find("name") && e.find("name")->isString() && !e.find("name")->asString().empty()
                                            ? e.find("name")->asString()
                                            : std::string("(sin nombre)");
                    std::string fmt = e.find("format") ? e.find("format")->asString() : "?";
                    bool loadable = e.find("loadable") && e.find("loadable")->asBool();
                    label += " [" + fmt + "]" + (loadable ? "" : " (no cargable)") ;
                    if (e.find("latencySamples")) label += " lat=" + std::to_string(e.find("latencySamples")->asInt());
                    if (g_browserList) {
                        int w = static_cast<int>(SendMessageA(g_browserList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())));
                        SendMessageA(g_browserList, LB_SETITEMDATA, w, static_cast<LPARAM>(g_browserItems.size()));
                    }
                    g_browserItems.push_back(e);
                }
                setStatus("Escaneo completo: " + std::to_string(g_browserItems.size()) + " clases");
            } else setStatus(std::string("Error de escaneo: ") + r.error.code);
        } else if (id == IDC_INSINST || id == IDC_INSFx) {
            int idx = g_browserList ? static_cast<int>(SendMessageA(g_browserList, LB_GETCURSEL, 0, 0)) : -1;
            if (idx < 0 || idx >= static_cast<int>(g_browserItems.size())) {
                setStatus("Selecciona un plugin del Browser primero");
            } else if (g_selTrack == 0) {
                setStatus("Selecciona una pista primero");
            } else {
                const auto& item = g_browserItems[static_cast<size_t>(idx)];
                std::string fmt = item.find("format")->asString();
                std::string path = item.find("path")->asString();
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
            }
        } else if (id == IDC_SAMPLES) {
            char exeBuf[MAX_PATH] = {};
            GetModuleFileNameA(nullptr, exeBuf, MAX_PATH);
            std::string exeDir = fs::path(exeBuf).parent_path().string();
            auto p = obj();
            json::Value dirs = json::Value::array();
            dirs.push(json::Value::str(exeDir));
            p.set("directories", std::move(dirs));
            auto r = exec("library.index", p);
            setStatus(r.ok ? ("Samples indexados: " + std::to_string(r.result.find("count")->asInt()))
                           : std::string("Error: ") + r.error.code);
        } else if (id == IDC_NEWLANE) {
            if (g_selTrack == 0) { setStatus("Selecciona una pista primero"); return 0; }
            auto p = obj();
            p.set("trackId", json::Value::integer(g_selTrack));
            p.set("target", json::Value::str("gainDb"));
            auto r = exec("automation.create", p);
            setStatus(r.ok ? "Lane creada" : std::string("Error: ") + r.error.code + " " + r.error.message);
            refreshAutomation();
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
        if (g_status) MoveWindow(g_status, 10, std::max(80, h - 30), std::max(100, w - 20), 22, TRUE);
        for (auto& c : g_ws) if (c) MoveWindow(c, 0, 78, w, std::max(100, h - 108), TRUE);
        if (g_trackList) MoveWindow(g_trackList, 10, 88, 220, 220, TRUE);
        if (g_clipList) MoveWindow(g_clipList, 10, 318, 220, 170, TRUE);
        if (g_arrCanvas) MoveWindow(g_arrCanvas, 242, 88, std::max(200, w - 262), std::max(120, h - 210), TRUE);
        if (g_roll) MoveWindow(g_roll, 10, 88, std::max(200, w - 20), std::max(120, h - 130), TRUE);
        if (g_mixCanvas) MoveWindow(g_mixCanvas, 10, 88, std::max(200, w - 20), std::max(120, h - 130), TRUE);
        if (g_autoCanvas) MoveWindow(g_autoCanvas, 262, 88, std::max(200, w - 282), std::max(120, h - 130), TRUE);
        if (g_browserList) MoveWindow(g_browserList, 10, 126, std::max(200, w - 20), std::max(120, h - 170), TRUE);
        return 0;
    }
    if (msg == WM_DESTROY) {
        KillTimer(hwnd, 1);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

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
    g_d.transport.deviceName = [eng]() { return eng->deviceName(); };
    g_d.transport.sampleRate = [eng]() { return eng->sampleRate(); };
    std::string err;
    if (eng->start(-1, err)) g_d.transport.publish(g_d.project());
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nShow) {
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
    WNDCLASSA mainwc{};
    mainwc.lpfnWndProc = mainWndProc;
    mainwc.hInstance = hInstance;
    mainwc.lpszClassName = "DawMainWindow";
    mainwc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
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
    }

    g_main = CreateWindowA("DawMainWindow", "AI-Native DAW - nucleo + GUI profesional",
                           WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1280, 760,
                           nullptr, nullptr, hInstance, nullptr);
    if (!g_main) return 1;
    ShowWindow(g_main, nShow);
    UpdateWindow(g_main);
    setWorkspace(0);
    refreshTracks();
    refreshClipsCache();
    refreshAutomation();
    setStatus("GUI por dispatcher: todo lo que ves existe tambien en MCP/API. Espacio = reproducir/parar.");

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
