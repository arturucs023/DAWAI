// GUI Win32 mínima (Fase 5 base): arrangement, piano roll y transporte.
// Toda edición pasa por el MISMO Dispatcher que MCP/API (paridad §2.1):
// esta ventana no toca el modelo directamente salvo a través de comandos.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>
#include "audio/Wasapi.hpp"
#include "core/Commands.hpp"

#pragma comment(linker, "/SUBSYSTEM:WINDOWS")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "avrt.lib")
#pragma comment(lib, "uuid.lib")

using namespace daw::core;
namespace json = daw::json;

static Dispatcher g_d;
static std::unique_ptr<daw::audio::WasapiEngine> g_engine;
static HWND g_main = nullptr;
static HWND g_trackList = nullptr;
static HWND g_clipList = nullptr;
static HWND g_status = nullptr;
static HWND g_roll = nullptr;

static int64_t g_selTrack = 0;
static int64_t g_selClip = 0;
static int64_t g_selNote = 0;

static CallContext guiCtx() {
    CallContext c;
    c.permissions = {"read", "edit", "delete", "export", "file"};
    c.confirm = true; // gesto explícito del usuario en la GUI
    return c;
}
static ExecResult exec(const std::string& cmd, json::Value params) {
    return g_d.execute(cmd, params, guiCtx());
}
static json::Value obj() { return json::Value::object(); }

static void setStatus(const std::string& s) {
    if (g_status) SetWindowTextA(g_status, s.c_str());
}

static void refreshTransportLabel() {
    auto r = exec("transport.get", obj());
    if (r.ok) {
        char buf[256];
        std::snprintf(buf, sizeof(buf), "stateVersion=%lld  posicion=%lld ticks  tempo=%.1f  %s",
                      static_cast<long long>(g_d.stateVersion()),
                      static_cast<long long>(r.result.find("positionTick")->asInt()),
                      r.result.find("tempoBpm")->asDouble(),
                      r.result.find("playing")->asBool() ? "[reproduciendo]" : "");
        setStatus(buf);
    }
}

// ---------------- Piano Roll ----------------
static const int kPitchHi = 84;
static const int kPitchLo = 36;
static int64_t rollStartTick() {
    auto r = exec("clip.list", [&] { auto p = obj(); p.set("trackId", json::Value::integer(g_selTrack)); return p; }());
    if (!r.ok) return 0;
    for (const auto& c : r.result.asArray())
        if (c.find("id")->asInt() == g_selClip) return c.find("startTick")->asInt();
    return 0;
}
static int64_t rollVisibleTicks() {
    auto r = exec("clip.list", [&] { auto p = obj(); p.set("trackId", json::Value::integer(g_selTrack)); return p; }());
    if (!r.ok) return 3840;
    for (const auto& c : r.result.asArray())
        if (c.find("id")->asInt() == g_selClip) return std::max<int64_t>(1920, c.find("lengthTicks")->asInt());
    return 3840;
}
static int tickToX(int64_t tick, const RECT& rc) {
    int64_t vis = rollVisibleTicks();
    double t = static_cast<double>(tick - rollStartTick()) / static_cast<double>(vis);
    return static_cast<int>(rc.left + t * (rc.right - rc.left));
}
static int64_t xToTick(int x, const RECT& rc) {
    int64_t vis = rollVisibleTicks();
    double t = (rc.right > rc.left) ? static_cast<double>(x - rc.left) / (rc.right - rc.left) : 0;
    return rollStartTick() + static_cast<int64_t>(t * static_cast<double>(vis));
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
        // Fondo
        HBRUSH bg = CreateSolidBrush(RGB(24, 26, 32));
        FillRect(hdc, &rc, bg);
        DeleteObject(bg);
        // Rejilla horizontal (octavas) y vertical (negras = 960 ticks)
        HPEN grid = CreatePen(PS_SOLID, 1, RGB(52, 56, 68));
        HPEN oldPen = static_cast<HPEN>(SelectObject(hdc, grid));
        for (int p = kPitchLo; p <= kPitchHi; p += 12) {
            int y = pitchToY(p, rc);
            MoveToEx(hdc, rc.left, y, nullptr);
            LineTo(hdc, rc.right, y);
        }
        int64_t startT = (rc.right > rc.left) ? rollStartTick() : 0;
        int64_t vis = rollVisibleTicks();
        for (int64_t t = (startT / 960) * 960; t <= startT + vis; t += 960) {
            int x = tickToX(t, rc);
            MoveToEx(hdc, x, rc.top, nullptr);
            LineTo(hdc, x, rc.bottom);
        }
        SelectObject(hdc, oldPen);
        DeleteObject(grid);
        // Notas
        int64_t clipStart = rollStartTick();
        for (const auto& n : currentNotes()) {
            int x1 = tickToX(clipStart + n.startTick, rc);
            int x2 = tickToX(clipStart + n.startTick + n.lengthTicks, rc);
            int y1 = pitchToY(n.pitch + 1, rc);
            int y2 = pitchToY(n.pitch, rc);
            bool sel = (n.id == g_selNote);
            HBRUSH br = CreateSolidBrush(sel ? RGB(255, 190, 60) : RGB(80, 160, 255));
            RECT nr{x1 + 1, y1 + 1, std::max(x1 + 2, x2 - 1), std::max(y1 + 2, y2 - 1)};
            FillRect(hdc, &nr, br);
            DeleteObject(br);
        }
        EndPaint(hwnd, &ps);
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
            tick = (tick / 120) * 120; // snap 120 ticks
            int newPitch = yToPitch(my, rc);
            auto p = obj();
            p.set("trackId", json::Value::integer(g_selTrack));
            p.set("clipId", json::Value::integer(g_selClip));
            p.set("pitch", json::Value::integer(newPitch));
            p.set("startTick", json::Value::integer(std::max<int64_t>(0, tick)));
            p.set("lengthTicks", json::Value::integer(480));
            p.set("velocity", json::Value::integer(100));
            auto r = exec("midi.add_note", p);
            if (r.ok) setStatus("Nota añadida (pitch " + std::to_string(newPitch) + ")");
            else setStatus(std::string("Error: ") + r.error.code);
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        return 0;
    }
    if (msg == WM_MOUSEMOVE && g_dragging) {
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }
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

// ---------------- listas ----------------
static void refreshTracks() {
    if (!g_trackList) return;
    SendMessageA(g_trackList, LB_RESETCONTENT, 0, 0);
    auto r = exec("track.list", obj());
    if (!r.ok) return;
    int selIdx = -1;
    int idx = 0;
    for (const auto& t : r.result.asArray()) {
        std::string label = t.find("name")->asString() + " [" + t.find("kind")->asString() + "]";
        int where = static_cast<int>(SendMessageA(g_trackList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())));
        SendMessageA(g_trackList, LB_SETITEMDATA, where, static_cast<LPARAM>(t.find("id")->asInt()));
        if (t.find("id")->asInt() == g_selTrack) selIdx = idx;
        ++idx;
    }
    if (selIdx >= 0) SendMessageA(g_trackList, LB_SETCURSEL, selIdx, 0);
    refreshTransportLabel();
}

static void refreshClips() {
    if (!g_clipList) return;
    SendMessageA(g_clipList, LB_RESETCONTENT, 0, 0);
    if (g_selTrack == 0) { InvalidateRect(g_roll, nullptr, TRUE); return; }
    auto p = obj();
    p.set("trackId", json::Value::integer(g_selTrack));
    auto r = exec("clip.list", p);
    if (!r.ok) { InvalidateRect(g_roll, nullptr, TRUE); return; }
    int selIdx = -1;
    int idx = 0;
    for (const auto& c : r.result.asArray()) {
        std::string label = c.find("name")->asString() + " (" + c.find("kind")->asString() + ")";
        int where = static_cast<int>(SendMessageA(g_clipList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())));
        SendMessageA(g_clipList, LB_SETITEMDATA, where, static_cast<LPARAM>(c.find("id")->asInt()));
        if (c.find("id")->asInt() == g_selClip) selIdx = idx;
        ++idx;
    }
    if (selIdx >= 0) SendMessageA(g_clipList, LB_SETCURSEL, selIdx, 0);
    InvalidateRect(g_roll, nullptr, TRUE);
}

enum {
    IDC_PLAY = 1001, IDC_STOP, IDC_TRACKS, IDC_CLIPS, IDC_SAVE, IDC_LOAD, IDC_ADDTRACK, IDC_RENDER, IDC_EDITOR
};

static bool browseSave(std::string& out) {
    char buf[MAX_PATH] = "proyecto.daw.json";
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_main;
    ofn.lpstrFilter = "Proyecto DAW (*.daw.json)\0*.daw.json\0Todos\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT;
    if (!GetSaveFileNameA(&ofn)) return false;
    out = buf;
    return true;
}
static bool browseOpen(std::string& out) {
    char buf[MAX_PATH] = "";
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_main;
    ofn.lpstrFilter = "Proyecto DAW (*.daw.json)\0*.daw.json\0Todos\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST;
    if (!GetOpenFileNameA(&ofn)) return false;
    out = buf;
    return true;
}

static LRESULT CALLBACK mainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CREATE) {
        CreateWindowA("BUTTON", "Reproducir", WS_CHILD | WS_VISIBLE, 10, 10, 110, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PLAY)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Parar", WS_CHILD | WS_VISIBLE, 130, 10, 90, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_STOP)), nullptr, nullptr);
        CreateWindowA("BUTTON", "+ Pista MIDI", WS_CHILD | WS_VISIBLE, 230, 10, 130, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ADDTRACK)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Guardar", WS_CHILD | WS_VISIBLE, 370, 10, 90, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SAVE)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Cargar", WS_CHILD | WS_VISIBLE, 470, 10, 90, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LOAD)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Render WAV", WS_CHILD | WS_VISIBLE, 570, 10, 120, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RENDER)), nullptr, nullptr);
        CreateWindowA("BUTTON", "Editor", WS_CHILD | WS_VISIBLE, 700, 10, 90, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_EDITOR)), nullptr, nullptr);
        g_trackList = CreateWindowA("LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_BORDER | LBS_NOTIFY, 10, 55, 220, 180, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TRACKS)), nullptr, nullptr);
        g_clipList = CreateWindowA("LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_BORDER | LBS_NOTIFY, 10, 245, 220, 140, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CLIPS)), nullptr, nullptr);
        g_roll = CreateWindowA("DawPianoRoll", "", WS_CHILD | WS_VISIBLE | WS_BORDER, 245, 55, 820, 330, hwnd, nullptr, nullptr, nullptr);
        g_status = CreateWindowA("STATIC", "Listo", WS_CHILD | WS_VISIBLE, 10, 480, 1050, 24, hwnd, nullptr, nullptr, nullptr);
        SetTimer(hwnd, 1, 300, nullptr);
        return 0;
    }
    if (msg == WM_TIMER) {
        refreshTransportLabel();
        return 0;
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == IDC_PLAY) {
            auto r = exec("transport.play", obj());
            setStatus(r.ok ? "Reproduciendo" : std::string("Error: ") + r.error.code + " " + r.error.message);
        } else if (id == IDC_STOP) {
            exec("transport.stop", obj());
            setStatus("Parado");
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
                refreshClips();
            }
        } else if (id == IDC_TRACKS && HIWORD(wp) == LBN_SELCHANGE) {
            int idx = static_cast<int>(SendMessageA(g_trackList, LB_GETCURSEL, 0, 0));
            if (idx >= 0) {
                g_selTrack = static_cast<int64_t>(SendMessageA(g_trackList, LB_GETITEMDATA, idx, 0));
                g_selClip = 0;
                g_selNote = 0;
                refreshClips();
            }
        } else if (id == IDC_CLIPS && HIWORD(wp) == LBN_SELCHANGE) {
            int idx = static_cast<int>(SendMessageA(g_clipList, LB_GETCURSEL, 0, 0));
            if (idx >= 0) {
                g_selClip = static_cast<int64_t>(SendMessageA(g_clipList, LB_GETITEMDATA, idx, 0));
                g_selNote = 0;
                InvalidateRect(g_roll, nullptr, TRUE);
            }
        } else if (id == IDC_SAVE) {
            std::string path;
            if (browseSave(path)) {
                auto p = obj();
                p.set("path", json::Value::str(path));
                auto r = exec("project.save", p);
                setStatus(r.ok ? "Guardado" : std::string("Error: ") + r.error.code);
            }
        } else if (id == IDC_LOAD) {
            std::string path;
            if (browseOpen(path)) {
                auto p = obj();
                p.set("path", json::Value::str(path));
                auto r = exec("project.load", p);
                if (r.ok) {
                    setStatus("Cargado");
                    g_selTrack = 0; g_selClip = 0; g_selNote = 0;
                    refreshTracks();
                    refreshClips();
                } else setStatus(std::string("Error: ") + r.error.code + " " + r.error.message);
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
        } else if (id == IDC_RENDER) {
            std::string path;
            if (browseSave(path)) {
                auto p = obj();
                p.set("outputPath", json::Value::str(path));
                auto r = exec("render.offline", p);
                setStatus(r.ok ? "Render listo" : std::string("Error: ") + r.error.code);
            }
        }
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_DELETE && g_selNote != 0) {
        auto p = obj();
        p.set("trackId", json::Value::integer(g_selTrack));
        p.set("clipId", json::Value::integer(g_selClip));
        p.set("noteId", json::Value::integer(g_selNote));
        exec("midi.delete_note", p);
        g_selNote = 0;
        InvalidateRect(g_roll, nullptr, TRUE);
        return 0;
    }
    if (msg == WM_SIZE) {
        int w = LOWORD(lp), h = HIWORD(lp);
        if (g_roll) MoveWindow(g_roll, 245, 55, std::max(100, w - 260), std::max(120, h - 180), TRUE);
        if (g_status) MoveWindow(g_status, 10, std::max(60, h - 35), std::max(100, w - 20), 24, TRUE);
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
    WNDCLASSA wc{};
    wc.lpfnWndProc = rollWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = "DawPianoRoll";
    RegisterClassA(&wc);
    WNDCLASSA mc{};
    mc.lpfnWndProc = mainWndProc;
    mc.hInstance = hInstance;
    mc.lpszClassName = "DawMainWindow";
    mc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    RegisterClassA(&mc);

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

    g_main = CreateWindowA("DawMainWindow", "AI-Native DAW - nucleo + GUI base",
                           WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1100, 560,
                           nullptr, nullptr, hInstance, nullptr);
    if (!g_main) return 1;
    ShowWindow(g_main, nShow);
    UpdateWindow(g_main);
    refreshTracks();
    refreshClips();
    setStatus("Haz clic en el piano roll para añadir notas. Botón derecho borra. Todo va por el dispatcher MCP/API.");

    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return static_cast<int>(msg.wParam);
}
