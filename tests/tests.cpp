// Pruebas Fase 1: unitarias + integración + aceptación (§21) sin GUI.
// Código de salida != 0 si algo falla. Cada CHECK roto se imprime con línea.
#define NOMINMAX
#include <windows.h>
#include "ai/McpServer.hpp"
#include "audio/Loudness.hpp"
#include "audio/Render.hpp"
#include "audio/Wav.hpp"
#include "plugins/Vst3Host.hpp"
#include "core/Commands.hpp"
#include "json/Json.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace daw::core;
namespace json = daw::json;
namespace fs = std::filesystem;

static int g_pass = 0, g_fail = 0;
static std::string g_current;

#define CHECK(cond, msg)                                                                                              \
    do {                                                                                                              \
        if (cond) { ++g_pass; }                                                                                       \
        else { std::cerr << "FAIL [" << g_current << "] linea " << __LINE__ << ": " << msg << "\n"; ++g_fail; }      \
    } while (0)

static json::Value params(const std::string& sIn) {
    // Las rutas Windows de los tests contienen '\': en JSON hay que escaparlas.
    // Normalizamos a '/' (Windows las acepta en std::filesystem) antes de parsear.
    std::string s = sIn;
    for (char& c : s) if (c == '\\') c = '/';
    auto r = json::parse(s);
    if (!r.value) { std::cerr << "JSON de test inválido: " << s << " -> " << r.error << "\n"; ++g_fail; return json::Value::object(); }
    return *r.value;
}

static std::vector<std::string> allPerms() { return {"read", "edit", "delete", "export", "file"}; }

static ExecResult exec(Dispatcher& d, const std::string& cmd, const std::string& p,
                       bool confirm = false, bool simulate = false,
                       std::vector<std::string> perms = {}, const std::string& actor = "local") {
    CallContext ctx;
    ctx.permissions = perms.empty() ? allPerms() : perms;
    ctx.confirm = confirm;
    ctx.simulate = simulate;
    ctx.actor = actor;
    return d.execute(cmd, params(p), ctx);
}

static int64_t trackIdOf(const ExecResult& r) {
    const json::Value* v = r.result.find("id");
    return v ? v->asInt() : 0;
}
static int64_t clipIdOf(const ExecResult& r) {
    const json::Value* v = r.result.find("id");
    return v ? v->asInt() : 0;
}

static fs::path g_tmp;

static void testJson() {
    g_current = "json";
    auto r = json::parse(R"({"a":[1,2.5,true,null,"ñ\u00e9\ud83d\ude00"],"b":{"c":-3}})");
    CHECK(r.value.has_value(), "parseo válido con unicode y surrogados");
    if (r.value) {
        const auto& a = r.value->find("a")->asArray();
        CHECK(a.size() == 5, "array de 5");
        CHECK(a[0].asInt() == 1 && a[4].asString().size() >= 4, "valores correctos");
        std::string out = json::stringify(*r.value);
        auto r2 = json::parse(out);
        CHECK(r2.value.has_value(), "roundtrip stringify->parse");
        CHECK(r2.value && r2.value->find("b")->find("c")->asInt() == -3, "roundtrip conserva -3");
    }
    CHECK(!json::parse(R"({"a":})").value.has_value(), "objeto truncado rechazado");
    CHECK(!json::parse(R"([1,])").value.has_value(), "coma final rechazada");
    CHECK(!json::parse("{\"a\":1} resto").value.has_value(), "contenido tras el valor rechazado");
    CHECK(!json::parse(R"("mal \u12zz")").value.has_value(), "escape unicode inválido rechazado");
}

static void testValidationAndPermissions() {
    g_current = "validacion/permisos";
    Dispatcher d;
    d.allowDir(g_tmp.string());

    auto r = exec(d, "track.create", R"({"kind":"midi","name":"Bajo"})");
    CHECK(r.ok, "track.create válido");
    CHECK(trackIdOf(r) == 2, "primer id de pista = 2 (proyecto=1)");

    r = exec(d, "track.create", R"({"kind":"synthesizer"})");
    CHECK(!r.ok && r.error.code == "VALIDATION_OUT_OF_RANGE", "kind inválido rechazado");
    r = exec(d, "track.create", R"({"kind":"midi","gainDb":99})");
    CHECK(!r.ok && r.error.code == "VALIDATION_OUT_OF_RANGE" && r.error.field == "gainDb", "gainDb fuera de rango");
    r = exec(d, "track.create", R"({"kind":"midi","sorpresa":1})");
    CHECK(!r.ok && r.error.code == "VALIDATION_UNKNOWN_FIELD", "campo desconocido rechazado");
    r = exec(d, "track.create", "{}");
    CHECK(!r.ok && r.error.code == "VALIDATION_MISSING_FIELD", "kind requerido");

    // Permiso ausente
    r = exec(d, "track.create", R"({"kind":"midi"})", false, false, {"read"});
    CHECK(!r.ok && r.error.code == "PERMISSION_DENIED", "sin permiso edit -> PERMISSION_DENIED");

    // Destructivo sin confirm / sin permiso delete
    int64_t tid = 2;
    r = exec(d, "track.delete", "{\"trackId\":" + std::to_string(tid) + "}", false);
    CHECK(!r.ok && r.error.code == "CONFIRMATION_REQUIRED", "delete sin confirm rechazado");
    r = exec(d, "track.delete", "{\"trackId\":" + std::to_string(tid) + "}", true, false, {"read", "edit", "export", "file"});
    CHECK(!r.ok && r.error.code == "PERMISSION_DENIED", "delete sin permiso delete rechazado");
    r = exec(d, "track.get", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(r.ok, "la pista sigue tras deletes denegados");

    // Simulate no muta
    auto before = exec(d, "track.list", "{}");
    r = exec(d, "track.create", R"({"kind":"audio","name":"Fantasma"})", false, true);
    CHECK(r.ok && r.result.find("simulated") && r.result.find("simulated")->asBool(), "simulate marca simulated");
    auto after = exec(d, "track.list", "{}");
    CHECK(before.result.asArray().size() == after.result.asArray().size(), "simulate no crea la pista");

    // NOT_FOUND
    r = exec(d, "track.get", R"({"trackId":9999})");
    CHECK(!r.ok && r.error.code == "NOT_FOUND", "trackId inexistente -> NOT_FOUND");

    // Comando inexistente: UNSUPPORTED honesto, jamás simulado
    r = exec(d, "plugin.load", R"({"path":"x.vst3"})");
    CHECK(!r.ok && r.error.code == "UNSUPPORTED", "plugin.load no existe en Fase 1 -> UNSUPPORTED");
}

static void testMidiCrudAndUndo() {
    g_current = "midi/undo";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Lead"})");
    int64_t tid = trackIdOf(tr);
    auto cl = exec(d, "midi.create_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"name\":\"Tema\",\"lengthTicks\":3840}");
    CHECK(cl.ok, "clip MIDI creado");
    int64_t cid = clipIdOf(cl);

    auto n = exec(d, "midi.add_note",
                  "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                      ",\"pitch\":60,\"startTick\":0,\"lengthTicks\":480,\"velocity\":100}");
    CHECK(n.ok, "nota añadida");
    const json::Value* notes = n.result.find("notes");
    CHECK(notes && notes->asArray().size() == 1, "1 nota en el clip");
    int64_t nid = notes->asArray()[0].find("id")->asInt();

    n = exec(d, "midi.add_note",
             "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                 ",\"pitch\":200,\"startTick\":0,\"lengthTicks\":480}");
    CHECK(!n.ok && n.error.code == "VALIDATION_OUT_OF_RANGE", "pitch 200 rechazado");
    n = exec(d, "midi.add_note",
             "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                 ",\"pitch\":61,\"startTick\":3600,\"lengthTicks\":480}");
    CHECK(!n.ok && n.error.code == "CONFLICT", "nota que excede el clip -> CONFLICT");

    n = exec(d, "midi.update_note",
             "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                 ",\"noteId\":" + std::to_string(nid) + ",\"pitch\":62}");
    CHECK(n.ok && n.result.find("notes")->asArray()[0].find("pitch")->asInt() == 62, "nota actualizada a 62");

    // Undo/redo
    auto h = exec(d, "history.list", "{}");
    CHECK(h.ok && h.result.find("undoDepth")->asInt() >= 3, "historial con profundidad >=3");
    auto u = exec(d, "history.undo", "{}");
    CHECK(u.ok, "undo ok");
    auto cl2 = exec(d, "midi.get_clip",
                    "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + "}");
    CHECK(cl2.result.find("notes")->asArray()[0].find("pitch")->asInt() == 60, "undo restaura pitch 60");
    auto rd = exec(d, "history.redo", "{}");
    CHECK(rd.ok, "redo ok");
    cl2 = exec(d, "midi.get_clip",
               "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + "}");
    CHECK(cl2.result.find("notes")->asArray()[0].find("pitch")->asInt() == 62, "redo reaplica pitch 62");

    // Duplicar: ids nuevos en pista, clip y notas
    auto dup = exec(d, "track.duplicate", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(dup.ok, "duplicar ok");
    int64_t dupId = trackIdOf(dup);
    CHECK(dupId != tid && dupId > 0, "pista duplicada con id nuevo");
    auto dupClip = exec(d, "midi.list_clips", "{\"trackId\":" + std::to_string(dupId) + "}");
    CHECK(dupClip.ok && !dupClip.result.asArray().empty() &&
              dupClip.result.asArray()[0].find("id")->asInt() != cid,
          "clip duplicado con id nuevo");
}

static void testBatchAtomic() {
    g_current = "batch";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    std::vector<BatchItem> items;
    items.push_back(BatchItem{"track.create", params(R"({"kind":"midi","name":"A"})")});
    items.push_back(BatchItem{"track.create", params(R"({"kind":"audio","name":"B"})")});
    CallContext ctx;
    ctx.permissions = allPerms();
    auto r = d.executeBatch(items, ctx);
    CHECK(r.ok, "lote válido aplicado");
    auto lst = exec(d, "track.list", "{}");
    CHECK(lst.result.asArray().size() == 2, "2 pistas tras el lote");

    // Un undo revierte el lote entero
    auto u = exec(d, "history.undo", "{}");
    CHECK(u.ok, "undo del lote ok");
    lst = exec(d, "track.list", "{}");
    CHECK(lst.result.asArray().empty(), "un undo revierte el lote completo");

    // Lote con error en el índice 1: rollback total + failedIndex
    std::vector<BatchItem> bad;
    bad.push_back(BatchItem{"track.create", params(R"({"kind":"midi","name":"X"})")});
    bad.push_back(BatchItem{"track.create", params(R"({"kind":"nope"})")});
    r = d.executeBatch(bad, ctx);
    CHECK(!r.ok && r.failedIndex == 1, "lote fallido informa índice 1");
    lst = exec(d, "track.list", "{}");
    CHECK(lst.result.asArray().empty(), "rollback: la pista X no existe tras el fallo");
}

static void testPersistence() {
    g_current = "persistencia";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Persistida"})");
    int64_t tid = trackIdOf(tr);
    fs::path file = g_tmp / "demo.daw.json";
    auto sv = exec(d, "project.save", "{\"path\":\"" + file.string() + "\",\"pretty\":true}");
    CHECK(sv.ok, "guardar ok");
    CHECK(fs::exists(file), "el archivo existe");

    Dispatcher d2;
    d2.allowDir(g_tmp.string());
    // Simular cierre y reapertura: proyecto nuevo -> cargar
    auto ld = exec(d2, "project.load", "{\"path\":\"" + file.string() + "\"}");
    CHECK(ld.ok, "cargar ok");
    auto lst = exec(d2, "track.list", "{}");
    CHECK(lst.result.asArray().size() == 1 && lst.result.asArray()[0].find("id")->asInt() == tid,
          "ids estables tras guardar/cargar");

    // Formato corrupto: nextId inválido debe rechazarse (integridad)
    fs::path bad = g_tmp / "bad.daw.json";
    {
        std::ofstream o(bad);
        o << R"({"formatVersion":1,"project":{"id":1,"name":"X","nextId":1,"tempoBpm":120,"timeSignature":{"numerator":4,"denominator":4},"sampleRate":48000,"ppq":960,"loopEndTick":0,"tracks":[],"markers":[]}})";
    }
    Dispatcher d3;
    d3.allowDir(g_tmp.string());
    auto lb = exec(d3, "project.load", "{\"path\":\"" + bad.string() + "\"}");
    CHECK(!lb.ok && lb.error.code == "CONFLICT", "nextId<=idMax rechazado al cargar");

    // Versión futura: UNSUPPORTED, no pérdida silenciosa
    fs::path fut = g_tmp / "future.daw.json";
    {
        std::ofstream o(fut);
        o << R"({"formatVersion":99,"project":{}})";
    }
    auto lf = exec(d3, "project.load", "{\"path\":\"" + fut.string() + "\"}");
    CHECK(!lf.ok && lf.error.code == "UNSUPPORTED", "formatVersion futura -> UNSUPPORTED");

    // Ruta fuera de directorios permitidos
    auto esc = exec(d3, "project.load",
                    "{\"path\":\"" + (g_tmp.parent_path() / "fuera.daw.json").string() + "\"}");
    CHECK(!esc.ok && esc.error.code == "PERMISSION_DENIED", "ruta fuera del árbol permitido rechazada");
}

static void testRenderAndWav() {
    g_current = "render/wav";
    Dispatcher d;
    d.allowDir(g_tmp.string());

    // Proyecto vacío -> render silencioso pero válido
    auto rr = exec(d, "render.offline",
                   "{\"outputPath\":\"" + (g_tmp / "vacio.wav").string() +
                       "\",\"endTick\":960}");
    CHECK(rr.ok, "render vacío ok");
    CHECK(rr.result.find("stats")->find("peak")->asDouble() == 0.0, "peak 0 en proyecto vacío");
    CHECK(rr.result.find("stats")->find("silent")->asBool(), "silent=true en vacío");

    // Construir señal real: nota MIDI
    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Sine"})");
    int64_t tid = trackIdOf(tr);
    auto cl = exec(d, "midi.create_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":1920}");
    int64_t cid = clipIdOf(cl);
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
             ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":960,\"velocity\":127}");
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
             ",\"pitch\":72,\"startTick\":960,\"lengthTicks\":960,\"velocity\":127}");

    fs::path wavPath = g_tmp / "sine.wav";
    rr = exec(d, "render.offline",
              "{\"outputPath\":\"" + wavPath.string() + "\",\"bitDepth\":\"pcm16\"}");
    CHECK(rr.ok, "render con notas ok");
    double peak = rr.result.find("stats")->find("peak")->asDouble();
    double rms = rr.result.find("stats")->find("rms")->asDouble();
    CHECK(peak > 0.05, "peak > 0 con notas (señal real)");
    CHECK(rms > 0.01, "rms > 0 con notas");
    CHECK(!rr.result.find("stats")->find("silent")->asBool(), "no silencioso");

    daw::audio::WavData w;
    std::string err;
    CHECK(daw::audio::readWav(wavPath.string(), w, err), "el WAV escrito se relee: " + err);
    CHECK(w.channels == 2 && w.sampleRate == 48000, "WAV estéreo 48k");
    CHECK(w.frames() == 48000, "1 segundo exacto (1920 ticks @120bpm = 1s)");
    double peak2 = 0;
    for (float s : w.samples) peak2 = std::max(peak2, static_cast<double>(std::fabs(s)));
    CHECK(peak2 > 0.05 && std::fabs(peak2 - peak) < 0.02, "peak del WAV coincide con el reportado");

    // Ganancia master real: -20 dB multiplica el pico por ~0.1 y se expone en transport.get
    auto mg = exec(d, "mixer.set_master_gain", R"({"gainDb":-20})");
    CHECK(mg.ok && mg.result.find("masterGainDb")->asDouble() == -20.0, "mixer.set_master_gain ok");
    rr = exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "master.wav").string() + "\"}");
    double peakM = rr.result.find("stats")->find("peak")->asDouble();
    CHECK(rr.ok && peakM > peak * 0.05 && peakM < peak * 0.2, "master -20dB reduce el pico real (~x0.1)");
    auto tg0 = exec(d, "transport.get", "{}");
    CHECK(tg0.ok && tg0.result.find("masterGainDb")->asDouble() == -20.0, "transport.get expone masterGainDb");
    exec(d, "mixer.set_master_gain", R"({"gainDb":0})");

    // Normalización
    rr = exec(d, "render.offline",
              "{\"outputPath\":\"" + (g_tmp / "norm.wav").string() + "\",\"normalize\":true}");
    CHECK(rr.ok && std::fabs(rr.result.find("stats")->find("peak")->asDouble() - 0.999) < 0.001,
          "normalize deja peak 0.999");

    // analysis.render_stats refleja el último render
    auto st = exec(d, "analysis.render_stats", "{}");
    CHECK(st.ok && st.result.find("peak") != nullptr, "render_stats disponible tras render");

    // Resetear pista: mute -> silencio
    exec(d, "mixer.set_mute", "{\"trackId\":" + std::to_string(tid) + ",\"mute\":true}");
    rr = exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "mute.wav").string() + "\"}");
    CHECK(rr.ok && rr.result.find("stats")->find("peak")->asDouble() == 0.0, "mute -> silencio total");

    // project_summary
    auto sum = exec(d, "analysis.project_summary", "{}");
    CHECK(sum.ok && sum.result.find("noteCount")->asInt() == 2, "summary cuenta 2 notas");
}

static void testAudioClip() {
    g_current = "audio-clip";
    // Generar un WAV fuente (seno 1 kHz, 0.25 s)
    fs::path src = g_tmp / "fuente.wav";
    {
        std::vector<float> samples(12000 * 2, 0.0f);
        for (int i = 0; i < 12000; ++i) {
            float s = static_cast<float>(0.8 * std::sin(2.0 * 3.141592653589793 * 1000.0 * i / 48000.0));
            samples[static_cast<size_t>(i) * 2] = s;
            samples[static_cast<size_t>(i) * 2 + 1] = s;
        }
        std::string err;
        CHECK(daw::audio::writeWav(src.string(), samples.data(), 12000, 2, 48000, daw::audio::BitDepth::Pcm16, err),
              "WAV fuente generado");
    }
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto tr = exec(d, "track.create", R"({"kind":"audio","name":"Muestra"})");
    int64_t tid = trackIdOf(tr);
    auto ac = exec(d, "audio.create_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"sourcePath\":\"" + src.string() + "\"}");
    CHECK(ac.ok, "clip de audio creado");
    int64_t cid = clipIdOf(ac);
    CHECK(cid > 0, "clip con id");
    CHECK(ac.result.find("lengthTicks")->asInt() == 480, "duración 0.25s @120bpm = 480 ticks por defecto");

    auto rr = exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "conclip.wav").string() + "\"}");
    CHECK(rr.ok, "render con clip de audio ok");
    CHECK(rr.result.find("stats")->find("peak")->asDouble() > 0.4, "el clip suena en el render");

    // clip.waveform: picos reales por bucket (seno 0.8 -> pico ~0.8 en todos)
    auto wf = exec(d, "clip.waveform",
                   "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + ",\"buckets\":48}");
    CHECK(wf.ok && wf.result.find("peaks") && wf.result.find("peaks")->asArray().size() == 48,
          "clip.waveform devuelve 48 buckets");
    double wfMax = 0.0;
    if (wf.ok)
        for (const auto& v : wf.result.find("peaks")->asArray()) wfMax = std::max(wfMax, v.asDouble());
    CHECK(wfMax > 0.7 && wfMax <= 1.0, "clip.waveform: pico real del seno (0.8)");
    auto wfBad = exec(d, "clip.waveform",
                      "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":999999}");
    CHECK(!wfBad.ok && wfBad.error.code == "NOT_FOUND", "clip.waveform inexistente -> NOT_FOUND");
    auto rszA = exec(d, "clip.resize",
                     "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                         ",\"kind\":\"audio\",\"newLengthTicks\":960}");
    CHECK(rszA.ok && rszA.result.find("lengthTicks")->asInt() == 960, "clip.resize audio ok");

    // Fades reales: rampa completa de entrada reduce el RMS (~x0.58 teorico)
    auto rrFade0 = exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "fade0.wav").string() + "\"}");
    double rmsNoFade = rrFade0.result.find("stats")->find("rms")->asDouble();
    auto fades = exec(d, "clip.set_fades",
                      "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                          ",\"kind\":\"audio\",\"fadeInTicks\":960,\"fadeOutTicks\":0}");
    CHECK(fades.ok && fades.result.find("fadeInTicks")->asInt() == 960, "clip.set_fades ok");
    auto rrFade1 = exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "fade1.wav").string() + "\"}");
    double rmsFade = rrFade1.result.find("stats")->find("rms")->asDouble();
    CHECK(rrFade1.ok && rmsNoFade > 0 && rmsFade < rmsNoFade * 0.75, "fade-in completo reduce el RMS real");

    // Archivo inexistente -> IO_ERROR honesto
    ac = exec(d, "audio.create_clip",
              "{\"trackId\":" + std::to_string(tid) + ",\"sourcePath\":\"" + (g_tmp / "nope.wav").string() + "\"}");
    CHECK(!ac.ok && ac.error.code == "IO_ERROR", "WAV inexistente -> IO_ERROR");

    auto del = exec(d, "audio.delete_clip",
                    "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + "}", true);
    CHECK(del.ok, "clip eliminado");
}

static void testTransportHonest() {
    g_current = "transporte";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto r = exec(d, "transport.play", "{}");
    CHECK(!r.ok && r.error.code == "TRANSPORT_ERROR", "play sin motor -> TRANSPORT_ERROR (nunca éxito fingido)");
    r = exec(d, "transport.stop", "{}");
    CHECK(r.ok, "stop sin motor es idempotente ok");
    r = exec(d, "transport.set_tempo", R"({"bpm":140})");
    CHECK(r.ok && r.result.find("tempoBpm")->asDouble() == 140.0, "tempo 140");
    r = exec(d, "transport.set_tempo", R"({"bpm":999})");
    CHECK(!r.ok && r.error.code == "VALIDATION_OUT_OF_RANGE", "tempo 999 rechazado");
    r = exec(d, "transport.set_position", R"({"tick":1920})");
    CHECK(r.ok, "set_position ok");
    auto g = exec(d, "transport.get", "{}");
    CHECK(g.ok && g.result.find("positionTick")->asInt() == 1920, "posición consultable = 1920");

    // Preview de audio: sin hook -> TRANSPORT_ERROR honesto; con hook falso -> ok + estado
    {
        std::vector<float> samples(4800 * 2, 0.25f);
        std::string werr;
        fs::path pv = g_tmp / "prev.wav";
        CHECK(daw::audio::writeWav(pv.string(), samples.data(), 4800, 2, 48000, daw::audio::BitDepth::Pcm16, werr),
              "WAV de preview generado");
        auto pr = exec(d, "audio.preview", "{\"path\":\"" + pv.string() + "\"}");
        CHECK(!pr.ok && pr.error.code == "TRANSPORT_ERROR", "preview sin motor -> TRANSPORT_ERROR honesto");
        int playCalls = 0, stopCalls = 0;
        d.transport.previewPlay = [&playCalls](const std::string&) -> std::optional<std::string> {
            ++playCalls;
            return std::nullopt;
        };
        d.transport.previewStop = [&stopCalls]() { ++stopCalls; };
        d.transport.previewIsPlaying = [&playCalls]() { return playCalls > 0; };
        pr = exec(d, "audio.preview", "{\"path\":\"" + pv.string() + "\"}");
        CHECK(pr.ok && playCalls == 1 && pr.result.find("durationSeconds")->asDouble() > 0.09,
              "preview con hook: ok y duración real");
        auto pst = exec(d, "audio.preview_status", "{}");
        CHECK(pst.ok && pst.result.find("playing")->asBool() &&
                  pst.result.find("path")->asString().find("prev.wav") != std::string::npos,
              "preview_status refleja reproducción y ruta");
        auto pstop = exec(d, "audio.preview_stop", "{}");
        CHECK(pstop.ok && stopCalls == 1, "preview_stop detenido vía hook");
    }
}

static void testMcpInProcess() {
    g_current = "mcp";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    daw::ai::McpServer server(d, allPerms());

    auto call = [&](const std::string& line) {
        auto parsed = json::parse(line);
        if (!parsed.value) return json::Value::null();
        auto resp = server.handleMessage(*parsed.value);
        return resp ? *resp : json::Value::null();
    };

    // tools/call antes de initialize -> error JSON-RPC
    auto r0 = call(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"track.list","arguments":{}}})");
    CHECK(r0.find("error") != nullptr, "tools/call antes de initialize rechazado");

    auto r1 = call(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26","capabilities":{},"clientInfo":{"name":"test","version":"0"}}})");
    CHECK(r1.find("result") != nullptr, "initialize responde");
    auto r2 = call(R"({"jsonrpc":"2.0","method":"notifications/initialized"})");
    CHECK(r2.isNull(), "notificación sin respuesta");

    auto r3 = call(R"({"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}})");
    const json::Value* tools = r3.has("result") ? r3.find("result")->find("tools") : nullptr;
    CHECK(tools && tools->isArray(), "tools/list devuelve array");
    bool hasCreate = false, hasRender = false;
    if (tools) {
        for (const auto& t : tools->asArray()) {
            if (t.find("name")->asString() == "track.create") {
                hasCreate = true;
                CHECK(t.find("inputSchema") != nullptr &&
                          t.find("inputSchema")->find("properties") != nullptr &&
                          t.find("inputSchema")->find("properties")->find("kind") != nullptr,
                      "inputSchema con propiedad kind");
            }
            if (t.find("name")->asString() == "render.offline") hasRender = true;
        }
    }
    CHECK(hasCreate && hasRender, "tools/list incluye track.create y render.offline");

    auto r4 = call(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"track.create","arguments":{"kind":"midi","name":"ViaMCP"}}})");
    CHECK(r4.find("result") != nullptr && !r4.find("result")->find("isError")->asBool(), "tools/call track.create ok vía MCP");
    auto lst = exec(d, "track.list", "{}");
    CHECK(lst.result.asArray().size() == 1, "efecto visible en el dispatcher (paridad)");

    // Error de herramienta = isError:true (protocolo MCP), no crash ni éxito falso
    auto r5 = call(R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"track.create","arguments":{"kind":"nope"}}})");
    CHECK(r5.find("result") && r5.find("result")->find("isError")->asBool(), "error de validación -> isError");

    auto r6 = call(R"({"jsonrpc":"2.0","id":5,"method":"nope"})");
    CHECK(r6.find("error") != nullptr, "método desconocido -> error JSON-RPC");
}

static void testAcceptance() {
    // §21: agente externo crea producción básica desde proyecto vacío, sin GUI.
    g_current = "aceptacion§21";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Acorde"})");
    int64_t tid = trackIdOf(tr);
    auto cl = exec(d, "midi.create_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":7680}");
    int64_t cid = clipIdOf(cl);
    // Am – F – C – G (raíces + quinta)
    const int roots[4] = {45, 41, 48, 43};
    for (int bar = 0; bar < 4; ++bar) {
        for (int k = 0; k < 2; ++k) {
            int pitch = roots[bar] + (k == 1 ? 7 : 0);
            auto n = exec(d, "midi.add_note",
                          "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                              ",\"pitch\":" + std::to_string(pitch) +
                              ",\"startTick\":" + std::to_string(bar * 1920 + k * 960) +
                              ",\"lengthTicks\":480,\"velocity\":110}");
            CHECK(n.ok, "nota de la progresión añadida");
        }
    }
    exec(d, "mixer.set_gain_db", "{\"trackId\":" + std::to_string(tid) + ",\"gainDb\":-3}");
    fs::path wavPath = g_tmp / "aceptacion.wav";
    auto rr = exec(d, "render.offline",
                   "{\"outputPath\":\"" + wavPath.string() +
                       "\",\"bitDepth\":\"pcm16\",\"normalize\":false}");
    CHECK(rr.ok, "render de aceptación ok");
    double peak = rr.result.find("stats")->find("peak")->asDouble();
    CHECK(peak > 0.05 && peak <= 1.0, "peak de la producción dentro de rango");

    fs::path projPath = g_tmp / "aceptacion.daw.json";
    auto sv = exec(d, "project.save", "{\"path\":\"" + projPath.string() + "\"}");
    CHECK(sv.ok, "guardado de aceptación ok");

    // Recarga en un dispatcher nuevo y verificación REAL del contenido
    Dispatcher d2;
    d2.allowDir(g_tmp.string());
    exec(d2, "project.load", "{\"path\":\"" + projPath.string() + "\"}");
    auto cl2 = exec(d2, "midi.get_clip",
                    "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + "}");
    CHECK(cl2.ok && cl2.result.find("notes")->asArray().size() == 8, "8 notas sobreviven al guardado");
    auto rr2 = exec(d2, "render.offline", "{\"outputPath\":\"" + (g_tmp / "acept2.wav").string() + "\"}");
    CHECK(rr2.ok, "re-render tras recarga ok");
    double peak2 = rr2.result.find("stats")->find("peak")->asDouble();
    CHECK(std::fabs(peak2 - peak) < 1e-9, "render determinista tras recarga (mismo peak)");

    daw::audio::WavData w;
    std::string err;
    CHECK(daw::audio::readWav(wavPath.string(), w, err), "WAV de aceptación legible");
    CHECK(w.frames() == 192000, "4 compases @120bpm = 4s = 192000 muestras @48k");
}

static void testAutomationAndBuses() {
    g_current = "automatizacion/buses";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"ConAuto"})");
    int64_t tid = trackIdOf(tr);
    auto bus = exec(d, "track.create", R"({"kind":"bus","name":"Sala"})");
    int64_t busId = trackIdOf(bus);
    auto cl = exec(d, "midi.create_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":3840}");
    int64_t cid = clipIdOf(cl);
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
             ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":1920,\"velocity\":127}");

    // Send al bus al 0 dB y bus a 0 dB: el render debe sumar directo + bus.
    auto sd = exec(d, "mixer.create_send",
                   "{\"trackId\":" + std::to_string(tid) + ",\"busTrackId\":" + std::to_string(busId) + "}");
    CHECK(sd.ok, "send creado");
    sd = exec(d, "mixer.create_send",
              "{\"trackId\":" + std::to_string(tid) + ",\"busTrackId\":" + std::to_string(busId) + "}");
    CHECK(!sd.ok && sd.error.code == "CONFLICT", "send duplicado rechazado");
    sd = exec(d, "mixer.create_send",
              "{\"trackId\":" + std::to_string(tid) + ",\"busTrackId\":" + std::to_string(tid) + "}");
    CHECK(!sd.ok && sd.error.code == "CONFLICT", "send a sí misma rechazado");

    auto lane = exec(d, "automation.create",
                     "{\"trackId\":" + std::to_string(tid) + ",\"target\":\"gainDb\"}");
    CHECK(lane.ok, "lane creada");
    int64_t laneId = lane.result.find("id")->asInt();
    exec(d, "automation.add_point",
         "{\"laneId\":" + std::to_string(laneId) + ",\"tick\":0,\"value\":0}");
    exec(d, "automation.add_point",
         "{\"laneId\":" + std::to_string(laneId) + ",\"tick\":1920,\"value\":-60}");
    auto dup = exec(d, "automation.add_point",
                    "{\"laneId\":" + std::to_string(laneId) + ",\"tick\":0,\"value\":5}");
    CHECK(!dup.ok && dup.error.code == "CONFLICT", "punto duplicado en tick rechazado");
    auto badv = exec(d, "automation.add_point",
                     "{\"laneId\":" + std::to_string(laneId) + ",\"tick\":960,\"value\":99}");
    CHECK(!badv.ok && badv.error.code == "VALIDATION_OUT_OF_RANGE", "valor fuera de rango rechazado");

    // Render 1: con send (directo+bus) el peak debe superar al render sin bus.
    auto rr1 = exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "bus1.wav").string() + "\"}");
    CHECK(rr1.ok, "render con bus ok");
    double peakBus = rr1.result.find("stats")->find("peak")->asDouble();

    auto del = exec(d, "mixer.delete_send",
                    "{\"trackId\":" + std::to_string(tid) + ",\"busTrackId\":" + std::to_string(busId) + "}");
    CHECK(del.ok, "send eliminado");
    auto rr2 = exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "bus2.wav").string() + "\"}");
    double peakNoBus = rr2.result.find("stats")->find("peak")->asDouble();
    CHECK(peakBus > peakNoBus, "el bus suma señal (peak con bus > sin bus)");
    CHECK(peakNoBus > 0.05 && peakBus <= 1.5, "peaks en rango plausible");

    // Automatización a -60 dB desde el tick 0: segunda mitad casi silenciosa.
    // (La nota dura 1920 ticks; la lane baja a -60 en 1920: al final ~0.)
    // Marcadores/regiones/grupos:
    auto mk = exec(d, "marker.create", R"({"name":"Estrofa","tick":0})");
    CHECK(mk.ok, "marcador creado");
    auto rg = exec(d, "region.create", R"({"name":"Intro","startTick":0,"endTick":3840})");
    CHECK(rg.ok, "región creada");
    auto rgBad = exec(d, "region.create", R"({"name":"Mal","startTick":100,"endTick":100})");
    CHECK(!rgBad.ok, "región vacía rechazada");
    auto gr = exec(d, "group.create", R"({"name":"Ritmo"})");
    int64_t gid = gr.result.find("id")->asInt();
    auto ga = exec(d, "group.assign",
                   "{\"trackId\":" + std::to_string(tid) + ",\"groupId\":" + std::to_string(gid) + "}");
    CHECK(ga.ok, "pista asignada a grupo");
    auto gd = exec(d, "group.delete", "{\"groupId\":" + std::to_string(gid) + "}", true);
    CHECK(gd.ok, "grupo eliminado");
    auto tg = exec(d, "track.get", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(tg.result.find("groupId")->asInt() == 0, "al borrar el grupo la pista queda desasignada");

    // Automatizacion master (trackId 0): lane -20 dB constante reduce el pico x0.1
    auto ml = exec(d, "automation.create", R"({"trackId":0,"target":"masterGainDb"})");
    CHECK(ml.ok, "lane masterGainDb creada (trackId 0)");
    int64_t mlaneId = ml.result.find("id")->asInt();
    exec(d, "automation.add_point",
         "{\"laneId\":" + std::to_string(mlaneId) + ",\"tick\":0,\"value\":-20}");
    exec(d, "automation.add_point",
         "{\"laneId\":" + std::to_string(mlaneId) + ",\"tick\":3840,\"value\":-20}");
    auto rrm = exec(d, "render.offline",
                    "{\"outputPath\":\"" + (g_tmp / "automaster.wav").string() + "\",\"endTick\":1920}");
    double peakMasterAuto = rrm.result.find("stats")->find("peak")->asDouble();
    CHECK(rrm.ok && peakMasterAuto > 0 && peakMasterAuto < peakNoBus * 0.2,
          "automatizacion master audible (pico x0.1)");
    auto mdel = exec(d, "automation.delete_lane", "{\"laneId\":" + std::to_string(mlaneId) + "}", true);
    CHECK(mdel.ok, "lane master eliminada");

    // Automatizacion de envio: lane sendDb a -60 silencia la aportacion del bus
    auto sd2 = exec(d, "mixer.create_send",
                    "{\"trackId\":" + std::to_string(tid) + ",\"busTrackId\":" + std::to_string(busId) + "}");
    CHECK(sd2.ok, "send recreado para automatizacion");
    auto sl = exec(d, "automation.create",
                   "{\"trackId\":" + std::to_string(tid) + ",\"target\":\"sendDb\",\"effectId\":" +
                       std::to_string(busId) + "}");
    CHECK(sl.ok, "lane sendDb creada");
    int64_t slaneId = sl.result.find("id")->asInt();
    exec(d, "automation.add_point",
         "{\"laneId\":" + std::to_string(slaneId) + ",\"tick\":0,\"value\":-60}");
    exec(d, "automation.add_point",
         "{\"laneId\":" + std::to_string(slaneId) + ",\"tick\":3840,\"value\":-60}");
    auto rrs = exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "autosend.wav").string() + "\"}");
    double peakSendAuto = rrs.result.find("stats")->find("peak")->asDouble();
    CHECK(rrs.ok && peakSendAuto < peakBus * 0.85, "automatizacion de envio audible (bus silenciado)");

    // Curva escalonada: mantiene el valor hasta el siguiente punto (primera mitad a 0 dB)
    {
        auto lanes = exec(d, "automation.list", "{\"trackId\":" + std::to_string(tid) + "}");
        int64_t firstPoint = lanes.result.asArray()[0].find("points")->asArray()[0].find("id")->asInt();
        auto upd = exec(d, "automation.update_point",
                        "{\"laneId\":" + std::to_string(laneId) + ",\"pointId\":" + std::to_string(firstPoint) +
                            ",\"tick\":0,\"value\":0,\"curve\":\"step\"}");
        CHECK(upd.ok, "curva step aceptada");
        auto rrst = exec(d, "render.offline",
                         "{\"outputPath\":\"" + (g_tmp / "autostep.wav").string() + "\",\"endTick\":960}");
        double peakStep = rrst.result.find("stats")->find("peak")->asDouble();
        CHECK(rrst.ok && peakStep > peakNoBus * 0.5, "curva step mantiene valor (audible en la primera mitad)");
    }
}

static void testMidiProcessingAndClips() {
    g_current = "midi-proceso/clips";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Proc"})");
    int64_t tid = trackIdOf(tr);
    auto cl = exec(d, "midi.create_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":3840}");
    int64_t cid = clipIdOf(cl);
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
             ",\"pitch\":60,\"startTick\":100,\"lengthTicks\":200,\"velocity\":100}");
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
             ",\"pitch\":64,\"startTick\":500,\"lengthTicks\":200,\"velocity\":100}");

    auto q = exec(d, "midi.quantize",
                  "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                      ",\"gridTicks\":480}");
    CHECK(q.ok, "cuantizar ok");
    auto gc = exec(d, "midi.get_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + "}");
    auto& notes = gc.result.find("notes")->asArray();
    CHECK(notes.size() == 2 && notes[0].find("startTick")->asInt() == 0 && notes[1].find("startTick")->asInt() == 480,
          "notas cuantizadas a la rejilla de 480");

    auto tp = exec(d, "midi.transpose",
                   "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                       ",\"semitones\":12}");
    CHECK(tp.ok, "transponer +12 ok");
    gc = exec(d, "midi.get_clip",
              "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + "}");
    CHECK(gc.result.find("notes")->asArray()[0].find("pitch")->asInt() == 72, "60->72");

    // duplicate_notes: copia las notas desplazadas (ids nuevos)
    auto dn = exec(d, "midi.duplicate_notes",
                   "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                       ",\"deltaTicks\":960,\"deltaPitch\":-12}");
    CHECK(dn.ok && dn.result.find("newIds") && dn.result.find("newIds")->asArray().size() == 2,
          "midi.duplicate_notes crea 2 notas");
    gc = exec(d, "midi.get_clip",
              "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + "}");
    CHECK(gc.result.find("notes")->asArray().size() == 4, "4 notas tras duplicar");
    CHECK(gc.result.find("notes")->asArray()[2].find("pitch")->asInt() == 60 &&
              gc.result.find("notes")->asArray()[2].find("startTick")->asInt() == 960,
          "copia desplazada correctamente (60@960)");

    // swing 50% sobre rejilla 480: los pasos impares (480,1440) se retrasan +240
    auto sw = exec(d, "midi.swing_notes",
                   "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                       ",\"gridTicks\":480,\"swingPercent\":50}");
    CHECK(sw.ok && sw.result.find("swungCount")->asInt() == 2, "swing balancea 2 notas");
    gc = exec(d, "midi.get_clip",
              "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + "}");
    {
        const auto& ns = gc.result.find("notes")->asArray();
        auto startOf = [&](int pitch) {
            for (const auto& n : ns)
                if (n.find("pitch")->asInt() == pitch) return n.find("startTick")->asInt();
            return int64_t(-1);
        };
        CHECK(startOf(72) == 0 && startOf(76) == 720 && startOf(60) == 960 && startOf(64) == 1680,
              "swing: pares en rejilla, impares +240");
    }
    auto tp2 = exec(d, "midi.transpose",
                    "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                        ",\"semitones\":60}");
    CHECK(!tp2.ok, "transponer fuera de rango MIDI rechazado (rollback)");

    // Split a mitad del clip (1920): quedan 2 clips con notas repartidas.
    auto sp = exec(d, "clip.split",
                   "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                       ",\"kind\":\"midi\",\"atTick\":1920}");
    CHECK(sp.ok, "split ok");
    auto lst = exec(d, "clip.list", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(lst.result.asArray().size() == 2, "2 clips tras split");

    // Move + duplicate + delete unificados
    int64_t leftId = sp.result.find("leftId")->asInt();
    int64_t rightId = sp.result.find("rightId")->asInt();
    auto mv = exec(d, "clip.move",
                   "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(rightId) +
                       ",\"kind\":\"midi\",\"newStartTick\":3840}");
    CHECK(mv.ok, "clip.move ok");
    auto dup = exec(d, "clip.duplicate",
                    "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(leftId) +
                        ",\"kind\":\"midi\",\"newStartTick\":5760}");
    CHECK(dup.ok && dup.result.find("id")->asInt() != leftId, "clip.duplicate con id nuevo");
    auto rsz = exec(d, "clip.resize",
                    "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(leftId) +
                        ",\"kind\":\"midi\",\"newLengthTicks\":2880}");
    CHECK(rsz.ok && rsz.result.find("lengthTicks")->asInt() == 2880, "clip.resize ok");
    auto rszBad = exec(d, "clip.resize",
                       "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(leftId) +
                           ",\"kind\":\"midi\",\"newLengthTicks\":100}");
    CHECK(!rszBad.ok && rszBad.error.code == "VALIDATION_OUT_OF_RANGE", "clip.resize <240 rechazado");
    auto del = exec(d, "clip.delete",
                    "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(rightId) +
                        ",\"kind\":\"midi\"}",
                    true);
    CHECK(del.ok, "clip.delete ok");

    // Probabilidad de reproduccion: 0 = nunca suena, 100 = siempre (determinista)
    {
        Dispatcher dp;
        dp.allowDir(g_tmp.string());
        auto tp3 = exec(dp, "track.create", R"({"kind":"midi","name":"Prob"})");
        int64_t tid3 = trackIdOf(tp3);
        auto cp3 = exec(dp, "midi.create_clip",
                        "{\"trackId\":" + std::to_string(tid3) + ",\"lengthTicks\":960}");
        int64_t cid3 = clipIdOf(cp3);
        auto an = exec(dp, "midi.add_note",
                       "{\"trackId\":" + std::to_string(tid3) + ",\"clipId\":" + std::to_string(cid3) +
                           ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":960,\"velocity\":127,\"probability\":0}");
        CHECK(an.ok, "add_note con probability 0 aceptada");
        auto rp = exec(dp, "render.offline", "{\"outputPath\":\"" + (g_tmp / "prob0.wav").string() + "\"}");
        CHECK(rp.ok && rp.result.find("stats")->find("peak")->asDouble() == 0.0, "probability 0 -> silencio total");
        auto gc3 = exec(dp, "midi.get_clip",
                        "{\"trackId\":" + std::to_string(tid3) + ",\"clipId\":" + std::to_string(cid3) + "}");
        int64_t nid3 = gc3.result.find("notes")->asArray()[0].find("id")->asInt();
        auto up = exec(dp, "midi.update_note",
                       "{\"trackId\":" + std::to_string(tid3) + ",\"clipId\":" + std::to_string(cid3) +
                           ",\"noteId\":" + std::to_string(nid3) + ",\"probability\":100}");
        CHECK(up.ok, "update_note probability 100");
        auto rp2 = exec(dp, "render.offline", "{\"outputPath\":\"" + (g_tmp / "prob100.wav").string() + "\"}");
        CHECK(rp2.ok && rp2.result.find("stats")->find("peak")->asDouble() > 0.05, "probability 100 -> suena");
    }
}

static void testStemsAndAnalysis() {
    g_current = "stems/analisis";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto t1 = exec(d, "track.create", R"({"kind":"midi","name":"Bajo"})");
    auto t2 = exec(d, "track.create", R"({"kind":"midi","name":"Lead"})");
    int64_t id1 = trackIdOf(t1), id2 = trackIdOf(t2);
    auto c1 = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(id1) + ",\"lengthTicks\":1920}");
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(id1) + ",\"clipId\":" + std::to_string(clipIdOf(c1)) +
             ",\"pitch\":45,\"startTick\":0,\"lengthTicks\":960,\"velocity\":120}");
    auto c2 = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(id2) + ",\"lengthTicks\":1920}");
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(id2) + ",\"clipId\":" + std::to_string(clipIdOf(c2)) +
             ",\"pitch\":81,\"startTick\":0,\"lengthTicks\":960,\"velocity\":120}");

    fs::path dir = g_tmp / "stems";
    auto st = exec(d, "render.stems", "{\"directory\":\"" + dir.string() + "\"}");
    CHECK(st.ok, "stems renderizados");
    CHECK(fs::exists(dir / "Bajo.wav") && fs::exists(dir / "Lead.wav"), "un WAV por pista");

    // Cada stem suena y el dominante es su nota (A1=55Hz bajo, A4/L81? pitch81=880Hz)
    auto an1 = exec(d, "analysis.wav", "{\"path\":\"" + (dir / "Bajo.wav").string() + "\"}");
    CHECK(an1.ok, "análisis stem bajo ok");
    double f1 = an1.result.find("dominantFrequencyHz")->asDouble();
    CHECK(f1 > 90 && f1 < 135, "bajo domina ~110 Hz (A2, pitch 45)");
    auto an2 = exec(d, "analysis.wav", "{\"path\":\"" + (dir / "Lead.wav").string() + "\"}");
    double f2 = an2.result.find("dominantFrequencyHz")->asDouble();
    CHECK(f2 > 700 && f2 < 1100, "lead domina ~880 Hz (A5, pitch 81)");
    CHECK(an1.result.find("peak")->asDouble() > 0.05, "stem con señal real");
    CHECK(an1.result.find("loudnessEstimateLufs") != nullptr, "incluye estimación LUFS etiquetada");

    // Migración v1 -> v2: un documento v1 sin campos nuevos carga y al guardar es v2.
    fs::path v1 = g_tmp / "v1.daw.json";
    {
        std::ofstream o(v1);
        o << R"({"formatVersion":1,"project":{"id":1,"name":"Viejo","nextId":2,"tempoBpm":120,"timeSignature":{"numerator":4,"denominator":4},"sampleRate":48000,"ppq":960,"loopEndTick":0,"tracks":[],"markers":[]}})";
    }
    Dispatcher d2;
    d2.allowDir(g_tmp.string());
    auto ld = exec(d2, "project.load", "{\"path\":\"" + v1.string() + "\"}");
    CHECK(ld.ok, "documento v1 carga (migración)");
    fs::path v2 = g_tmp / "v2.daw.json";
    auto sv = exec(d2, "project.save", "{\"path\":\"" + v2.string() + "\"}");
    CHECK(sv.ok, "guardado tras migración ok");
    std::ifstream in(v2);
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(content.find("\"formatVersion\": 7") != std::string::npos || content.find("\"formatVersion\":7") != std::string::npos,
          "el archivo guardado es formatVersion 7 (migra v1..v6)");
    CHECK(content.find("automationLanes") != std::string::npos, "el v2 incluye automationLanes");
}

static fs::path exeDirPath() {
    char buf[1024] = {};
    unsigned long n = GetModuleFileNameA(nullptr, buf, sizeof(buf));
    if (n == 0) return fs::current_path();
    return fs::path(std::string(buf)).parent_path();
}

static void testClapHost() {
    g_current = "clap-host";
    fs::path plug = exeDirPath() / "daw-test.clap";
    if (!fs::exists(plug)) {
        std::cerr << "SKIP [clap-host]: fixture no encontrado en " << plug.string() << "\n";
        return;
    }
    Dispatcher d;
    d.allowDir(g_tmp.string());
    d.allowDir(exeDirPath().string());

    auto scan = exec(d, "plugin.scan", "{\"directories\":[\"" + exeDirPath().string() + "\"]}");
    CHECK(scan.ok, "plugin.scan ok");
    bool foundLoadable = false;
    if (scan.ok) {
        for (const auto& e : scan.result.find("plugins")->asArray()) {
            if (e.find("format") && e.find("format")->asString() == "clap" &&
                e.find("loadable") && e.find("loadable")->asBool())
                foundLoadable = true;
        }
    }
    CHECK(foundLoadable, "el fixture .clap aparece como cargable tras instanciarlo");

    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"ConCLAP"})");
    int64_t tid = trackIdOf(tr);
    auto cl = exec(d, "midi.create_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":1920}");
    int64_t cid = clipIdOf(cl);
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
             ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":960,\"velocity\":127}");

    auto set = exec(d, "instrument.set_clap",
                    "{\"trackId\":" + std::to_string(tid) + ",\"path\":\"" + plug.string() + "\"}");
    CHECK(set.ok, "instrument.set_clap ok (verifica cargando): " + (set.ok ? "" : set.error.message));
    auto gp = exec(d, "instrument.get_params", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(gp.ok && gp.result.find("name") && gp.result.find("name")->asString().find("Test Sine") != std::string::npos,
          "get_params devuelve el descriptor");
    bool hasGain = false;
    if (gp.ok) {
        for (const auto& pp : gp.result.find("params")->asArray())
            if (pp.find("name")->asString() == "Gain") hasGain = true;
    }
    CHECK(hasGain, "parámetro Gain expuesto con id estable");

    auto sp0 = exec(d, "instrument.set_param",
                    "{\"trackId\":" + std::to_string(tid) + ",\"paramId\":0,\"value\":0}");
    CHECK(sp0.ok, "set_param gain=0 ok");
    auto rr0 = exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "clap0.wav").string() + "\"}");
    CHECK(rr0.ok && rr0.result.find("stats")->find("peak")->asDouble() < 0.001, "gain 0 -> silencio del plugin");

    exec(d, "instrument.set_param",
         "{\"trackId\":" + std::to_string(tid) + ",\"paramId\":0,\"value\":0.2}");
    auto rr1 = exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "clap1.wav").string() + "\"}");
    double p1 = rr1.result.find("stats")->find("peak")->asDouble();
    CHECK(rr1.ok && p1 > 0.05, "gain 0.2 suena");

    exec(d, "instrument.set_param",
         "{\"trackId\":" + std::to_string(tid) + ",\"paramId\":0,\"value\":1.0}");
    auto rr2 = exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "clap2.wav").string() + "\"}");
    double p2 = rr2.result.find("stats")->find("peak")->asDouble();
    CHECK(rr2.ok && p2 > p1 * 2.5, "gain 1.0 suena mucho más fuerte que 0.2 (parámetro real)");

    auto bad = exec(d, "instrument.set_param",
                    "{\"trackId\":" + std::to_string(tid) + ",\"paramId\":99,\"value\":0.5}");
    CHECK(!bad.ok && bad.error.code == "NOT_FOUND", "paramId inexistente -> NOT_FOUND");
    auto badr = exec(d, "instrument.set_param",
                     "{\"trackId\":" + std::to_string(tid) + ",\"paramId\":0,\"value\":5}");
    CHECK(!badr.ok && badr.error.code == "VALIDATION_OUT_OF_RANGE", "valor fuera de rango del parámetro rechazado");

    // El parámetro persiste en el proyecto guardado.
    fs::path pf = g_tmp / "clap.daw.json";
    auto sv = exec(d, "project.save", "{\"path\":\"" + pf.string() + "\"}");
    CHECK(sv.ok, "guardar proyecto con CLAP ok");
    std::ifstream in(pf);
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(content.find("clap:") != std::string::npos, "el kind clap: persiste en el .daw.json");
    Dispatcher d2;
    d2.allowDir(g_tmp.string());
    d2.allowDir(exeDirPath().string());
    auto ld = exec(d2, "project.load", "{\"path\":\"" + pf.string() + "\"}");
    CHECK(ld.ok, "recargar proyecto CLAP ok");
    auto rr3 = exec(d2, "render.offline", "{\"outputPath\":\"" + (g_tmp / "clap3.wav").string() + "\"}");
    CHECK(rr3.ok && std::fabs(rr3.result.find("stats")->find("peak")->asDouble() - p2) < 1e-6,
          "render tras recarga reproduce el parámetro guardado");
}

static void testBackupAndStress() {
    g_current = "backup/estres";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    fs::path pf = g_tmp / "backup.daw.json";
    exec(d, "track.create", R"({"kind":"midi","name":"V1"})");
    auto sv1 = exec(d, "project.save", "{\"path\":\"" + pf.string() + "\"}");
    CHECK(sv1.ok, "guardado v1");
    exec(d, "track.create", R"({"kind":"midi","name":"V2"})");
    auto sv2 = exec(d, "project.save", "{\"path\":\"" + pf.string() + "\"}");
    CHECK(sv2.ok, "guardado v2");
    CHECK(fs::exists(fs::path(pf.string() + ".bak")), "existe .bak tras el segundo guardado");

    Dispatcher d2;
    d2.allowDir(g_tmp.string());
    auto lb = exec(d2, "project.load_backup", "{\"path\":\"" + pf.string() + "\"}", true);
    CHECK(lb.ok, "load_backup ok");
    auto lst = exec(d2, "track.list", "{}");
    CHECK(lst.result.asArray().size() == 1 && lst.result.asArray()[0].find("name")->asString() == "V1",
          "el backup restaura la versión anterior (V1)");

    // Estrés: 24 pistas x 1 clip x 32 notas; render completo sin fallos.
    Dispatcher ds;
    ds.allowDir(g_tmp.string());
    for (int i = 0; i < 24; ++i) {
        auto tr = exec(ds, "track.create",
                       "{\"kind\":\"midi\",\"name\":\"S" + std::to_string(i) + "\"}");
        int64_t tid = trackIdOf(tr);
        auto cl = exec(ds, "midi.create_clip",
                       "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":15360}");
        int64_t cid = clipIdOf(cl);
        for (int k = 0; k < 32; ++k) {
            auto n = exec(ds, "midi.add_note",
                          "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                              ",\"pitch\":" + std::to_string(40 + (k % 24)) +
                              ",\"startTick\":" + std::to_string(k * 480) +
                              ",\"lengthTicks\":240,\"velocity\":100}");
            if (!n.ok) { CHECK(false, "nota de estrés rechazada"); break; }
        }
    }
    auto sum = exec(ds, "analysis.project_summary", "{}");
    CHECK(sum.result.find("noteCount")->asInt() == 24 * 32, "768 notas creadas");
    auto rr = exec(ds, "render.offline",
                   "{\"outputPath\":\"" + (g_tmp / "stress.wav").string() + "\",\"normalize\":true}");
    CHECK(rr.ok && rr.result.find("stats")->find("peak")->asDouble() > 0.9,
          "render de estrés ok y normalizado (peak ~0.999)");
    CHECK(rr.result.find("stats")->find("frames")->asInt() == 384000, "8 segundos @48k (15360 ticks @120bpm)");
}

static void testLibrary() {
    g_current = "biblioteca";
    // WAVs de prueba en el temp (generados por el propio motor).
    Dispatcher gen;
    gen.allowDir(g_tmp.string());
    exec(gen, "track.create", R"({"kind":"midi","name":"L"})");
    auto rr = exec(gen, "render.offline",
                   "{\"outputPath\":\"" + (g_tmp / "mi-kick.wav").string() + "\",\"endTick\":960}");
    CHECK(rr.ok, "wav semilla para biblioteca");

    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto idx = exec(d, "library.index", "{\"directories\":[\"" + g_tmp.string() + "\"]}");
    CHECK(idx.ok && idx.result.find("count")->asInt() >= 1, "library.index encuentra WAVs");
    auto srch = exec(d, "library.search", R"({"query":"kick"})");
    CHECK(srch.ok && !srch.result.asArray().empty(), "library.search encuentra por nombre");
    auto srch2 = exec(d, "library.search", R"({"query":"inexistente-xyz"})");
    CHECK(srch2.ok && srch2.result.asArray().empty(), "búsqueda sin resultados -> lista vacía honesta");
    Dispatcher d2;
    auto srch3 = exec(d2, "library.search", R"({"query":"kick"})");
    CHECK(!srch3.ok && srch3.error.code == "INVALID_OPERATION", "search sin índice -> INVALID_OPERATION");

    // ---- Bibliotecas persistentes (DB propia del test) ----
    {
        // WAV de pulsos a 120 BPM (0.5 s por pulso) y melodia en Do mayor para estimaciones.
        auto writeTone = [&](const char* name, const std::vector<double>& freqs, double stepSec) {
            int sr = 48000;
            int total = static_cast<int>(sr * stepSec * freqs.size());
            std::vector<float> samples(static_cast<size_t>(total) * 2, 0.0f);
            for (int i = 0; i < total; ++i) {
                double t = static_cast<double>(i) / sr;
                size_t ni = static_cast<size_t>(t / stepSec);
                double f = freqs[ni % freqs.size()];
                double lt = std::fmod(t, stepSec);
                double v = std::sin(2.0 * 3.141592653589793 * f * t) * std::exp(-lt * 6.0) * 0.7;
                samples[static_cast<size_t>(i) * 2] = static_cast<float>(v);
                samples[static_cast<size_t>(i) * 2 + 1] = static_cast<float>(v);
            }
            std::string werr2;
            daw::audio::writeWav((g_tmp / name).string(), samples.data(), total, 2, sr, daw::audio::BitDepth::Pcm16, werr2);
        };
        writeTone("pulso.wav", {120.0, 120.0, 120.0, 120.0, 120.0, 120.0, 120.0, 120.0, 120.0, 120.0}, 0.5);
        writeTone("melodia.wav", {261.63, 329.63, 392.0, 523.25, 392.0, 329.63}, 0.4);

        _putenv_s("DAWAI_LIBRARY_DB", (g_tmp / "libdb.json").string().c_str());
        Dispatcher db;
        db.allowDir(g_tmp.string());
        auto add = exec(db, "library.add",
                        "{\"path\":\"" + g_tmp.string() + "\",\"name\":\"Tmp\"}");
        CHECK(add.ok && add.result.find("added")->asInt() >= 2, "library.add registra y escanea");
        std::string libId = add.result.find("id")->asString();
        auto lst = exec(db, "library.list", "{}");
        CHECK(lst.ok && lst.result.find("libraries")->asArray().size() == 1, "library.list muestra la biblioteca");
        auto sKick = exec(db, "library.search", R"({"query":"kick"})");
        CHECK(sKick.ok && !sKick.result.asArray().empty(), "search en DB encuentra kick");
        std::string kickPath = sKick.result.asArray()[0].find("path")->asString();

        auto metaPulse = exec(db, "library.get_metadata",
                              "{\"path\":\"" + (g_tmp / "pulso.wav").string() + "\"}");
        double bpmEst = metaPulse.ok && metaPulse.result.find("bpm") ? metaPulse.result.find("bpm")->asDouble() : 0;
        CHECK(metaPulse.ok && bpmEst > 55 && bpmEst < 185 && metaPulse.result.find("bpmEstimated")->asBool(),
              "BPM estimado presente y marcado como estimacion");
        auto metaMel = exec(db, "library.get_metadata",
                            "{\"path\":\"" + (g_tmp / "melodia.wav").string() + "\"}");
        std::string keyEst = metaMel.ok && metaMel.result.find("key") ? metaMel.result.find("key")->asString() : "";
        CHECK(metaMel.ok && !keyEst.empty() && keyEst.find("C") != std::string::npos &&
                  metaMel.result.find("keyEstimated")->asBool(),
              "tonalidad estimada presente (melodia en C)");

        auto tg = exec(db, "library.set_tags",
                       "{\"path\":\"" + kickPath + "\",\"tags\":[\"kick\",\"test\"]}");
        CHECK(tg.ok, "library.set_tags ok");
        auto fv = exec(db, "library.set_favorite",
                       "{\"path\":\"" + kickPath + "\",\"favorite\":true}");
        CHECK(fv.ok, "library.set_favorite ok");
        auto byTag = exec(db, "library.search", R"({"tag":"kick"})");
        CHECK(byTag.ok && !byTag.result.asArray().empty(), "search por etiqueta");
        auto byFav = exec(db, "library.search", R"({"favorite":true})");
        CHECK(byFav.ok && !byFav.result.asArray().empty(), "search solo favoritos");

        auto col = exec(db, "library.create_collection", R"({"name":"Favoritos de prueba"})");
        CHECK(col.ok, "library.create_collection ok");
        std::string colId = col.result.find("id")->asString();
        auto ac = exec(db, "library.add_to_collection",
                       "{\"collectionId\":\"" + colId + "\",\"path\":\"" + kickPath + "\"}");
        CHECK(ac.ok, "library.add_to_collection ok");
        auto byCol = exec(db, "library.search", "{\"collectionId\":\"" + colId + "\"}");
        CHECK(byCol.ok && byCol.result.asArray().size() == 1, "search por coleccion");

        // Escaneo incremental: archivo nuevo -> added; borrado -> removed
        fs::copy_file(g_tmp / "pulso.wav", g_tmp / "pulso2.wav", fs::copy_options::overwrite_existing);
        auto scan1 = exec(db, "library.scan", "{}");
        int64_t addedN = -1;
        if (scan1.ok)
            for (const auto& lr : scan1.result.find("libraries")->asArray())
                if (lr.find("libraryId")->asString() == libId) addedN = lr.find("added")->asInt();
        CHECK(addedN >= 1, "scan incremental detecta archivo nuevo");
        fs::remove(g_tmp / "pulso2.wav");
        auto scan2 = exec(db, "library.scan", "{}");
        int64_t removedN = -1;
        if (scan2.ok)
            for (const auto& lr : scan2.result.find("libraries")->asArray())
                if (lr.find("libraryId")->asString() == libId) removedN = lr.find("removed")->asInt();
        CHECK(removedN >= 1, "scan incremental detecta archivo eliminado");

        // Carga en sampler y en playlist
        auto trk = exec(db, "track.create", R"({"kind":"midi","name":"Samp"})");
        int64_t ttId = trackIdOf(trk);
        auto ls1 = exec(db, "library.load_sample",
                        "{\"path\":\"" + kickPath + "\",\"trackId\":" + std::to_string(ttId) + ",\"target\":\"sampler\"}");
        CHECK(ls1.ok, "library.load_sample a sampler");
        auto tgk = exec(db, "track.get", "{\"trackId\":" + std::to_string(ttId) + "}");
        CHECK(tgk.ok && tgk.result.find("instrument") && !tgk.result.find("instrument")->isNull() &&
                  tgk.result.find("instrument")->find("kind")->asString().find("dawai.sampler:") == 0,
              "sampler asignado con la ruta del sample");
        auto ls2 = exec(db, "library.load_sample", "{\"path\":\"" + kickPath + "\"}");
        CHECK(ls2.ok && ls2.result.find("createdTrack")->asBool(), "load_sample en playlist crea pista de audio si falta");

        // Persistencia entre instancias (mismo DB)
        Dispatcher db2;
        db2.allowDir(g_tmp.string());
        auto lstPersist = exec(db2, "library.list", "{}");
        CHECK(lstPersist.ok && lstPersist.result.find("libraries")->asArray().size() == 1,
              "biblioteca persiste entre instancias (DB en disco)");

        // Remove: quita del registro sin borrar archivos
        auto rm = exec(db, "library.remove", "{\"libraryId\":\"" + libId + "\"}");
        CHECK(rm.ok && fs::exists(kickPath), "library.remove no borra los archivos del usuario");
        _putenv_s("DAWAI_LIBRARY_DB", "");
    }
}

static void testEffects() {
    g_current = "efectos-eq/comp/delay";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"FX"})");
    int64_t tid = trackIdOf(tr);
    auto cl = exec(d, "midi.create_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":1920}");
    int64_t cid = clipIdOf(cl);
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
             ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":960,\"velocity\":127}");

    auto renderPeak = [&](const char* fname) {
        auto rr = exec(d, "render.offline",
                       "{\"outputPath\":\"" + (g_tmp / fname).string() + "\"}");
        return rr.ok ? rr.result.find("stats")->find("peak")->asDouble() : -1;
    };
    double peakBase = renderPeak("fx-base.wav");
    CHECK(peakBase > 0.1, "señal base del test de efectos");

    // EQ: +12 dB a 440 Hz sobre la nota (pitch 69)
    auto eq = exec(d, "effects.add", "{\"trackId\":" + std::to_string(tid) + ",\"kind\":\"eq\"}");
    CHECK(eq.ok, "eq añadido");
    int64_t eqId = eq.result.find("id")->asInt();
    auto up = exec(d, "effects.update",
                   "{\"trackId\":" + std::to_string(tid) + ",\"effectId\":" + std::to_string(eqId) +
                       ",\"params\":{\"f1\":440,\"g1\":12,\"q1\":2}}");
    CHECK(up.ok, "eq actualizado");
    double peakEq = renderPeak("fx-eq.wav");
    CHECK(peakEq > peakBase * 1.7, "EQ +12dB a 440Hz sube el peak real (>x1.7)");

    auto resp = exec(d, "effects.response",
                     "{\"trackId\":" + std::to_string(tid) + ",\"effectId\":" + std::to_string(eqId) + "}");
    CHECK(resp.ok, "effects.response ok");
    double at440 = -99, at4000 = -99;
    if (resp.ok) {
        auto& fsArr = resp.result.find("frequenciesHz")->asArray();
        auto& gsArr = resp.result.find("gainDb")->asArray();
        for (size_t i = 0; i < fsArr.size(); ++i) {
            double f = fsArr[i].asDouble();
            if (std::fabs(f - 440) < 60) at440 = gsArr[i].asDouble();
            if (std::fabs(f - 4000) < 600) at4000 = gsArr[i].asDouble();
        }
    }
    CHECK(at440 > 8.0 && at440 < 15.0, "la curva medida en 440 Hz refleja ~+12 dB");
    CHECK(std::fabs(at4000) < 3.0, "la curva en 4000 Hz sigue ~0 dB");

    // Compresor tras el EQ: threshold bajo y ratio alto deben reducir
    auto comp = exec(d, "effects.add",
                     "{\"trackId\":" + std::to_string(tid) + ",\"kind\":\"compressor\"}");
    int64_t compId = comp.result.find("id")->asInt();
    exec(d, "effects.update",
         "{\"trackId\":" + std::to_string(tid) + ",\"effectId\":" + std::to_string(compId) +
             ",\"params\":{\"thresholdDb\":-30,\"ratio\":10,\"attackMs\":1,\"kneeDb\":0,\"makeupDb\":0}}");
    double peakComp = renderPeak("fx-comp.wav");
    CHECK(peakComp > 0 && peakComp < peakEq * 0.6, "el compresor reduce el peak real (<60% del pre-comp)");

    // Makeup gain recupera nivel
    exec(d, "effects.update",
         "{\"trackId\":" + std::to_string(tid) + ",\"effectId\":" + std::to_string(compId) +
             ",\"params\":{\"makeupDb\":12}}");
    double peakMakeup = renderPeak("fx-makeup.wav");
    CHECK(peakMakeup > peakComp * 2.5, "makeup +12dB multiplica el peak >x2.5");

    // Bypass del EQ: vuelve cerca del nivel base (el comp sigue; se desactiva también)
    exec(d, "effects.update",
         "{\"trackId\":" + std::to_string(tid) + ",\"effectId\":" + std::to_string(eqId) + ",\"enabled\":false}");
    exec(d, "effects.update",
         "{\"trackId\":" + std::to_string(tid) + ",\"effectId\":" + std::to_string(compId) + ",\"enabled\":false}");
    double peakBypass = renderPeak("fx-bypass.wav");
    CHECK(std::fabs(peakBypass - peakBase) / peakBase < 0.2, "bypass de la cadena: peak ~ base (±20%)");

    // Validaciones
    auto bad = exec(d, "effects.add",
                    "{\"trackId\":" + std::to_string(tid) + ",\"kind\":\"reverb-inventada\"}");
    CHECK(!bad.ok && bad.error.code == "VALIDATION_OUT_OF_RANGE", "kind inexistente rechazado");
    bad = exec(d, "effects.update",
               "{\"trackId\":" + std::to_string(tid) + ",\"effectId\":" + std::to_string(eqId) +
                   ",\"params\":{\"foo\":1}}");
    CHECK(!bad.ok && bad.error.code == "VALIDATION_UNKNOWN_FIELD", "parámetro desconocido rechazado");
    bad = exec(d, "effects.update",
               "{\"trackId\":" + std::to_string(tid) + ",\"effectId\":" + std::to_string(compId) +
                   ",\"params\":{\"thresholdDb\":10}}");
    CHECK(!bad.ok && bad.error.code == "VALIDATION_OUT_OF_RANGE", "threshold fuera de rango rechazado");
    bad = exec(d, "effects.remove",
               "{\"trackId\":" + std::to_string(tid) + ",\"effectId\":" + std::to_string(eqId) + "}", false);
    CHECK(!bad.ok && bad.error.code == "CONFIRMATION_REQUIRED", "remove sin confirm rechazado");

    // Persistencia de la cadena
    fs::path pf = g_tmp / "fx.daw.json";
    auto sv = exec(d, "project.save", "{\"path\":\"" + pf.string() + "\"}");
    CHECK(sv.ok, "guardar con efectos");
    Dispatcher d2;
    d2.allowDir(g_tmp.string());
    auto ld = exec(d2, "project.load", "{\"path\":\"" + pf.string() + "\"}");
    CHECK(ld.ok, "recargar con efectos");
    auto lst = exec(d2, "effects.list", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(lst.ok && lst.result.asArray().size() == 2, "la cadena de 2 efectos sobrevive al guardado");
}

static void testDelayEcho() {
    g_current = "efecto-delay";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Eco"})");
    int64_t tid = trackIdOf(tr);
    auto cl = exec(d, "midi.create_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":1920}");
    int64_t cid = clipIdOf(cl);
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
             ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":120,\"velocity\":127}");
    auto dl = exec(d, "effects.add", "{\"trackId\":" + std::to_string(tid) + ",\"kind\":\"delay\"}");
    int64_t did = dl.result.find("id")->asInt();
    exec(d, "effects.update",
         "{\"trackId\":" + std::to_string(tid) + ",\"effectId\":" + std::to_string(did) +
             ",\"params\":{\"delayMs\":500,\"feedback\":0,\"mix\":0.8}}");
    fs::path wavPath = g_tmp / "echo.wav";
    auto rr = exec(d, "render.offline", "{\"outputPath\":\"" + wavPath.string() + "\"}");
    CHECK(rr.ok, "render con delay ok");
    daw::audio::WavData w;
    std::string err;
    CHECK(daw::audio::readWav(wavPath.string(), w, err), "wav del eco legible");
    auto peakWindow = [&](int64_t fromFr, int64_t toFr) {
        double pk = 0;
        for (int64_t f = fromFr; f < toFr && f < w.frames(); ++f)
            for (int c = 0; c < w.channels; ++c)
                pk = std::max(pk, static_cast<double>(std::fabs(w.samples[static_cast<size_t>(f * w.channels + c)])));
        return pk;
    };
    double first = peakWindow(0, 4800);            // 0–100 ms
    double eco = peakWindow(22000, 28000);         // ~460–580 ms (eco a 500 ms)
    CHECK(first > 0.1, "nota directa presente");
    CHECK(eco > first * 0.3, "el eco a 500 ms se repite en la señal real");
}

static void testPdc() {
    g_current = "pdc";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto mkTrack = [&](const char* name, double pan) {
        auto tr = exec(d, "track.create", "{\"kind\":\"midi\",\"name\":\"" + std::string(name) + "\"}");
        int64_t tid = trackIdOf(tr);
        exec(d, "mixer.set_pan", "{\"trackId\":" + std::to_string(tid) + ",\"pan\":" + std::to_string(pan) + "}");
        auto cl = exec(d, "midi.create_clip",
                       "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":1920}");
        exec(d, "midi.add_note",
             "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(clipIdOf(cl)) +
                 ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":120,\"velocity\":127}");
        return tid;
    };
    int64_t a = mkTrack("A-con-lookahead", -1);
    int64_t b = mkTrack("B-plana", 1);
    auto comp = exec(d, "effects.add", "{\"trackId\":" + std::to_string(a) + ",\"kind\":\"compressor\"}");
    int64_t compId = comp.result.find("id")->asInt();
    exec(d, "effects.update",
         "{\"trackId\":" + std::to_string(a) + ",\"effectId\":" + std::to_string(compId) +
             ",\"params\":{\"thresholdDb\":-60,\"ratio\":1,\"lookaheadMs\":10}}");

    auto getInfo = [&]() { return exec(d, "pdc.get", "{}"); };
    auto findTrack = [&](const json::Value& info, int64_t tid) {
        for (const auto& t : info.find("tracks")->asArray())
            if (t.find("trackId")->asInt() == tid) return t;
        return json::Value::null();
    };
    auto info = getInfo();
    CHECK(info.ok && info.result.find("globalMaxLatencySamples")->asInt() == 480, "globalMax = 480 (10 ms @48k)");
    CHECK(findTrack(info.result, a).find("directDelaySamples")->asInt() == 0, "A (latente) sin retardo directo");
    CHECK(findTrack(info.result, b).find("directDelaySamples")->asInt() == 480, "B compensada +480");

    auto renderWav = [&](const char* fname) {
        fs::path p = g_tmp / fname;
        auto rr = exec(d, "render.offline", "{\"outputPath\":\"" + p.string() + "\"}");
        daw::audio::WavData w;
        std::string err;
        bool ok = rr.ok && daw::audio::readWav(p.string(), w, err);
        return std::pair<bool, daw::audio::WavData>(ok, w);
    };
    auto firstCross = [](const daw::audio::WavData& w, int ch, double frac) {
        double pk = 0;
        for (int64_t f = 0; f < std::min<int64_t>(w.frames(), 4800); ++f)
            pk = std::max(pk, static_cast<double>(std::fabs(w.samples[static_cast<size_t>(f * w.channels + ch)])));
        for (int64_t f = 0; f < w.frames(); ++f)
            if (std::fabs(w.samples[static_cast<size_t>(f * w.channels + ch)]) > frac * pk) return static_cast<int64_t>(f);
        return static_cast<int64_t>(-1);
    };

    auto [ok1, w1] = renderWav("pdc-on.wav");
    CHECK(ok1, "render PDC on legible");
    int64_t xl = firstCross(w1, 0, 0.1), xr = firstCross(w1, 1, 0.1);
    CHECK(std::llabs(xl - xr) <= 2, "PDC activa: L y R alineadas (<=2 muestras)");

    exec(d, "pdc.set_enabled", R"({"enabled":false})");
    auto [ok2, w2] = renderWav("pdc-off.wav");
    int64_t xl2 = firstCross(w2, 0, 0.1), xr2 = firstCross(w2, 1, 0.1);
    CHECK(xl2 - xr2 >= 400, "PDC desactivada: L (con lookahead) llega ~480 muestras despues que R");
    exec(d, "pdc.set_enabled", R"({"enabled":true})");

    // Cambio de latencia en caliente: lookahead 20 ms -> global 960
    exec(d, "effects.update",
         "{\"trackId\":" + std::to_string(a) + ",\"effectId\":" + std::to_string(compId) +
             ",\"params\":{\"lookaheadMs\":20}}");
    info = getInfo();
    CHECK(info.result.find("globalMaxLatencySamples")->asInt() == 960, "lookahead 20ms -> global 960");

    // Ruta por bus: bus con su propio lookahead de 5 ms (240)
    auto busTr = exec(d, "track.create", R"({"kind":"bus","name":"Sala"})");
    int64_t busId = trackIdOf(busTr);
    exec(d, "mixer.create_send", "{\"trackId\":" + std::to_string(a) + ",\"busTrackId\":" + std::to_string(busId) + "}");
    exec(d, "mixer.create_send", "{\"trackId\":" + std::to_string(b) + ",\"busTrackId\":" + std::to_string(busId) + "}");
    auto bcomp = exec(d, "effects.add", "{\"trackId\":" + std::to_string(busId) + ",\"kind\":\"compressor\"}");
    exec(d, "effects.update",
         "{\"trackId\":" + std::to_string(busId) + ",\"effectId\":" +
             std::to_string(bcomp.result.find("id")->asInt()) +
             ",\"params\":{\"thresholdDb\":-60,\"ratio\":1,\"lookaheadMs\":5}}");
    info = getInfo();
    CHECK(info.result.find("globalMaxLatencySamples")->asInt() == 1200, "global = busInputMax 960 + bus 240");
    CHECK(findTrack(info.result, b).find("directDelaySamples")->asInt() == 1200, "B directa compensada a 1200");
    auto& buses = info.result.find("buses")->asArray();
    CHECK(!buses.empty() && buses[0].find("inputMaxLatencySamples")->asInt() == 960 &&
              buses[0].find("outputDelaySamples")->asInt() == 0,
          "bus: inputMax=960, outputDelay=0");

    // Independencia del tamaño de bloque (BlockRenderer directo: 64 vs 4096)
    auto runBlocks = [&](int block) {
        daw::audio::BlockRenderer br;
        std::string err;
        if (!br.init(d.project(), 48000, 2, "", err)) return std::pair<int64_t, int64_t>(-1, -1);
        std::vector<float> out(static_cast<size_t>(block) * 2);
        std::vector<float> all;
        all.reserve(48000 * 2);
        br.seekSample(0);
        for (int64_t done = 0; done < 48000; done += block) {
            int n = static_cast<int>(std::min<int64_t>(block, 48000 - done));
            br.renderBlock(out.data(), n, done);
            all.insert(all.end(), out.begin(), out.begin() + static_cast<long>(n) * 2);
        }
        daw::audio::WavData w;
        w.sampleRate = 48000; w.channels = 2; w.samples = all;
        return std::pair<int64_t, int64_t>(firstCross(w, 0, 0.1), firstCross(w, 1, 0.1));
    };
    auto p64 = runBlocks(64);
    auto p4096 = runBlocks(4096);
    CHECK(p64 == p4096, "la alineación no depende del tamaño de bloque (64 vs 4096)");
    CHECK(std::llabs(p64.first - p64.second) <= 2, "canales alineados también vía BlockRenderer");
}

static void testLoudness() {
    g_current = "lufs-bs1770";
    const int sr = 48000;
    auto sine = [&](int64_t frames, int channels, double freq, double amp, double phase = 0) {
        std::vector<float> out(static_cast<size_t>(frames) * static_cast<size_t>(channels));
        for (int64_t f = 0; f < frames; ++f) {
            float s = static_cast<float>(amp * std::sin(2.0 * 3.141592653589793 * freq * f / sr + phase));
            for (int c = 0; c < channels; ++c) out[static_cast<size_t>(f) * channels + c] = s;
        }
        return out;
    };
    auto dbAmp = [](double db) { return std::pow(10.0, db / 20.0); };

    // Caso EBU 3341 nº1: seno estéreo 1 kHz a -23 dBFS -> -23 LUFS integrado.
    {
        auto buf = sine(10LL * sr, 2, 1000, dbAmp(-23));
        auto r = daw::audio::measureLoudness(buf.data(), 10LL * sr, 2, sr);
        std::cout << "  [lufs] estereo 1kHz -23dBFS -> " << r.integratedLufs << " LUFS (esperado -23)\n";
        CHECK(std::fabs(r.integratedLufs + 23.0) < 0.6, "1 kHz estéreo a -23 dBFS integra -23 LUFS (±0.6)");
    }
    // Mono 1 kHz amplitud 0.5: respecto al caso estéreo de referencia,
    // 10log10(z_mono/z_estereo) = 10log10(0.125/0.00502) ≈ +13.96 -> ≈ -9.04 LUFS.
    {
        auto buf = sine(5LL * sr, 1, 1000, 0.5);
        auto r = daw::audio::measureLoudness(buf.data(), 5LL * sr, 1, sr);
        std::cout << "  [lufs] mono 1kHz amp0.5 -> " << r.integratedLufs << " LUFS (esperado -9.04)\n";
        CHECK(std::fabs(r.integratedLufs + 9.04) < 0.6, "mono 1 kHz 0.5 -> -9.04 LUFS (±0.6)");
    }
    // Puerta relativa: 10 s a -50 dBFS deben excluirse; queda el tramo a -23.
    {
        std::vector<float> buf;
        auto a = sine(10LL * sr, 2, 1000, dbAmp(-50));
        auto b = sine(10LL * sr, 2, 1000, dbAmp(-23));
        buf.insert(buf.end(), a.begin(), a.end());
        buf.insert(buf.end(), b.begin(), b.end());
        auto r = daw::audio::measureLoudness(buf.data(), 20LL * sr, 2, sr);
        std::cout << "  [lufs] gate relativo (-50 seguido de -23) -> " << r.integratedLufs << " LUFS (esperado ~-23)\n";
        CHECK(r.integratedLufs > -24.5, "la puerta relativa excluye el tramo silencioso (sin gate sería ~-26)");
    }
    // Silencio absoluto: sin señal integrada.
    {
        std::vector<float> buf(static_cast<size_t>(2LL * sr) * 2, 0.0f);
        auto r = daw::audio::measureLoudness(buf.data(), 2LL * sr, 2, sr);
        CHECK(!r.hasSignal && std::isinf(r.integratedLufs), "silencio -> sin loudness integrado");
    }
    // True peak: seno a fs/4 con fase 60°; las muestras pierden la cresta.
    {
        auto buf = sine(sr, 1, sr / 4.0, 0.5, 3.141592653589793 / 3.0);
        double samplePeak = 0;
        for (float s : buf) samplePeak = std::max(samplePeak, static_cast<double>(std::fabs(s)));
        auto r = daw::audio::measureLoudness(buf.data(), sr, 1, sr);
        double samplePeakDb = 20.0 * std::log10(samplePeak);
        std::cout << "  [lufs] truepeak fs/4 fase60 -> " << r.truePeakDbTp << " dBTP (muestra: " << samplePeakDb << ", esperado ~-6.02)\n";
        CHECK(std::fabs(r.truePeakDbTp + 6.02) < 0.5, "true peak recupera la cresta (~-6.02 dBTP)");
        CHECK(r.truePeakDbTp > samplePeakDb + 0.5, "true peak supera al sample peak (que pierde la cresta)");
    }
    // LRA: 10 s a -36 y 10 s a -18 -> rango ~18 LU.
    {
        std::vector<float> buf;
        auto a = sine(10LL * sr, 2, 1000, dbAmp(-36));
        auto b = sine(10LL * sr, 2, 1000, dbAmp(-18));
        buf.insert(buf.end(), a.begin(), a.end());
        buf.insert(buf.end(), b.begin(), b.end());
        auto r = daw::audio::measureLoudness(buf.data(), 20LL * sr, 2, sr);
        std::cout << "  [lufs] LRA (-36/-18) -> " << r.loudnessRangeLu << " LU (esperado ~18)\n";
        CHECK(r.loudnessRangeLu > 14 && r.loudnessRangeLu < 22, "LRA ≈ 18 LU (±4)");
        CHECK(r.shortTermMaxLufs > -20, "short-term max cerca del tramo alto (-18)");
    }
    // Señal corta (<400 ms): un solo bloque con toda la señal.
    {
        auto buf = sine(sr / 5, 2, 1000, dbAmp(-23));
        auto r = daw::audio::measureLoudness(buf.data(), sr / 5, 2, sr);
        std::cout << "  [lufs] 200ms -23dBFS -> " << r.integratedLufs << " LUFS\n";
        CHECK(std::fabs(r.integratedLufs + 23.0) < 1.5, "señal corta integrada ≈ -23 LUFS");
    }
}

static void testMp3() {
    g_current = "mp3";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"MP3Track"})");
    int64_t tid = trackIdOf(tr);
    auto cl = exec(d, "midi.create_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":3840}");
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(clipIdOf(cl)) +
             ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":960,\"velocity\":120}");
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(clipIdOf(cl)) +
             ",\"pitch\":72,\"startTick\":960,\"lengthTicks\":960,\"velocity\":120}");

    fs::path mp3 = g_tmp / "test.mp3";
    auto rr = exec(d, "render.mp3",
                   "{\"outputPath\":\"" + mp3.string() + "\",\"bitrateKbps\":192}");
    if (!rr.ok) {
        std::cerr << "  [mp3] encoder no disponible/fallo: " << rr.error.code << " " << rr.error.message << "\n";
        CHECK(false, "render.mp3 debe funcionar con Media Foundation en este Windows");
        return;
    }
    CHECK(rr.ok, "render.mp3 ok");
    std::ifstream in(mp3, std::ios::binary);
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(bytes.size() > 10000, "el MP3 tiene tamano real (>10 KB para 2 s @192k)");
    // Buscar frames MPEG Layer III: sync 0xFFE, version MPEG1, layer III.
    static const int kBitrates[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0}; // MPEG1 L3 kbps
    int framesFound = 0;
    int declaredBitrate = 0;
    for (size_t i = 0; i + 4 < bytes.size(); ++i) {
        if (bytes[i] == 0xFF && (bytes[i + 1] & 0xE0) == 0xE0) {
            int version = (bytes[i + 1] >> 3) & 3; // 3 = MPEG1
            int layer = (bytes[i + 1] >> 1) & 3;   // 1 = Layer III
            int brIdx = (bytes[i + 2] >> 4) & 15;
            if (version == 3 && layer == 1 && brIdx > 0 && brIdx < 15) {
                ++framesFound;
                if (!declaredBitrate) declaredBitrate = kBitrates[brIdx];
            }
        }
    }
    std::cout << "  [mp3] bytes=" << bytes.size() << " frames=" << framesFound
              << " bitrateDeclarado=" << declaredBitrate << " kbps\n";
    CHECK(framesFound >= 20, "hay frames MPEG1 Layer III reales en el archivo");
    CHECK(declaredBitrate == 192, "el stream declara 192 kbps como se pidio");

    auto bad = exec(d, "render.mp3",
                    "{\"outputPath\":\"" + (g_tmp / "x.mp3").string() + "\",\"bitrateKbps\":999}");
    CHECK(!bad.ok && bad.error.code == "VALIDATION_OUT_OF_RANGE", "bitrate invalido rechazado");

    // Simulate no escribe archivo
    fs::path simPath = g_tmp / "sim.mp3";
    auto sim = exec(d, "render.mp3", "{\"outputPath\":\"" + simPath.string() + "\"}", false, true);
    CHECK(sim.ok && !fs::exists(simPath), "render.mp3 simulate no escribe el archivo");
}

static void testRecording() {
    g_current = "recording";
    // --- Anillo SPSC: orden, wrap y descarte ---
    {
        daw::audio::SampleRing ring(8, 2);
        std::vector<float> in(6 * 2);
        for (int i = 0; i < 6; ++i) { in[static_cast<size_t>(i) * 2] = static_cast<float>(i); in[static_cast<size_t>(i) * 2 + 1] = -static_cast<float>(i); }
        CHECK(ring.push(in.data(), 6) == 0, "ring: push 6 sin descarte");
        std::vector<float> out(4 * 2, 0);
        CHECK(ring.read(out.data(), 4, 2) == 4 && out[0] == 0.0f && out[6] == 3.0f, "ring: lee en orden 0..3");
        std::vector<float> in2(6 * 2);
        for (int i = 0; i < 6; ++i) { in2[static_cast<size_t>(i) * 2] = 10.0f + i; in2[static_cast<size_t>(i) * 2 + 1] = 0; }
        ring.push(in2.data(), 6); // wrap-around (quedaban 2, caben 6)
        std::vector<float> out2(8 * 2, 0);
        int64_t n = ring.read(out2.data(), 8, 2);
        CHECK(n == 8 && out2[0] == 4.0f && out2[2 * 2] == 10.0f, "ring: wrap-around conserva orden");
        std::vector<float> big(20 * 2, 1.0f);
        int64_t dropped = ring.push(big.data(), 20);
        CHECK(dropped > 0 && ring.droppedFrames() > 0, "ring: desborde descarta y contabiliza");
    }
    // --- Monitor sintético: el anillo suena por la pista con monitor ---
    {
        Dispatcher d;
        d.allowDir(g_tmp.string());
        auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Mon"})");
        int64_t tid = trackIdOf(tr);
        d.project().findTrack(tid)->monitor = true;
        auto ring = std::make_shared<daw::audio::SampleRing>(48000, 2);
        std::vector<float> dc(480 * 2, 0.5f);
        ring->push(dc.data(), 480);
        daw::audio::BlockRenderer br;
        std::string err;
        CHECK(br.init(d.project(), 48000, 2, "", err), "renderer monitor init");
        br.setMonitorRing(ring);
        br.seekSample(0);
        std::vector<float> out(480 * 2, 0.0f);
        br.renderBlock(out.data(), 480, 0);
        double pk = 0;
        for (float s : out) pk = std::max(pk, static_cast<double>(std::fabs(s)));
        std::cout << "  [rec] monitor sintetico peak=" << pk << " (esperado ~0.3536)\n";
        CHECK(std::fabs(pk - 0.3536) < 0.02, "monitor: el anillo se escucha por la pista (0.5 * pan central)");
    }
    // --- Flujo real con dispositivo (si existe) ---
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto tr = exec(d, "track.create", R"({"kind":"audio","name":"Voz"})");
    int64_t tid = trackIdOf(tr);
    fs::path projFile = g_tmp / "rec.daw.json";
    auto sv = exec(d, "project.save", "{\"path\":\"" + projFile.string() + "\"}");
    CHECK(sv.ok, "proyecto previo a grabar guardado");

    auto badDev = exec(d, "recording.start",
                       "{\"trackId\":" + std::to_string(tid) + ",\"deviceIndex\":999}");
    CHECK(!badDev.ok, "deviceIndex inexistente rechazado");

    auto devs = exec(d, "recording.list_devices", "{}");
    int64_t devCount = (devs.ok && devs.result.find("count")) ? devs.result.find("count")->asInt() : 0;
    std::cout << "  [rec] dispositivos de entrada: " << devCount << "\n";
    if (devCount == 0) {
        std::cout << "  [rec] SKIP flujo real: sin dispositivos de entrada en esta maquina\n";
        return;
    }
    auto st = exec(d, "recording.start", "{\"trackId\":" + std::to_string(tid) + "}");
    if (!st.ok) {
        std::cout << "  [rec] SKIP flujo real: el dispositivo no arranco (" << st.error.message << ")\n";
        return;
    }
    CHECK(st.ok, "recording.start ok en dispositivo real");
    auto status = exec(d, "recording.status", "{}");
    CHECK(status.ok && status.result.find("active")->asBool(), "status activo durante la grabacion");
    // Esperar a que el contador avance (la latencia de arranque del
    // dispositivo varía entre ejecuciones; no dormir una cantidad fija).
    for (int i = 0; i < 40; ++i) {
        auto s2 = exec(d, "recording.status", "{}");
        if (s2.ok && s2.result.find("framesWritten") && s2.result.find("framesWritten")->asInt() > 12000) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    auto stop = exec(d, "recording.stop", "{\"trackId\":" + std::to_string(tid) + ",\"startTick\":0}");
    CHECK(stop.ok, "recording.stop ok: " + (stop.ok ? std::string("") : stop.error.message));
    if (!stop.ok) return;
    int64_t frames = stop.result.find("frames")->asInt();
    std::string wavPath = stop.result.find("path")->asString();
    std::cout << "  [rec] toma frames=" << frames << " path=" << wavPath << "\n";
    CHECK(frames > 8000, "la toma contiene audio real capturado (>8000 frames)");
    CHECK(fs::exists(wavPath), "el archivo de la toma existe en recordings/");
    daw::audio::WavData w;
    std::string werr;
    CHECK(daw::audio::readWav(wavPath, w, werr), "la toma se relee como WAV");
    CHECK(w.frames() > 0, "WAV de la toma con frames");

    // Segunda toma: nombre distinto, la primera no se sobrescribe
    exec(d, "recording.start", "{\"trackId\":" + std::to_string(tid) + "}");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    auto stop2 = exec(d, "recording.stop", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(stop2.ok && stop2.result.find("path")->asString() != wavPath, "segunda toma con ruta distinta (sin sobrescribir)");
    CHECK(fs::exists(wavPath), "la primera toma sigue intacta");

    // Cancelar descarta
    exec(d, "recording.start", "{\"trackId\":" + std::to_string(tid) + "}");
    auto canc = exec(d, "recording.cancel", "{}");
    CHECK(canc.ok, "recording.cancel ok");
    auto status2 = exec(d, "recording.status", "{}");
    CHECK(status2.ok && !status2.result.find("active")->asBool(), "sin grabacion activa tras cancelar");

    // Persistencia: guardar, recargar y renderizar con las tomas
    auto sv2 = exec(d, "project.save", "{\"path\":\"" + projFile.string() + "\"}");
    CHECK(sv2.ok, "guardar proyecto con tomas");
    Dispatcher d2;
    d2.allowDir(g_tmp.string());
    auto ld = exec(d2, "project.load", "{\"path\":\"" + projFile.string() + "\"}");
    CHECK(ld.ok, "recargar proyecto con tomas");
    auto clips = exec(d2, "audio.list_clips", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(clips.ok && clips.result.asArray().size() == 2, "2 clips de tomas tras recargar");
    auto rr = exec(d2, "render.offline", "{\"outputPath\":\"" + (g_tmp / "rec-render.wav").string() + "\"}");
    CHECK(rr.ok, "render del proyecto recargado con tomas ok");
}

static void testVst3HostDirect() {
    g_current = "vst3-host-directo";
    fs::path plug = exeDirPath() / "daw-test-vst.vst3";
    if (!fs::exists(plug)) {
        std::cerr << "SKIP [vst3] fixture no encontrado en " << plug.string() << "\n";
        return;
    }
    std::string err;
    auto classes = daw::plugins::scanVst3Classes(plug.string(), err);
    std::cout << "  [vst3] clases=" << classes.size() << " err=" << err << "\n";
    for (auto& c : classes)
        std::cout << "  [vst3] clase " << c.classId << " '" << c.name << "' lat=" << c.latencySamples
                  << " editor=" << c.hasEditor << " instr=" << c.isInstrument
                  << " loadErr='" << c.loadError << "' params=" << c.params.size() << "\n";
    CHECK(classes.size() == 2, "scan encuentra las 2 clases del fixture");
    const daw::plugins::PluginInfo* sine = nullptr;
    const daw::plugins::PluginInfo* lat = nullptr;
    for (auto& c : classes) {
        if (c.name.find("Sine") != std::string::npos) sine = &c;
        if (c.name.find("Latency") != std::string::npos) lat = &c;
    }
    CHECK(sine && sine->loadError.empty() && sine->isInstrument, "Sine carga y es instrumento");
    CHECK(lat && lat->latencySamples == 256, "Latency declara 256 muestras");

    if (!sine) return;
    daw::plugins::Vst3PluginInstance inst;
    daw::plugins::PluginInfo info;
    bool ok = inst.load(plug.string(), sine->classId, 48000, 4096, {}, "", info, err);
    CHECK(ok, "load Sine ok: " + err);
    if (!ok) return;
    CHECK(info.params.size() >= 1 && info.params[0].name == "Gain", "parámetro Gain expuesto");

    std::vector<float> out(4800 * 2, 0.0f);
    std::vector<daw::plugins::PluginNoteEvent> ev;
    daw::plugins::PluginNoteEvent on;
    on.offset = 0; on.noteOn = true; on.pitch = 69; on.velocity = 1.0;
    ev.push_back(on);
    ok = inst.processStereo(out.data(), 4800, ev, {}, 0.0, err);
    double pk = 0;
    for (float s : out) pk = std::max(pk, static_cast<double>(std::fabs(s)));
    std::cout << "  [vst3] sine peak=" << pk << " err=" << err << "\n";
    CHECK(ok && pk > 0.3, "el instrumento suena (peak > 0.3 con gain 0.8)");

    // Estado: fijar gain 0.3, procesar (aplica vía eventos), guardar y restaurar.
    inst.setParamNormalized(0, 0.3);
    std::vector<float> discard(512 * 2, 0.0f);
    inst.processStereo(discard.data(), 512, {}, {}, 0.0, err);
    std::string state;
    CHECK(inst.getStateBase64(state, err) && !state.empty(), "getStateBase64 ok");
    daw::plugins::Vst3PluginInstance inst2;
    daw::plugins::PluginInfo info2;
    ok = inst2.load(plug.string(), sine->classId, 48000, 4096, {}, state, info2, err);
    CHECK(ok, "load con estado restaurado ok: " + err);
    double restored = -1;
    for (auto& pp : info2.params) if (pp.id == 0) restored = pp.currentValue;
    std::cout << "  [vst3] gain restaurado=" << restored << " (esperado 0.3)\n";
    CHECK(std::fabs(restored - 0.3) < 0.05, "el estado restaura el gain 0.3");

    // Editor nativo sobre ventana padre real (oculta) + bombeo de mensajes.
    HWND parent = CreateWindowExA(0, "STATIC", "", WS_OVERLAPPED, 0, 0, 400, 300, nullptr, nullptr, nullptr, nullptr);
    CHECK(parent != nullptr, "ventana padre creada");
    if (parent) {
        std::string eerr;
        bool eok = inst2.openEditor(parent, eerr);
        CHECK(eok && inst2.editorOpen(), "openEditor ok: " + eerr);
        auto sz = inst2.editorSize();
        CHECK(sz.first == 220 && sz.second == 130, "tamaño del editor 220x130");
        MSG msg;
        auto t0 = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(300)) {
            while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        inst2.closeEditor();
        CHECK(!inst2.editorOpen(), "closeEditor ok");
        DestroyWindow(parent);
    }

    // Efecto con latencia: impulso a la salida retardado exactamente 256.
    if (lat) {
        daw::plugins::Vst3PluginInstance fx;
        daw::plugins::PluginInfo fxInfo;
        ok = fx.load(plug.string(), lat->classId, 48000, 4096, {}, "", fxInfo, err);
        CHECK(ok, "load LatencyEffect ok: " + err);
        if (ok) {
            std::vector<float> in(1024 * 2, 0.0f), outb(1024 * 2, 0.0f);
            in[0] = 1.0f; in[1] = 1.0f;
            ok = fx.processEffect(in.data(), outb.data(), 1024, {}, 0.0, err);
            int64_t peakIdx = -1;
            double best = 0;
            for (int64_t f = 0; f < 1024; ++f) {
                double a = std::fabs(outb[static_cast<size_t>(f) * 2]);
                if (a > best) { best = a; peakIdx = f; }
            }
            std::cout << "  [vst3] impulso: peakIdx=" << peakIdx << " val=" << best << "\n";
            CHECK(ok && peakIdx == 256, "la latencia declarada (256) coincide con el retardo real");
        }
    }
}

static void testVst3Integration() {
    g_current = "vst3-integracion";
    fs::path plug = exeDirPath() / "daw-test-vst.vst3";
    fs::path clapPlug = exeDirPath() / "daw-test.clap";
    if (!fs::exists(plug)) {
        std::cerr << "SKIP [vst3-int] fixture no encontrado\n";
        return;
    }
    Dispatcher d;
    d.allowDir(g_tmp.string());
    d.allowDir(exeDirPath().string());

    // Scan real a traves del dispatcher: 2 clases VST3 cargables verificadas.
    auto scan = exec(d, "plugin.scan", "{\"directories\":[\"" + exeDirPath().string() + "\"]}");
    CHECK(scan.ok, "plugin.scan ok");
    std::string sineClass, latencyClass;
    if (scan.ok) {
        for (const auto& e : scan.result.find("plugins")->asArray()) {
            if (!e.find("format") || e.find("format")->asString() != "vst3") continue;
            std::string nm = e.find("name") ? e.find("name")->asString() : "";
            bool loadable = e.find("loadable") && e.find("loadable")->asBool();
            if (nm.find("Sine") != std::string::npos && loadable) {
                sineClass = e.find("classId")->asString();
                CHECK(e.find("hasEditor")->asBool(), "scan: Sine declara editor");
            }
            if (nm.find("Latency") != std::string::npos && loadable) {
                latencyClass = e.find("classId")->asString();
                CHECK(e.find("latencySamples")->asInt() == 256, "scan: Latency declara 256");
            }
        }
    }
    CHECK(!sineClass.empty() && !latencyClass.empty(), "scan encuentra Sine y Latency VST3 cargables");

    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"VST3Lead"})");
    int64_t tid = trackIdOf(tr);
    auto cl = exec(d, "midi.create_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":3840}");
    int64_t cid = clipIdOf(cl);
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
             ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":960,\"velocity\":127}");

    auto set = exec(d, "instrument.set_vst3",
                    "{\"trackId\":" + std::to_string(tid) + ",\"path\":\"" + plug.string() +
                        "\",\"classId\":\"" + sineClass + "\"}");
    CHECK(set.ok, "instrument.set_vst3 ok: " + (set.ok ? std::string("") : set.error.message));

    auto gp = exec(d, "instrument.get_params", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(gp.ok && gp.result.find("valueSemantics") && gp.result.find("valueSemantics")->asString() == "normalized",
          "get_params VST3: semantica normalizada declarada");

    auto renderPeak = [&](Dispatcher& dd, const char* fname) {
        auto rr = exec(dd, "render.offline", "{\"outputPath\":\"" + (g_tmp / fname).string() + "\"}");
        return rr.ok ? rr.result.find("stats")->find("peak")->asDouble() : -1.0;
    };
    double pk08 = renderPeak(d, "vst3-08.wav");
    CHECK(pk08 > 0.3, "VST3 suena en el render del proyecto (peak>0.3)");

    auto sp0 = exec(d, "instrument.set_param",
                    "{\"trackId\":" + std::to_string(tid) + ",\"paramId\":0,\"value\":0}");
    CHECK(sp0.ok, "set_param gain 0 ok");
    double pk0 = renderPeak(d, "vst3-00.wav");
    CHECK(pk0 >= 0 && pk0 < 0.01, "gain 0 -> silencio por el instrumento VST3");

    exec(d, "instrument.set_param",
         "{\"trackId\":" + std::to_string(tid) + ",\"paramId\":0,\"value\":0.8}");
    auto badv = exec(d, "instrument.set_param",
                     "{\"trackId\":" + std::to_string(tid) + ",\"paramId\":0,\"value\":2}");
    CHECK(!badv.ok && badv.error.code == "VALIDATION_OUT_OF_RANGE", "valor normalizado >1 rechazado en VST3");

    // Automatizacion fxParam del instrumento: rampa 0->1 sobre nota sostenida.
    {
        auto tr2 = exec(d, "track.create", R"({"kind":"midi","name":"AutoFX"})");
        int64_t t2 = trackIdOf(tr2);
        exec(d, "instrument.set_vst3",
             "{\"trackId\":" + std::to_string(t2) + ",\"path\":\"" + plug.string() +
                 "\",\"classId\":\"" + sineClass + "\"}");
        exec(d, "mixer.set_mute", "{\"trackId\":" + std::to_string(tid) + ",\"mute\":true}");
        auto cl2 = exec(d, "midi.create_clip",
                        "{\"trackId\":" + std::to_string(t2) + ",\"lengthTicks\":1920}");
        exec(d, "midi.add_note",
             "{\"trackId\":" + std::to_string(t2) + ",\"clipId\":" + std::to_string(clipIdOf(cl2)) +
                 ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":1920,\"velocity\":127}");
        auto lane = exec(d, "automation.create",
                         "{\"trackId\":" + std::to_string(t2) +
                             ",\"target\":\"fxParam\",\"effectId\":0,\"paramId\":0}");
        CHECK(lane.ok, "lane fxParam del instrumento creada");
        int64_t laneId = lane.result.find("id")->asInt();
        exec(d, "automation.add_point",
             "{\"laneId\":" + std::to_string(laneId) + ",\"tick\":0,\"value\":0}");
        exec(d, "automation.add_point",
             "{\"laneId\":" + std::to_string(laneId) + ",\"tick\":1920,\"value\":1}");
        fs::path wp = g_tmp / "vst3-auto.wav";
        auto rr = exec(d, "render.offline",
                       "{\"outputPath\":\"" + wp.string() + "\",\"endTick\":1920}");
        daw::audio::WavData w;
        std::string err;
        bool okw = rr.ok && daw::audio::readWav(wp.string(), w, err);
        CHECK(okw, "render con automatizacion fxParam legible");
        if (okw) {
            auto winPeak = [&](int64_t a, int64_t b) {
                double pk = 0;
                for (int64_t f = a; f < b && f < w.frames(); ++f)
                    pk = std::max(pk, static_cast<double>(std::fabs(w.samples[static_cast<size_t>(f * w.channels)])));
                return pk;
            };
            double first = winPeak(0, 4800);
            double last = winPeak(43000, 47900);
            std::cout << "  [vst3] auto fxParam first=" << first << " last=" << last << "\n";
            CHECK(last > std::max(0.15, first * 3), "la rampa fxParam 0->1 se oye (crece >x3)");
        }
        exec(d, "mixer.set_mute", "{\"trackId\":" + std::to_string(t2) + ",\"mute\":true}");
        exec(d, "mixer.set_mute", "{\"trackId\":" + std::to_string(tid) + ",\"mute\":false}");
    }

    // Persistencia: clase + parametros sobreviven y el render se reproduce.
    fs::path pf = g_tmp / "vst3.daw.json";
    auto sv = exec(d, "project.save", "{\"path\":\"" + pf.string() + "\"}");
    CHECK(sv.ok, "guardar proyecto VST3");
    Dispatcher d2;
    d2.allowDir(g_tmp.string());
    d2.allowDir(exeDirPath().string());
    auto ld = exec(d2, "project.load", "{\"path\":\"" + pf.string() + "\"}");
    CHECK(ld.ok, "recargar proyecto VST3");
    double pkReload = renderPeak(d2, "vst3-reload.wav");
    CHECK(std::fabs(pkReload - pk08) < 1e-6, "render tras recarga identico (metadatos+params persistidos)");

    // Efecto VST3 con latencia en cadena + PDC.
    {
        Dispatcher d3;
        d3.allowDir(g_tmp.string());
        d3.allowDir(exeDirPath().string());
        auto mk = [&](const char* name, double pan) {
            auto t = exec(d3, "track.create", "{\"kind\":\"midi\",\"name\":\"" + std::string(name) + "\"}");
            int64_t id = trackIdOf(t);
            exec(d3, "mixer.set_pan", "{\"trackId\":" + std::to_string(id) + ",\"pan\":" + std::to_string(pan) + "}");
            auto c = exec(d3, "midi.create_clip",
                          "{\"trackId\":" + std::to_string(id) + ",\"lengthTicks\":1920}");
            exec(d3, "midi.add_note",
                 "{\"trackId\":" + std::to_string(id) + ",\"clipId\":" + std::to_string(clipIdOf(c)) +
                     ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":120,\"velocity\":127}");
            return id;
        };
        int64_t ta = mk("ConLatencyFX", -1);
        int64_t tb = mk("Plana", 1);
        auto addFx = exec(d3, "effects.add_plugin",
                          "{\"trackId\":" + std::to_string(ta) +
                              ",\"format\":\"vst3\",\"path\":\"" + plug.string() +
                              "\",\"classId\":\"" + latencyClass + "\"}");
        CHECK(addFx.ok, "effects.add_plugin VST3 ok: " + (addFx.ok ? std::string("") : addFx.error.message));
        auto pdc = exec(d3, "pdc.get", "{}");
        CHECK(pdc.ok && pdc.result.find("globalMaxLatencySamples")->asInt() == 256,
              "PDC ve la latencia VST3 (256) en la ruta");
        (void)tb;
        fs::path wp = g_tmp / "vst3-pdc.wav";
        auto rr = exec(d3, "render.offline", "{\"outputPath\":\"" + wp.string() + "\"}");
        daw::audio::WavData w;
        std::string err;
        bool okw = rr.ok && daw::audio::readWav(wp.string(), w, err);
        CHECK(okw, "render PDC VST3 legible");
        if (okw) {
            auto firstCross = [&](int ch) {
                double pk = 0;
                for (int64_t f = 0; f < std::min<int64_t>(w.frames(), 4800); ++f)
                    pk = std::max(pk, static_cast<double>(std::fabs(w.samples[static_cast<size_t>(f * w.channels + ch)])));
                for (int64_t f = 0; f < w.frames(); ++f)
                    if (std::fabs(w.samples[static_cast<size_t>(f * w.channels + ch)]) > 0.1 * pk)
                        return f;
                return static_cast<int64_t>(-1);
            };
            int64_t xl = firstCross(0), xr = firstCross(1);
            std::cout << "  [vst3] PDC xl=" << xl << " xr=" << xr << "\n";
            CHECK(std::llabs(xl - xr) <= 2, "PDC alinea el efecto VST3 latente con la pista plana");
        }
    }

    // CLAP como efecto en cadena (gain por parametro normalizado).
    if (fs::exists(clapPlug)) {
        Dispatcher d4;
        d4.allowDir(g_tmp.string());
        d4.allowDir(exeDirPath().string());
        // fuente: wav
        fs::path src = g_tmp / "clapfx-src.wav";
        {
            std::vector<float> samples(12000 * 2, 0.0f);
            for (int i = 0; i < 12000; ++i) {
                float s = static_cast<float>(0.8 * std::sin(2.0 * 3.141592653589793 * 440.0 * i / 48000.0));
                samples[static_cast<size_t>(i) * 2] = s;
                samples[static_cast<size_t>(i) * 2 + 1] = s;
            }
            std::string err;
            daw::audio::writeWav(src.string(), samples.data(), 12000, 2, 48000, daw::audio::BitDepth::Pcm16, err);
        }
        auto t = exec(d4, "track.create", R"({"kind":"audio","name":"ClapFX"})");
        int64_t tid4 = trackIdOf(t);
        exec(d4, "audio.create_clip",
             "{\"trackId\":" + std::to_string(tid4) + ",\"sourcePath\":\"" + src.string() + "\"}");
        auto add = exec(d4, "effects.add_plugin",
                        "{\"trackId\":" + std::to_string(tid4) +
                            ",\"format\":\"clap\",\"path\":\"" + clapPlug.string() + "\"}");
        CHECK(add.ok, "effects.add_plugin CLAP ok: " + (add.ok ? std::string("") : add.error.message));
        if (add.ok) {
            int64_t fxId = add.result.find("effectId")->asInt();
            auto rr1 = exec(d4, "render.offline", "{\"outputPath\":\"" + (g_tmp / "clapfx1.wav").string() + "\"}");
            CHECK(rr1.ok && rr1.result.find("stats")->find("peak")->asDouble() > 0.05,
                  "CLAP en cadena procesa (pasa señal)");
            auto up = exec(d4, "effects.update",
                           "{\"trackId\":" + std::to_string(tid4) + ",\"effectId\":" + std::to_string(fxId) +
                               ",\"params\":{\"0\":0}}");
            CHECK(up.ok, "effects.update plugin param 0 = 0");
            auto rr2 = exec(d4, "render.offline", "{\"outputPath\":\"" + (g_tmp / "clapfx2.wav").string() + "\"}");
            CHECK(rr2.ok && rr2.result.find("stats")->find("peak")->asDouble() < 0.01,
                  "param CLAP a 0 silencia la cadena");
        }
    }

    // Editor por comando sin motor vivo: error honesto, nunca exito fingido.
    auto ed = exec(d, "plugin.open_editor", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(!ed.ok && ed.error.code == "TRANSPORT_ERROR", "open_editor sin motor -> TRANSPORT_ERROR honesto");
}

static void testActivityEvents() {
    g_current = "bitacora/eventos";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    exec(d, "track.create", R"({"kind":"midi","name":"Bitacora"})", false, false, {}, "agente-test");
    exec(d, "track.get", R"({"trackId":9999})", false, false, {}, "agente-test"); // fallo a proposito

    auto lst = exec(d, "activity.list", R"({"actor":"agente-test"})");
    CHECK(lst.ok && lst.result.find("entries")->asArray().size() >= 2, "activity.list filtra por actor");
    bool sawCreate = false, sawFail = false;
    for (const auto& e : lst.result.find("entries")->asArray()) {
        if (e.find("command")->asString() == "track.create" && e.find("ok")->asBool()) sawCreate = true;
        if (!e.find("ok")->asBool() && e.find("errorCode") && e.find("errorCode")->asString() == "NOT_FOUND") sawFail = true;
    }
    CHECK(sawCreate && sawFail, "la bitacora registra exito y error con codigo");

    auto sum = exec(d, "activity.summary", "{}");
    CHECK(sum.ok && sum.result.find("byActor")->find("agente-test") != nullptr &&
              sum.result.find("failures")->asInt() >= 1,
          "activity.summary cuenta por actor y fallos");

    auto sub = exec(d, "events.subscribe", R"({"categories":["track"]})");
    CHECK(sub.ok, "events.subscribe ok");
    int64_t subId = sub.result.find("subscriptionId")->asInt();
    exec(d, "track.create", R"({"kind":"audio","name":"Evt"})");
    exec(d, "transport.set_tempo", R"({"bpm":99})");
    auto poll = exec(d, "events.poll", "{\"subscriptionId\":" + std::to_string(subId) + "}");
    CHECK(poll.ok, "events.poll ok");
    bool sawTrack = false, sawTransport = false;
    for (const auto& e : poll.result.find("events")->asArray()) {
        if (e.find("command")->asString() == "track.create") sawTrack = true;
        if (e.find("command")->asString().rfind("transport.", 0) == 0) sawTransport = true;
    }
    CHECK(sawTrack && !sawTransport, "la suscripcion filtra por categoria track");
    auto poll2 = exec(d, "events.poll", "{\"subscriptionId\":" + std::to_string(subId) + "}");
    CHECK(poll2.ok && poll2.result.find("events")->asArray().empty(), "segundo poll sin eventos nuevos");
    auto unsub = exec(d, "events.unsubscribe", "{\"subscriptionId\":" + std::to_string(subId) + "}");
    CHECK(unsub.ok, "events.unsubscribe ok");
    auto poll3 = exec(d, "events.poll", "{\"subscriptionId\":" + std::to_string(subId) + "}");
    CHECK(!poll3.ok && poll3.error.code == "NOT_FOUND", "poll tras unsubscribe -> NOT_FOUND");
}

static void testJobs() {
    g_current = "jobs";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"JobTrack"})");
    int64_t tid = trackIdOf(tr);
    auto cl = exec(d, "midi.create_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":1920}");
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(clipIdOf(cl)) +
             ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":960,\"velocity\":120}");

    auto pollJob = [&](int64_t jobId, int timeoutMs) {
        auto last = exec(d, "jobs.status", "{\"jobId\":" + std::to_string(jobId) + "}");
        for (int waited = 0; waited < timeoutMs; waited += 20) {
            if (!last.ok) break;
            std::string st = last.result.find("state")->asString();
            if (st == "done" || st == "failed" || st == "cancelled") break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            last = exec(d, "jobs.status", "{\"jobId\":" + std::to_string(jobId) + "}");
        }
        return last;
    };

    // Render WAV como job: progreso hasta done y archivo real.
    fs::path outWav = g_tmp / "job.wav";
    auto st1 = exec(d, "jobs.start",
                    "{\"kind\":\"render.wav\",\"params\":{\"outputPath\":\"" + outWav.string() + "\"}}");
    CHECK(st1.ok, "jobs.start render.wav ok");
    int64_t job1 = st1.result.find("jobId")->asInt();
    auto fin1 = pollJob(job1, 10000);
    CHECK(fin1.ok && fin1.result.find("state")->asString() == "done", "job render.wav termina done");
    CHECK(fs::exists(outWav), "el job escribio el WAV");
    bool peakOk = fin1.ok && fin1.result.find("result") && fin1.result.find("result")->find("stats") &&
                  fin1.result.find("result")->find("stats")->find("peak")->asDouble() > 0.05;
    CHECK(peakOk, "resultado del job con stats reales (peak>0)");

    // MP3 como job.
    fs::path outMp3 = g_tmp / "job.mp3";
    auto st2 = exec(d, "jobs.start",
                    "{\"kind\":\"render.mp3\",\"params\":{\"outputPath\":\"" + outMp3.string() +
                        "\",\"bitrateKbps\":128}}");
    CHECK(st2.ok, "jobs.start render.mp3 ok");
    auto fin2 = pollJob(st2.result.find("jobId")->asInt(), 15000);
    CHECK(fin2.ok && fin2.result.find("state")->asString() == "done", "job render.mp3 done");
    CHECK(fs::exists(outMp3) && fs::file_size(outMp3) > 4000, "mp3 del job con bytes reales");

    // Errores sincronos de validacion (no crea job).
    auto badKind = exec(d, "jobs.start", R"({"kind":"render.avi","params":{}})");
    CHECK(!badKind.ok && badKind.error.code == "VALIDATION_OUT_OF_RANGE", "kind invalido rechazado sin job");
    auto badBitrate = exec(d, "jobs.start",
                           "{\"kind\":\"render.mp3\",\"params\":{\"outputPath\":\"" +
                               (g_tmp / "x.mp3").string() + "\",\"bitrateKbps\":999}}");
    CHECK(!badBitrate.ok && badBitrate.error.code == "VALIDATION_OUT_OF_RANGE", "bitrate invalido rechazado sin job");

    // Analisis como job.
    auto st3 = exec(d, "jobs.start",
                    "{\"kind\":\"analysis.wav\",\"params\":{\"path\":\"" + outWav.string() + "\"}}");
    CHECK(st3.ok, "jobs.start analysis.wav ok");
    auto fin3 = pollJob(st3.result.find("jobId")->asInt(), 10000);
    bool lufsOk = fin3.ok && fin3.result.find("state")->asString() == "done" &&
                  fin3.result.find("result")->find("integratedLufs") != nullptr &&
                  std::isfinite(fin3.result.find("result")->find("integratedLufs")->asDouble());
    CHECK(lufsOk, "job de analisis devuelve LUFS integrado finito");

    // Cancelacion: render largo con polifonia densa cancelado en curso.
    {
        Dispatcher dc;
        dc.allowDir(g_tmp.string());
        auto t2 = exec(dc, "track.create", R"({"kind":"midi","name":"Largo"})");
        int64_t tid2 = trackIdOf(t2);
        auto c2 = exec(dc, "midi.create_clip",
                       "{\"trackId\":" + std::to_string(tid2) + ",\"lengthTicks\":384000}");
        int64_t cid2 = clipIdOf(c2);
        // Setup directo del modelo (1600 notas solapadas = ~40 voces siempre):
        // crearlas por API tardaria mas que el propio render.
        Track* trk = dc.project().findTrack(tid2);
        MidiClip* clip = dc.project().findMidiClip(*trk, cid2);
        for (int i = 0; i < 1600; ++i) {
            MidiNote n;
            n.id = 100000 + i;
            n.pitch = 69;
            n.startTick = static_cast<int64_t>(i) * 240;
            n.lengthTicks = 9600;
            n.velocity = 120;
            clip->notes.push_back(n);
        }
        dc.project().nextId = 200000;
        fs::path longOut = g_tmp / "long.wav";
        auto sj = exec(dc, "jobs.start",
                       "{\"kind\":\"render.wav\",\"params\":{\"outputPath\":\"" + longOut.string() + "\"}}");
        CHECK(sj.ok, "job largo iniciado");
        int64_t jobLong = sj.result.find("jobId")->asInt();
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        auto canc = exec(dc, "jobs.cancel", "{\"jobId\":" + std::to_string(jobLong) + "}");
        CHECK(canc.ok, "jobs.cancel aceptado");
        std::string finState = "?";
        for (int waited = 0; waited < 10000; waited += 50) {
            auto s = exec(dc, "jobs.status", "{\"jobId\":" + std::to_string(jobLong) + "}");
            if (s.ok) {
                std::string st = s.result.find("state")->asString();
                if (st == "cancelled" || st == "done" || st == "failed") { finState = st; break; }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        std::cout << "  [jobs] cancelacion estado final=" << finState << "\n";
        CHECK(finState == "cancelled", "el job largo termina cancelled tras jobs.cancel");
        CHECK(!fs::exists(longOut), "el render cancelado no deja archivo parcial publicado");
    }

    auto lst = exec(d, "jobs.list", "{}");
    CHECK(lst.ok && lst.result.asArray().size() >= 3, "jobs.list enumera las tareas de la sesion");

    // La bitacora registra los jobs terminados.
    auto act = exec(d, "activity.list", R"({"actor":"local","limit":1000})");
    bool sawJob = false;
    if (act.ok) {
        for (const auto& e : act.result.find("entries")->asArray())
            if (e.find("category")->asString() == "jobs") sawJob = true;
    }
    CHECK(sawJob, "la bitacora contiene entradas de jobs");
}

static void testExtensionsAndScripting() {
    g_current = "extensiones/scripting";
    fs::path exeDir = exeDirPath();
    std::vector<fs::path> sdkCands = {exeDir / "sdk", exeDir / ".." / "sdk", fs::current_path() / "sdk"};
    fs::path sdkDir;
    for (auto& c : sdkCands) if (fs::exists(c / "python" / "runner.py")) { sdkDir = fs::absolute(c); break; }
    if (sdkDir.empty()) {
        std::cerr << "SKIP [ext] sdk/python no localizado\n";
        return;
    }
    Dispatcher d;
    d.allowDir(g_tmp.string());
    d.allowDir(sdkDir.string());
    d.allowDir(sdkDir.parent_path().string()); // ejemplos/extensiones + rutas del SDK (sin cwd implicito)
    d.allowDir(exeDir.string());

    fs::path midiTools = sdkDir.parent_path() / "examples" / "extensions" / "midi_tools";
    auto ld = exec(d, "extensions.load", "{\"path\":\"" + midiTools.string() + "\"}");
    CHECK(ld.ok, "extensions.load midi_tools ok: " + (ld.ok ? std::string("") : ld.error.message));
    auto lst = exec(d, "extensions.list", "{}");
    CHECK(lst.ok && lst.result.asArray().size() == 1, "extensions.list muestra la registrada");

    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"ExtTrack"})");
    int64_t tid = trackIdOf(tr);
    auto cl = exec(d, "midi.create_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":1920}");
    int64_t cid = clipIdOf(cl);
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
             ",\"pitch\":60,\"startTick\":100,\"lengthTicks\":200,\"velocity\":100}");
    auto call1 = exec(d, "extensions.call",
                      "{\"extensionId\":\"dawai.example.midi_tools\",\"action\":\"quantize\",\"params\":{\"trackId\":" +
                          std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + ",\"gridTicks\":480}}");
    CHECK(call1.ok, "extensions.call quantize ok: " + (call1.ok ? std::string("") : call1.error.message));
    auto gc = exec(d, "midi.get_clip",
                   "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + "}");
    CHECK(gc.ok && gc.result.find("notes")->asArray()[0].find("startTick")->asInt() == 0,
          "la extension cuantizo la nota via dispatcher");

    // Aislamiento: la extension no tiene permiso delete en su manifiesto.
    auto call2 = exec(d, "extensions.call",
                      "{\"extensionId\":\"dawai.example.midi_tools\",\"action\":\"delete_track\",\"params\":{\"trackId\":" +
                          std::to_string(tid) + "}}");
    CHECK(call2.ok && call2.result.find("denied") && call2.result.find("denied")->asBool(),
          "la extension sin permiso delete es denegada por el dispatcher");
    auto still = exec(d, "track.get", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(still.ok, "la pista sigue existiendo tras el intento denegado");

    // Manifiesto con apiVersion incompatible.
    fs::path badDir = g_tmp / "badext";
    fs::create_directories(badDir);
    {
        std::ofstream o(badDir / "extension.json");
        o << R"({"id":"bad.ext","name":"Bad","version":"1","apiVersion":99,"entry":"x.py","permissions":[]})";
    }
    { std::ofstream o(badDir / "x.py"); o << "def handle(a,p,d):\n    return {}\n"; }
    auto bad = exec(d, "extensions.load", "{\"path\":\"" + (badDir / "extension.json").string() + "\"}");
    CHECK(!bad.ok && bad.error.code == "UNSUPPORTED", "apiVersion 99 rechazada al cargar");

    // Extension composer: produce pistas por API.
    fs::path composerDir = sdkDir.parent_path() / "examples" / "extensions" / "composer";
    auto ld2 = exec(d, "extensions.load", "{\"path\":\"" + composerDir.string() + "\"}");
    CHECK(ld2.ok, "extensions.load composer ok");
    auto call3 = exec(d, "extensions.call",
                      "{\"extensionId\":\"dawai.example.composer\",\"action\":\"create_progression\",\"params\":{}}");
    CHECK(call3.ok && call3.result.find("bassTrackId") != nullptr,
          "composer crea la progresion via dispatcher: " + (call3.ok ? std::string("") : call3.error.message));

    auto unkn = exec(d, "extensions.call", R"({"extensionId":"no.existe","action":"x"})");
    CHECK(!unkn.ok && unkn.error.code == "NOT_FOUND", "call a extension desconocida -> NOT_FOUND");
    auto unl = exec(d, "extensions.unload", R"({"extensionId":"dawai.example.midi_tools"})");
    CHECK(unl.ok, "extensions.unload ok");

    // Scripting embebido: runner.py ejecuta un script contra daw serve.
    fs::path scriptPath = g_tmp / "script_test.py";
    fs::path marker = g_tmp / "script_marker.json";
    {
        std::ofstream o(scriptPath);
        o << "import json, sys\n"
          << "tr = daw.call('track.create', {'kind': 'midi', 'name': 'ScriptTrack'})\n"
          << "open(sys.argv[1], 'w').write(json.dumps({'trackId': tr['id']}))\n";
    }
    std::string cmd = "python \"" + (sdkDir / "python" / "runner.py").string() + "\" \"" + scriptPath.string() +
                      "\" --exe \"" + (exeDir / "daw.exe").string() +
                      "\" --allow read,edit,file,export --allow-dir \"" + g_tmp.string() + "\" -- \"" + marker.string() + "\"";
    int rc = std::system(cmd.c_str());
    CHECK(rc == 0, "runner.py ejecuta el script (exit 0)");
    CHECK(fs::exists(marker), "el script escribio su marcador");
    if (fs::exists(marker)) {
        std::ifstream in(marker);
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(content.find("\"trackId\"") != std::string::npos, "el script creo una pista via daw.call");
    }
}

static void testMcpAcceptance() {
    // Aceptacion Fase 4: agente externo NO privilegiado (sin delete) produce
    // una cancion completa exclusivamente por MCP.
    g_current = "aceptacion-mcp";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    daw::ai::McpServer server(d, {"read", "edit", "export", "file"});
    auto rpc = [&](int id, const std::string& method, const std::string& paramsJsonIn) {
        std::string paramsJson = paramsJsonIn;
        for (char& c : paramsJson) if (c == '\\') c = '/';
        auto parsed = json::parse("{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) +
                                  ",\"method\":\"" + method + "\",\"params\":" + paramsJson + "}");
        if (!parsed.value) return json::Value::null();
        auto resp = server.handleMessage(*parsed.value);
        return resp ? *resp : json::Value::null();
    };
    auto tool = [&](int id, const std::string& name, const std::string& argsJson) {
        return rpc(id, "tools/call",
                   "{\"name\":\"" + name + "\",\"arguments\":" + argsJson + "}");
    };
    auto toolResult = [&](const json::Value& r) -> const json::Value* {
        if (!r.isObject() || !r.has("result")) return nullptr;
        const json::Value* res = r.find("result");
        if (res->find("isError") && res->find("isError")->asBool()) return nullptr;
        return res->find("structuredContent");
    };

    auto init = rpc(1, "initialize", R"({"protocolVersion":"2025-03-26","capabilities":{},"clientInfo":{"name":"aceptacion","version":"1"}})");
    CHECK(init.find("result") != nullptr, "MCP initialize ok");
    rpc(2, "notifications/initialized", "{}");

    auto tr = tool(3, "track.create", R"({"kind":"midi","name":"TemaMCP"})");
    const json::Value* trRes = toolResult(tr);
    CHECK(trRes != nullptr, "MCP track.create ok (sin permiso delete)");
    int64_t tid = trRes ? trRes->find("id")->asInt() : 0;
    auto cl = tool(4, "midi.create_clip", "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":3840}");
    const json::Value* clRes = toolResult(cl);
    int64_t cid = clRes ? clRes->find("id")->asInt() : 0;
    CHECK(cid > 0, "MCP clip creado");
    for (int i = 0; i < 3; ++i) {
        auto n = tool(10 + i, "midi.add_note",
                      "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                          ",\"pitch\":69,\"startTick\":" + std::to_string(i * 480) +
                          ",\"lengthTicks\":240,\"velocity\":120}");
        CHECK(toolResult(n) != nullptr, "MCP add_note ok");
    }
    auto synth = tool(20, "instrument.set_synth",
                      "{\"trackId\":" + std::to_string(tid) + ",\"preset\":\"saw\"}");
    CHECK(toolResult(synth) != nullptr, "MCP set_synth ok");
    auto eq = tool(21, "effects.add", "{\"trackId\":" + std::to_string(tid) + ",\"kind\":\"eq\"}");
    const json::Value* eqRes = toolResult(eq);
    CHECK(eqRes != nullptr, "MCP effects.add eq ok");
    if (eqRes) {
        auto up = tool(22, "effects.update",
                       "{\"trackId\":" + std::to_string(tid) + ",\"effectId\":" +
                           std::to_string(eqRes->find("id")->asInt()) + ",\"params\":{\"g1\":4}}");
        CHECK(toolResult(up) != nullptr, "MCP effects.update ok");
    }
    auto lane = tool(23, "automation.create",
                     "{\"trackId\":" + std::to_string(tid) + ",\"target\":\"gainDb\"}");
    const json::Value* laneRes = toolResult(lane);
    CHECK(laneRes != nullptr, "MCP automation.create ok");
    if (laneRes) {
        tool(24, "automation.add_point",
             "{\"laneId\":" + std::to_string(laneRes->find("id")->asInt()) + ",\"tick\":0,\"value\":-6}");
        tool(25, "automation.add_point",
             "{\"laneId\":" + std::to_string(laneRes->find("id")->asInt()) + ",\"tick\":1920,\"value\":0}");
    }
    auto mix = tool(26, "mixer.set_gain_db",
                    "{\"trackId\":" + std::to_string(tid) + ",\"gainDb\":-3}");
    CHECK(toolResult(mix) != nullptr, "MCP mixer ok");
    fs::path wavPath = g_tmp / "mcp-aceptacion.wav";
    auto rend = tool(27, "render.offline", "{\"outputPath\":\"" + wavPath.string() + "\"}");
    const json::Value* rendRes = toolResult(rend);
    CHECK(rendRes != nullptr && rendRes->find("stats")->find("peak")->asDouble() > 0.05,
          "MCP render.offline produce señal real");
    CHECK(fs::exists(wavPath), "el WAV del agente MCP existe");
    auto sum = tool(28, "analysis.project_summary", "{}");
    const json::Value* sumRes = toolResult(sum);
    CHECK(sumRes && sumRes->find("noteCount")->asInt() == 3, "resumen final: 3 notas");
    // Sin permiso delete: track.delete debe fallar como error de herramienta.
    auto del = tool(29, "track.delete", "{\"trackId\":" + std::to_string(tid) + "}");
    const json::Value* delRes = del.find("result");
    CHECK(delRes && delRes->find("isError") && delRes->find("isError")->asBool(),
          "agente sin delete: track.delete denegado via MCP");
    // Bitacora con actor efectivo determinado por el servidor MCP.
    auto act = exec(d, "activity.list", R"({"actor":"mcp","limit":1000})");
    CHECK(act.ok && act.result.find("entries")->asArray().size() >= 8,
          "bitacora registra la actividad del agente MCP");
}

static void testPluginStateCommands() {
    g_current = "plugin-estado";
    fs::path plug = exeDirPath() / "daw-test-vst.vst3";
    if (!fs::exists(plug)) {
        std::cerr << "SKIP [plugin-estado] fixture no encontrado\n";
        return;
    }
    Dispatcher d;
    d.allowDir(g_tmp.string());
    d.allowDir(exeDirPath().string());
    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Estado"})");
    int64_t tid = trackIdOf(tr);
    auto set = exec(d, "instrument.set_vst3",
                    "{\"trackId\":" + std::to_string(tid) + ",\"path\":\"" + plug.string() + "\"}");
    CHECK(set.ok, "set_vst3 para estado ok");
    auto gs0 = exec(d, "plugin.get_state", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(gs0.ok && gs0.result.find("hasState") && !gs0.result.find("hasState")->asBool(),
          "sin estado guardado inicialmente");

    // Generar un estado real con una instancia directa (gain 0.3 aplicado).
    std::string stateB64;
    {
        daw::plugins::Vst3PluginInstance inst;
        daw::plugins::PluginInfo info;
        std::string err;
        bool ok = inst.load(plug.string(), "", 48000, 512, {{0, 0.3}}, "", info, err);
        CHECK(ok, "instancia directa para generar estado");
        std::vector<float> tmp(256 * 2, 0.0f);
        inst.processStereo(tmp.data(), 256, {}, {}, 0.0, err);
        CHECK(inst.getStateBase64(stateB64, err) && !stateB64.empty(), "getStateBase64 directo ok");
    }
    auto ls = exec(d, "plugin.load_state",
                   "{\"trackId\":" + std::to_string(tid) + ",\"stateBase64\":\"" + stateB64 + "\"}");
    CHECK(ls.ok, "plugin.load_state ok");
    auto gs1 = exec(d, "plugin.get_state", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(gs1.ok && gs1.result.find("stateBase64")->asString() == stateB64,
          "plugin.get_state devuelve el estado cargado");

    // Persistencia del estado en el proyecto.
    fs::path pf = g_tmp / "estado.daw.json";
    auto sv = exec(d, "project.save", "{\"path\":\"" + pf.string() + "\"}");
    CHECK(sv.ok, "guardar con estado de plugin");
    Dispatcher d2;
    d2.allowDir(g_tmp.string());
    d2.allowDir(exeDirPath().string());
    auto ld = exec(d2, "project.load", "{\"path\":\"" + pf.string() + "\"}");
    CHECK(ld.ok, "recargar con estado");
    auto gs2 = exec(d2, "plugin.get_state", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(gs2.ok && gs2.result.find("stateBase64")->asString() == stateB64,
          "el estado sobrevive al guardado/recarga");

    // save_state sin motor vivo: error honesto.
    auto ss = exec(d, "plugin.save_state", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(!ss.ok && ss.error.code == "TRANSPORT_ERROR", "save_state sin motor vivo -> TRANSPORT_ERROR");

    // Presets: el fixture no expone parametros discretos -> lista vacia valida.
    auto pr = exec(d, "plugin.presets", "{\"trackId\":" + std::to_string(tid) + "}");
    CHECK(pr.ok && pr.result.find("presets") && pr.result.find("presets")->asArray().empty(),
          "plugin.presets responde (vacia en este fixture, sin inventar)");
}

static void testComposition() {
    g_current = "composition";
    auto freshClip = [&](Dispatcher& d, int64_t len) {
        auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Comp"})");
        int64_t tid = trackIdOf(tr);
        auto cl = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(tid) +
                                                ",\"lengthTicks\":" + std::to_string(len) + "}");
        return std::pair<int64_t, int64_t>{tid, clipIdOf(cl)};
    };
    auto getNotes = [&](Dispatcher& d, int64_t tid, int64_t cid) {
        auto gc = exec(d, "midi.get_clip",
                       "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + "}");
        return gc.result.find("notes")->asArray();
    };

    // Acordes: progresion C Am F G
    {
        Dispatcher d;
        d.allowDir(g_tmp.string());
        auto [tid, cid] = freshClip(d, 7680);
        auto gen = exec(d, "midi.generate_chords",
                        "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                            ",\"progression\":[\"C\",\"Am\",\"F\",\"G\"],\"ticksPerChord\":960,\"rootPitch\":48}");
        CHECK(gen.ok && gen.result.find("added")->asInt() == 12, "generate_chords crea 12 notas");
        auto notes = getNotes(d, tid, cid);
        CHECK(notes.size() == 12 && notes[0].find("pitch")->asInt() == 48 &&
                  notes[1].find("pitch")->asInt() == 52 && notes[2].find("pitch")->asInt() == 55 &&
                  notes[3].find("startTick")->asInt() == 960,
              "primer acorde C (48,52,55) en 0");
    }
    // Melodia: determinista con la misma semilla y dentro de la escala
    {
        auto runMelody = [&]() {
            Dispatcher d;
            d.allowDir(g_tmp.string());
            auto [tid, cid] = freshClip(d, 7680);
            exec(d, "midi.generate_melody",
                 "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                     ",\"key\":\"C\",\"scale\":\"major\",\"seed\":42,\"bars\":2,\"stepTicks\":480,\"densityPercent\":100}");
            auto notes = getNotes(d, tid, cid);
            std::vector<std::pair<int64_t, int64_t>> seq;
            for (const auto& n : notes) seq.push_back({n.find("startTick")->asInt(), n.find("pitch")->asInt()});
            return seq;
        };
        auto s1 = runMelody();
        auto s2 = runMelody();
        CHECK(!s1.empty() && s1 == s2, "melodia determinista con semilla fija");
        bool inScale = true;
        for (const auto& pr : s1) {
            int pc = static_cast<int>(((pr.second % 12) + 12) % 12);
            if (!(pc == 0 || pc == 2 || pc == 4 || pc == 5 || pc == 7 || pc == 9 || pc == 11)) inScale = false;
        }
        CHECK(inScale, "melodia dentro de C mayor");
    }
    // Bajo y bateria
    {
        Dispatcher d;
        d.allowDir(g_tmp.string());
        auto [tid, cid] = freshClip(d, 3840);
        auto gb = exec(d, "midi.generate_bass",
                       "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                           ",\"rootPitch\":41,\"pattern\":\"octave\",\"bars\":1}");
        CHECK(gb.ok, "generate_bass ok");
        auto notes = getNotes(d, tid, cid);
        CHECK(notes.size() >= 2 && notes[0].find("pitch")->asInt() == 41 &&
                  notes[1].find("pitch")->asInt() == 53,
              "bajo octave: 41 -> 53");
        auto [tid2, cid2] = freshClip(d, 3840);
        auto gd = exec(d, "midi.generate_drums",
                       "{\"trackId\":" + std::to_string(tid2) + ",\"clipId\":" + std::to_string(cid2) +
                           ",\"pattern\":\"basic\",\"bars\":1}");
        CHECK(gd.ok, "generate_drums ok");
        bool kick0 = false, snare960 = false;
        for (const auto& n : getNotes(d, tid2, cid2)) {
            if (n.find("pitch")->asInt() == 36 && n.find("startTick")->asInt() == 0) kick0 = true;
            if (n.find("pitch")->asInt() == 38 && n.find("startTick")->asInt() == 960) snare960 = true;
        }
        CHECK(kick0 && snare960, "bateria basic: bombo en 0, caja en 960");
    }
    // Arpegio explicito
    {
        Dispatcher d;
        d.allowDir(g_tmp.string());
        auto [tid, cid] = freshClip(d, 3840);
        auto ga = exec(d, "midi.arpeggiate",
                       "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                           ",\"pitches\":[60,64,67],\"gridTicks\":240,\"bars\":1,\"pattern\":\"up\"}");
        CHECK(ga.ok, "arpeggiate ok");
        auto notes = getNotes(d, tid, cid);
        CHECK(notes.size() >= 3 && notes[0].find("pitch")->asInt() == 60 &&
                  notes[1].find("pitch")->asInt() == 64 && notes[1].find("startTick")->asInt() == 240 &&
                  notes[2].find("pitch")->asInt() == 67,
              "arpegio up: 60@0 64@240 67@480");
    }
    // Humanizar: desplazamientos acotados
    {
        Dispatcher d;
        d.allowDir(g_tmp.string());
        auto [tid, cid] = freshClip(d, 3840);
        for (int i = 0; i < 4; ++i)
            exec(d, "midi.add_note",
                 "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                     ",\"pitch\":60,\"startTick\":" + std::to_string(i * 480) +
                     ",\"lengthTicks\":240,\"velocity\":100}");
        auto hu = exec(d, "midi.humanize",
                       "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                           ",\"timingTicks\":100,\"velocityAmount\":15,\"seed\":7}");
        CHECK(hu.ok, "humanize ok");
        bool bounded = true;
        auto notes = getNotes(d, tid, cid);
        for (size_t i = 0; i < notes.size(); ++i) {
            int64_t orig = static_cast<int64_t>(i) * 480;
            int64_t st = notes[i].find("startTick")->asInt();
            int vel = static_cast<int>(notes[i].find("velocity")->asInt());
            if (st < std::max<int64_t>(0, orig - 100) || st > orig + 100 || vel < 85 || vel > 115) bounded = false;
        }
        CHECK(bounded, "humanize acotado (+/-100 ticks, +/-15 vel)");
    }
    // Detectar tonalidad y acordes
    {
        Dispatcher d;
        d.allowDir(g_tmp.string());
        auto [tid, cid] = freshClip(d, 7680);
        const int scaleNotes[7] = {60, 62, 64, 65, 67, 69, 71};
        for (int i = 0; i < 7; ++i)
            exec(d, "midi.add_note",
                 "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                     ",\"pitch\":" + std::to_string(scaleNotes[i]) + ",\"startTick\":" +
                     std::to_string(i * 960) + ",\"lengthTicks\":900,\"velocity\":100}");
        auto dk = exec(d, "midi.detect_key",
                       "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + "}");
        CHECK(dk.ok && dk.result.find("key")->asString() == "C" && dk.result.find("scale")->asString() == "major",
              "detect_key: C mayor");
        auto [tid2, cid2] = freshClip(d, 3840);
        for (int pp : {48, 52, 55})
            exec(d, "midi.add_note",
                 "{\"trackId\":" + std::to_string(tid2) + ",\"clipId\":" + std::to_string(cid2) +
                     ",\"pitch\":" + std::to_string(pp) +
                     ",\"startTick\":0,\"lengthTicks\":960,\"velocity\":100}");
        auto dc = exec(d, "midi.detect_chords",
                       "{\"trackId\":" + std::to_string(tid2) + ",\"clipId\":" + std::to_string(cid2) + "}");
        CHECK(dc.ok && !dc.result.asArray().empty() && dc.result.asArray()[0].find("chord")->asString() == "C",
              "detect_chords: C");
    }
}

static void testNativeEffects() {
    g_current = "native-effects";
    auto hfEnergy = [](const daw::audio::WavData& w) {
        if (w.samples.size() < 2 || w.channels <= 0) return 0.0;
        double acc = 0.0;
        size_t n = 0;
        for (size_t i = static_cast<size_t>(w.channels); i < w.samples.size(); i += static_cast<size_t>(w.channels)) {
            acc += std::fabs(static_cast<double>(w.samples[i]) - static_cast<double>(w.samples[i - w.channels]));
            ++n;
        }
        return n ? acc / static_cast<double>(n) : 0.0;
    };
    // Proyecto de una pista con una nota larga; devuelve stats de render.
    auto buildAndRender = [&](const std::string& tag, const std::string& fxKind, const std::string& fxParams,
                              int velocity, int pitch, int64_t noteLen, double trackGainDb,
                              double& peak, double& rms) -> bool {
        Dispatcher d;
        d.allowDir(g_tmp.string());
        auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Fx"})");
        int64_t tid = trackIdOf(tr);
        if (trackGainDb != 0.0)
            exec(d, "mixer.set_gain_db",
                 "{\"trackId\":" + std::to_string(tid) + ",\"gainDb\":" + std::to_string(trackGainDb) + "}");
        auto cl = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":3840}");
        int64_t cid = clipIdOf(cl);
        exec(d, "midi.add_note",
             "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                 ",\"pitch\":" + std::to_string(pitch) + ",\"startTick\":0,\"lengthTicks\":" +
                 std::to_string(noteLen) + ",\"velocity\":" + std::to_string(velocity) + "}");
        if (!fxKind.empty()) {
            auto ea = exec(d, "effects.add",
                           "{\"trackId\":" + std::to_string(tid) + ",\"kind\":\"" + fxKind + "\"}");
            if (!ea.ok) { std::fprintf(stderr, "[fx] add %s fallo\n", fxKind.c_str()); return false; }
            int64_t eid = ea.result.find("id")->asInt();
            if (!fxParams.empty()) {
                auto eu = exec(d, "effects.update",
                               "{\"trackId\":" + std::to_string(tid) + ",\"effectId\":" + std::to_string(eid) +
                                   ",\"params\":" + fxParams + "}");
                if (!eu.ok) { std::fprintf(stderr, "[fx] update %s fallo\n", fxKind.c_str()); return false; }
            }
        }
        fs::path out = g_tmp / (tag + ".wav");
        auto rr = exec(d, "render.offline", "{\"outputPath\":\"" + out.string() + "\"}");
        if (!rr.ok) return false;
        peak = rr.result.find("stats")->find("peak")->asDouble();
        rms = rr.result.find("stats")->find("rms")->asDouble();
        return true;
    };

    double peak = 0, rms = 0, peakB = 0, rmsB = 0;
    // Limiter: techo -12 dB sobre la senal de la cadena (antes del fader)
    CHECK(buildAndRender("lim_bypass", "", "", 127, 69, 3840, 0.0, peakB, rmsB), "bypass para limiter");
    CHECK(buildAndRender("limiter", "limiter", R"({"thresholdDb":-18,"ceilingDb":-12,"releaseMs":50,"makeupDb":0})",
                         127, 69, 3840, 0.0, peak, rms),
          "limiter renderiza");
    CHECK(peakB > 0.3 && peak < peakB * 0.65 && peak > 0.03, "limiter limita al techo -12 dB");

    // Gate: nota baja por debajo del umbral -> silencio
    CHECK(buildAndRender("gate_bypass", "", "", 30, 69, 1920, 0.0, peakB, rmsB), "bypass para gate");
    CHECK(buildAndRender("gate", "gate", R"({"thresholdDb":-10,"rangeDb":60})", 30, 69, 1920, 0.0, peak, rms),
          "gate renderiza");
    CHECK(peakB > 0.08 && peak < 0.02, "gate cierra con senal baja");

    // Chorus: RMS distinto del bypass (modulacion real)
    CHECK(buildAndRender("chorus_bypass", "", "", 110, 69, 3840, 0.0, peakB, rmsB), "bypass para chorus");
    CHECK(buildAndRender("chorus", "chorus", R"({"rateHz":2,"depthMs":10,"mix":1,"feedback":0.3})",
                         110, 69, 3840, 0.0, peak, rms),
          "chorus renderiza");
    CHECK(std::fabs(rms - rmsB) > rmsB * 0.02, "chorus modula la senal (RMS distinto)");

    // Reverb: nota corta + cola en la segunda mitad
    {
        Dispatcher d;
        d.allowDir(g_tmp.string());
        auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Verb"})");
        int64_t tid = trackIdOf(tr);
        auto cl = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":3840}");
        int64_t cid = clipIdOf(cl);
        exec(d, "midi.add_note",
             "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                 ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":120,\"velocity\":120}");
        auto ea = exec(d, "effects.add", "{\"trackId\":" + std::to_string(tid) + ",\"kind\":\"reverb\"}");
        int64_t eid = ea.result.find("id")->asInt();
        exec(d, "effects.update",
             "{\"trackId\":" + std::to_string(tid) + ",\"effectId\":" + std::to_string(eid) +
                 ",\"params\":{\"size\":0.8,\"wet\":0.8,\"damping\":0.3}}");
        fs::path out = g_tmp / "reverb.wav";
        auto rr = exec(d, "render.offline", "{\"outputPath\":\"" + out.string() + "\"}");
        daw::audio::WavData w;
        std::string werr;
        CHECK(rr.ok && daw::audio::readWav(out.string(), w, werr), "reverb render legible");
        size_t winStart = static_cast<size_t>(w.sampleRate * w.channels * 0.25);
        size_t winEnd = std::min(w.samples.size(), static_cast<size_t>(w.sampleRate * w.channels * 0.9));
        double e2 = 0;
        for (size_t i = winStart; i < winEnd; ++i) e2 += static_cast<double>(w.samples[i]) * w.samples[i];
        double rmsTail = std::sqrt(e2 / std::max<size_t>(1, winEnd - winStart));
        CHECK(rmsTail > 0.002, "reverb deja cola audible tras la nota corta");
    }

    // Saturacion/distorsion: factor de cresta (RMS/pico) muy superior al seno limpio
    {
        double pClean = 0, rClean = 0, pSat = 0, rSat = 0, pDist = 0, rDist = 0;
        CHECK(buildAndRender("sat_clean", "", "", 110, 69, 3840, 0.0, pClean, rClean), "bypass saturacion");
        CHECK(buildAndRender("sat_drive", "saturation", R"({"driveDb":24,"mode":1,"mix":1})", 110, 69, 3840, 0.0, pSat, rSat),
              "saturacion renderiza");
        double crestClean = pClean > 0 ? rClean / pClean : 0;
        double crestSat = pSat > 0 ? rSat / pSat : 0;
        CHECK(crestSat > crestClean + 0.18, "saturacion aplana la cresta (armonicos reales)");
        CHECK(buildAndRender("dist_drive", "distortion", R"({"driveDb":30,"mix":1})", 110, 69, 3840, 0.0, pDist, rDist),
              "distortion renderiza");
        double crestDist = pDist > 0 ? rDist / pDist : 0;
        CHECK(crestDist > crestClean + 0.12, "distortion aplana la cresta");
    }

    // Clipper: techo -12 dB (la ganancia de pista va tras la cadena)
    CHECK(buildAndRender("clip_bypass", "", "", 127, 69, 3840, 0.0, peakB, rmsB), "bypass para clipper");
    CHECK(buildAndRender("clipper", "clipper", R"({"thresholdDb":-18,"ceilingDb":-12,"kneeDb":6})",
                         127, 69, 3840, 0.0, peak, rms),
          "clipper renderiza");
    CHECK(peak < peakB * 0.7 && peak > 0.03, "clipper respeta el techo");

    // Multibanda: fundamental baja atenuada por gainLowDb
    CHECK(buildAndRender("mb_bypass", "", "", 127, 36, 3840, 0.0, peakB, rmsB), "bypass multibanda");
    CHECK(buildAndRender("multiband", "multiband-compressor",
                         R"({"freq1Hz":200,"freq2Hz":4000,"thresholdDb":-60,"gainLowDb":-24})",
                         127, 36, 3840, 0.0, peak, rms),
          "multibanda renderiza");
    CHECK(peak < peakB * 0.5, "multibanda atenua la banda baja");

    // Presencia del resto de efectos (renderizan senal real)
    const char* kinds[] = {"flanger", "phaser", "stereo-imager", "transient-shaper", "dynamic-eq", "de-esser", "tape"};
    for (const char* k : kinds) {
        double p2 = 0, r2v = 0;
        bool okFx = buildAndRender(std::string("fx_") + k, k, "{}", 110, 69, 3840, 0.0, p2, r2v);
        CHECK(okFx && p2 > 0.02, std::string("efecto presente y audible: ") + k);
    }

    // Sidechain: el kick reduce el pad solo cuando hay referencia (Goertzel @261.6 Hz por ventanas)
    {
        auto goertzelAmp = [](const daw::audio::WavData& w, double freqHz, double t0, double t1) {
            size_t i0 = static_cast<size_t>(w.sampleRate * w.channels * t0);
            size_t i1 = std::min(w.samples.size(), static_cast<size_t>(w.sampleRate * w.channels * t1));
            if (i1 <= i0 || w.sampleRate <= 0) return 0.0;
            double re = 0, im = 0;
            double coeff = 2.0 * 3.141592653589793 * freqHz / w.sampleRate;
            size_t n = 0;
            for (size_t i = i0; i < i1; i += static_cast<size_t>(std::max(1, w.channels))) {
                double ph = coeff * static_cast<double>(n++);
                re += static_cast<double>(w.samples[i]) * std::cos(ph);
                im -= static_cast<double>(w.samples[i]) * std::sin(ph);
            }
            return n ? 2.0 * std::sqrt(re * re + im * im) / static_cast<double>(n) : 0.0;
        };
        auto runSidechain = [&](bool withSidechain) {
            Dispatcher d;
            d.allowDir(g_tmp.string());
            auto tk = exec(d, "track.create", R"({"kind":"midi","name":"Kick"})");
            int64_t tkId = trackIdOf(tk);
            auto tp = exec(d, "track.create", R"({"kind":"midi","name":"Pad"})");
            int64_t tpId = trackIdOf(tp);
            exec(d, "mixer.set_gain_db",
                 "{\"trackId\":" + std::to_string(tpId) + ",\"gainDb\":0}");
            auto ck = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(tkId) + ",\"lengthTicks\":3840}");
            int64_t ckId = clipIdOf(ck);
            for (int i = 0; i < 8; ++i)
                exec(d, "midi.add_note",
                     "{\"trackId\":" + std::to_string(tkId) + ",\"clipId\":" + std::to_string(ckId) +
                         ",\"pitch\":69,\"startTick\":" + std::to_string(i * 480) +
                         ",\"lengthTicks\":240,\"velocity\":127}");
            auto cp = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(tpId) + ",\"lengthTicks\":3840}");
            int64_t cpId = clipIdOf(cp);
            exec(d, "midi.add_note",
                 "{\"trackId\":" + std::to_string(tpId) + ",\"clipId\":" + std::to_string(cpId) +
                     ",\"pitch\":60,\"startTick\":0,\"lengthTicks\":3840,\"velocity\":40}");
            auto ea = exec(d, "effects.add", "{\"trackId\":" + std::to_string(tpId) + ",\"kind\":\"compressor\"}");
            int64_t eid = ea.result.find("id")->asInt();
            std::string prm = "{\"thresholdDb\":-24,\"ratio\":10,\"attackMs\":1,\"releaseMs\":60}";
            if (withSidechain)
                prm = "{\"thresholdDb\":-24,\"ratio\":10,\"attackMs\":1,\"releaseMs\":60,\"sidechainTrackId\":" +
                      std::to_string(tkId) + "}";
            exec(d, "effects.update",
                 "{\"trackId\":" + std::to_string(tpId) + ",\"effectId\":" + std::to_string(eid) +
                     ",\"params\":" + prm + "}");
            fs::path out = g_tmp / (withSidechain ? "side_on.wav" : "side_off.wav");
            auto rr = exec(d, "render.offline", "{\"outputPath\":\"" + out.string() + "\"}");
            daw::audio::WavData w;
            std::string werr2;
            if (!rr.ok || !daw::audio::readWav(out.string(), w, werr2)) return std::pair<double, double>{-1, -1};
            const double f0 = 261.6256; // pitch 60
            return std::pair<double, double>{goertzelAmp(w, f0, 0.27, 0.33), goertzelAmp(w, f0, 0.45, 0.49)};
        };
        auto prOff = runSidechain(false);
        auto prOn = runSidechain(true);
        CHECK(prOff.first > 0.01 && prOff.second > 0.01 && prOff.first > prOff.second * 0.75,
              "sin sidechain el pad suena igual con y sin kick");
        CHECK(prOn.first > 0 && prOn.second > 0 && prOn.first < prOn.second * 0.6,
              "con sidechain el kick duckea el pad (Goertzel durante < hueco)");
    }
}

static void testNativeInstruments() {
    g_current = "native-instruments";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    auto hfEnergy = [](const daw::audio::WavData& w) {
        if (w.samples.size() < 2 || w.channels <= 0) return 0.0;
        double acc = 0.0;
        size_t n = 0;
        for (size_t i = static_cast<size_t>(w.channels); i < w.samples.size(); i += static_cast<size_t>(w.channels)) {
            acc += std::fabs(static_cast<double>(w.samples[i]) - static_cast<double>(w.samples[i - w.channels]));
            ++n;
        }
        return n ? acc / static_cast<double>(n) : 0.0;
    };

    auto cat = exec(d, "instruments.list", "{}");
    bool hasPoly = false, hasDrums = false, hasSampler = false, hasBuiltin = false;
    if (cat.ok)
        for (const auto& e : cat.result.asArray()) {
            std::string id = e.find("id")->asString();
            if (id == "dawai.poly-synth") hasPoly = true;
            if (id == "dawai.drum-machine") hasDrums = true;
            if (id == "dawai.sampler") hasSampler = true;
            if (id == "builtin.synth") hasBuiltin = true;
        }
    CHECK(cat.ok && hasPoly && hasDrums && hasSampler && hasBuiltin, "catalogo incluye poly/drums/sampler/builtin");

    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Poly"})");
    int64_t tid = trackIdOf(tr);
    auto sn = exec(d, "instrument.set_native",
                   "{\"trackId\":" + std::to_string(tid) + ",\"instrumentId\":\"dawai.poly-synth\",\"preset\":\"Init Saw\"}");
    CHECK(sn.ok, "instrument.set_native poly-synth");
    auto cl = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":3840}");
    int64_t cid = clipIdOf(cl);
    for (int i = 0; i < 3; ++i)
        exec(d, "midi.add_note",
             "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) + ",\"pitch\":" +
                 std::to_string(60 + i * 4) + ",\"startTick\":" + std::to_string(i * 480) +
                 ",\"lengthTicks\":1440,\"velocity\":110}");
    fs::path pw = g_tmp / "poly.wav";
    auto rr = exec(d, "render.offline", "{\"outputPath\":\"" + pw.string() + "\"}");
    CHECK(rr.ok && rr.result.find("stats")->find("peak")->asDouble() > 0.05, "poly synth suena (peak real)");
    daw::audio::WavData w1;
    std::string werr;
    CHECK(daw::audio::readWav(pw.string(), w1, werr), "poly.wav legible");
    double hfOpen = hfEnergy(w1);

    auto sp = exec(d, "instrument.set_params",
                   "{\"trackId\":" + std::to_string(tid) + ",\"params\":{\"cutoffHz\":200}}");
    CHECK(sp.ok, "instrument.set_params cutoffHz");
    auto badParam = exec(d, "instrument.set_params",
                         "{\"trackId\":" + std::to_string(tid) + ",\"params\":{\"noExiste\":1}}");
    CHECK(!badParam.ok && badParam.error.code == "VALIDATION_OUT_OF_RANGE", "parametro desconocido rechazado");
    fs::path pw2 = g_tmp / "poly_low.wav";
    exec(d, "render.offline", "{\"outputPath\":\"" + pw2.string() + "\"}");
    daw::audio::WavData w2;
    CHECK(daw::audio::readWav(pw2.string(), w2, werr), "poly_low.wav legible");
    double hfLow = hfEnergy(w2);
    CHECK(hfLow < hfOpen * 0.5, "cutoff 200 Hz reduce la energia HF (filtro real)");

    // Persistencia de preset + parametros tras save/load en dispatcher nuevo
    fs::path pf = g_tmp / "native.daw.json";
    exec(d, "project.save", "{\"path\":\"" + pf.string() + "\"}");
    Dispatcher d2;
    d2.allowDir(g_tmp.string());
    exec(d2, "project.load", "{\"path\":\"" + pf.string() + "\"}");
    auto gp = exec(d2, "instrument.get_params", "{\"trackId\":" + std::to_string(tid) + "}");
    bool cutoffOk = false;
    if (gp.ok && gp.result.find("params"))
        for (const auto& pp : gp.result.find("params")->asArray())
            if (pp.find("name")->asString() == "cutoffHz" && pp.find("value")->asDouble() == 200.0) cutoffOk = true;
    CHECK(gp.ok && cutoffOk && gp.result.find("preset")->asString() == "Init Saw",
          "get_params nativo: preset y cutoff persisten tras recarga");

    // Bateria: bombo + hat sintetizados
    auto trd = exec(d, "track.create", R"({"kind":"midi","name":"Drums"})");
    int64_t tdr = trackIdOf(trd);
    exec(d, "instrument.set_native",
         "{\"trackId\":" + std::to_string(tdr) + ",\"instrumentId\":\"dawai.drum-machine\"}");
    auto cld = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(tdr) + ",\"lengthTicks\":1920}");
    int64_t cidd = clipIdOf(cld);
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tdr) + ",\"clipId\":" + std::to_string(cidd) +
             ",\"pitch\":36,\"startTick\":0,\"lengthTicks\":480,\"velocity\":127}");
    exec(d, "midi.add_note",
         "{\"trackId\":" + std::to_string(tdr) + ",\"clipId\":" + std::to_string(cidd) +
             ",\"pitch\":42,\"startTick\":480,\"lengthTicks\":240,\"velocity\":100}");
    auto rrd = exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "drums.wav").string() + "\"}");
    CHECK(rrd.ok && rrd.result.find("stats")->find("peak")->asDouble() > 0.05, "drum machine suena (bombo+hat)");

    // Sampler: WAV propio, nota por encima de la raiz
    {
        std::vector<float> samples(24000 * 2, 0.0f);
        for (int i = 0; i < 24000; ++i) {
            float v = 0.7f * static_cast<float>(std::sin(2.0 * 3.141592653589793 * 440.0 * i / 48000.0));
            samples[static_cast<size_t>(i) * 2] = v;
            samples[static_cast<size_t>(i) * 2 + 1] = v;
        }
        fs::path sw = g_tmp / "sine440.wav";
        CHECK(daw::audio::writeWav(sw.string(), samples.data(), 24000, 2, 48000, daw::audio::BitDepth::Pcm16, werr),
              "WAV del sampler generado");
        auto trs = exec(d, "track.create", R"({"kind":"midi","name":"Sampler"})");
        int64_t ts = trackIdOf(trs);
        auto sns = exec(d, "instrument.set_native",
                        "{\"trackId\":" + std::to_string(ts) +
                            ",\"instrumentId\":\"dawai.sampler\",\"sourcePath\":\"" + sw.string() + "\",\"preset\":\"Loop\"}");
        CHECK(sns.ok, "instrument.set_native sampler con WAV");
        auto cls = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(ts) + ",\"lengthTicks\":1920}");
        int64_t cids = clipIdOf(cls);
        exec(d, "midi.add_note",
             "{\"trackId\":" + std::to_string(ts) + ",\"clipId\":" + std::to_string(cids) +
                 ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":960,\"velocity\":110}");
        auto rrs = exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "sampler.wav").string() + "\"}");
        CHECK(rrs.ok && rrs.result.find("stats")->find("peak")->asDouble() > 0.1, "sampler reproduce el WAV");
    }

    // Piano: la segunda mitad suena menos que la primera (decay aditivo)
    {
        Dispatcher dp;
        dp.allowDir(g_tmp.string());
        auto trp = exec(dp, "track.create", R"({"kind":"midi","name":"Piano"})");
        int64_t tp2 = trackIdOf(trp);
        exec(dp, "instrument.set_native",
             "{\"trackId\":" + std::to_string(tp2) + ",\"instrumentId\":\"dawai.piano\",\"preset\":\"Grand\"}");
        auto clp = exec(dp, "midi.create_clip", "{\"trackId\":" + std::to_string(tp2) + ",\"lengthTicks\":3840}");
        int64_t cidp = clipIdOf(clp);
        exec(dp, "midi.add_note",
             "{\"trackId\":" + std::to_string(tp2) + ",\"clipId\":" + std::to_string(cidp) +
                 ",\"pitch\":60,\"startTick\":0,\"lengthTicks\":3840,\"velocity\":110}");
        fs::path pwt = g_tmp / "piano.wav";
        auto rrp = exec(dp, "render.offline", "{\"outputPath\":\"" + pwt.string() + "\"}");
        daw::audio::WavData wp;
        CHECK(rrp.ok && daw::audio::readWav(pwt.string(), wp, werr), "piano render legible");
        double rmsFirst = 0, rmsSecond = 0;
        size_t half = wp.samples.size() / 2;
        for (size_t i = 0; i < half; ++i) rmsFirst += static_cast<double>(wp.samples[i]) * wp.samples[i];
        for (size_t i = half; i < wp.samples.size(); ++i) rmsSecond += static_cast<double>(wp.samples[i]) * wp.samples[i];
        CHECK(rmsSecond < rmsFirst * 0.6, "piano aditivo decae (2a mitad < 1a)");
    }
}

static void testLearnTutor() {
    g_current = "learning/tutor";
    fs::path prog = g_tmp / "learn-progress.json";
    _putenv_s("DAWAI_LEARN_PROGRESS", prog.string().c_str());
    Dispatcher d;
    d.allowDir(g_tmp.string());

    auto lst = exec(d, "learn.list", "{}");
    CHECK(lst.ok && lst.result.asArray().size() == 6, "learn.list muestra 6 lecciones por niveles");
    {
        bool hasLevel = false, hasIntermedio = false;
        for (const auto& l : lst.result.asArray()) {
            if (l.find("level") && l.find("level")->asString() == "Intermedio") hasIntermedio = true;
            if (l.find("level") && !l.find("level")->asString().empty()) hasLevel = true;
        }
        CHECK(hasLevel && hasIntermedio, "learn.list expone level (Principiante/Intermedio)");
    }
    auto st0 = exec(d, "learn.state", "{}");
    CHECK(st0.ok && !st0.result.find("active")->asBool(), "sin leccion activa al principio");
    auto badStart = exec(d, "learn.start", R"({"lessonId":"no.existe"})");
    CHECK(!badStart.ok && badStart.error.code == "NOT_FOUND", "leccion desconocida -> NOT_FOUND");

    auto start = exec(d, "learn.start", R"({"lessonId":"first_production"})");
    CHECK(start.ok && start.result.find("step") && start.result.find("step")->find("id")->asString() == "create_track",
          "learn.start en el paso create_track");
    auto chk0 = exec(d, "learn.check", "{}");
    CHECK(chk0.ok && !chk0.result.find("stepComplete")->asBool(), "check sin pista: paso no completo (no avanza)");

    auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Aprendiz"})");
    int64_t tid = trackIdOf(tr);
    auto chk1 = exec(d, "learn.check", "{}");
    CHECK(chk1.result.find("stepComplete")->asBool() &&
              chk1.result.find("step")->find("id")->asString() == "create_clip",
          "paso create_track superado -> create_clip");
    auto cl = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":3840}");
    int64_t cid = clipIdOf(cl);
    auto chk2 = exec(d, "learn.check", "{}");
    CHECK(chk2.result.find("step")->find("id")->asString() == "add_notes", "paso create_clip superado");
    for (int i = 0; i < 4; ++i)
        exec(d, "midi.add_note",
             "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                 ",\"pitch\":69,\"startTick\":" + std::to_string(i * 480) + ",\"lengthTicks\":240}");
    auto chk3 = exec(d, "learn.check", "{}");
    CHECK(chk3.result.find("step")->find("id")->asString() == "play", "4 notas: paso add_notes superado");
    exec(d, "transport.play", "{}");
    auto chk4 = exec(d, "learn.check", "{}");
    CHECK(chk4.result.find("step")->find("id")->asString() == "save_project", "transport.play registrado: paso play superado");
    fs::path pf = g_tmp / "learn.daw.json";
    exec(d, "project.save", "{\"path\":\"" + pf.string() + "\"}");
    auto chk5 = exec(d, "learn.check", "{}");
    CHECK(chk5.result.find("step")->find("id")->asString() == "export_project", "guardado: paso save superado");
    exec(d, "render.offline", "{\"outputPath\":\"" + (g_tmp / "learn.wav").string() + "\"}");
    auto chk6 = exec(d, "learn.check", "{}");
    CHECK(chk6.result.find("lessonComplete")->asBool(), "leccion first_production COMPLETA de principio a fin");
    CHECK(fs::exists(prog), "el progreso se persistio en disco");
    auto st1 = exec(d, "learn.state", "{}");
    bool completedHas = false;
    for (const auto& v : st1.result.find("completedLessons")->asArray())
        if (v.asString() == "first_production") completedHas = true;
    CHECK(completedHas, "learn.state muestra la leccion completada");

    Dispatcher d2;
    auto listAfter = exec(d2, "learn.list", "{}");
    bool persisted = false;
    for (const auto& l : listAfter.result.asArray())
        if (l.find("id")->asString() == "first_production" && l.find("completed")->asBool()) persisted = true;
    CHECK(persisted, "una instancia nueva lee el progreso completado");

    exec(d2, "learn.start", R"({"lessonId":"mixer_basics"})");
    exec(d2, "learn.pause", R"({"paused":true})");
    auto chkP = exec(d2, "learn.check", "{}");
    CHECK(chkP.ok && chkP.result.find("paused")->asBool(), "leccion pausada no avanza");
    exec(d2, "learn.skip", "{}");
    auto st2 = exec(d2, "learn.state", "{}");
    bool skippedHas = false;
    for (const auto& v : st2.result.find("skippedLessons")->asArray())
        if (v.asString() == "mixer_basics") skippedHas = true;
    CHECK(skippedHas && !st2.result.find("active")->asBool(), "skip registra y cierra la leccion");

    Dispatcher d3;
    d3.allowDir(g_tmp.string());
    auto ask = exec(d3, "tutor.ask", R"({"question":"¿Cómo creo un bajo?"})");
    CHECK(ask.ok && ask.result.find("answer") && !ask.result.find("answer")->asString().empty(),
          "tutor.ask responde con contexto");
    CHECK(ask.ok && ask.result.find("proposals") && !ask.result.find("proposals")->asArray().empty(),
          "el tutor propone acciones concretas");
    if (ask.ok && !ask.result.find("proposals")->asArray().empty()) {
        const auto& prop = ask.result.find("proposals")->asArray()[0];
        std::string cmd = prop.find("command")->asString();
        std::string prm = json::stringify(*prop.find("params"));
        auto applied = exec(d3, "tutor.apply",
                            "{\"command\":\"" + cmd + "\",\"params\":" + prm + "}");
        CHECK(applied.ok, "tutor.apply ejecuta la propuesta: " + (applied.ok ? std::string("") : applied.error.message));
        auto tracks = exec(d3, "track.list", "{}");
        CHECK(tracks.ok && !tracks.result.asArray().empty(), "la propuesta del tutor creo la pista de bajo");
    }
    auto askClip = exec(d3, "tutor.ask", R"({"question":"mi mezcla suena saturada, ¿qué hago?"})");
    CHECK(askClip.ok && askClip.result.find("mode")->asString() == "recomendar",
          "pregunta de saturacion -> modo recomendar con contexto");
    auto badApply = exec(d3, "tutor.apply", R"({"command":"no.existe"})");
    CHECK(!badApply.ok && badApply.error.code == "VALIDATION_OUT_OF_RANGE", "tutor.apply valida el comando");
    _putenv_s("DAWAI_LEARN_PROGRESS", "");
}

static void testAdvancedAudio() {
    g_current = "advanced-audio";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    const int sr = 48000;
    const double kPiT = 3.141592653589793;

    auto writeWavStereo = [&](const char* name, const std::vector<float>& inter) {
        int frames = static_cast<int>(inter.size() / 2);
        std::string werr;
        return daw::audio::writeWav((g_tmp / name).string(), inter.data(), frames, 2, sr,
                                     daw::audio::BitDepth::Pcm16, werr);
    };
    auto estFreq = [&](const daw::audio::WavData& w) {
        if (w.frames() < 100 || w.channels <= 0) return 0.0;
        int64_t f0 = w.frames() / 4, f1 = 3 * w.frames() / 4;
        int crossings = 0;
        float prev = w.samples[static_cast<size_t>(f0) * w.channels];
        for (int64_t f = f0 + 1; f < f1; ++f) {
            float cur = w.samples[static_cast<size_t>(f) * w.channels];
            if (prev <= 0.0f && cur > 0.0f) ++crossings;
            prev = cur;
        }
        double secs = static_cast<double>(f1 - f0) / w.sampleRate;
        return secs > 0 ? crossings / secs : 0.0;
    };

    // Seno 440 Hz, 1 s.
    std::vector<float> sine(static_cast<size_t>(sr) * 2, 0.0f);
    for (int i = 0; i < sr; ++i) {
        float v = static_cast<float>(0.5 * std::sin(2.0 * kPiT * 440.0 * i / sr));
        sine[static_cast<size_t>(i) * 2] = v;
        sine[static_cast<size_t>(i) * 2 + 1] = v;
    }
    CHECK(writeWavStereo("sine440.wav", sine), "wav seno 440 generado");

    // Stretch x2: misma frecuencia, doble duracion.
    auto st2 = exec(d, "audio.process_stretch",
                    "{\"sourcePath\":\"" + (g_tmp / "sine440.wav").string() +
                        "\",\"outputPath\":\"" + (g_tmp / "stretch2.wav").string() +
                        "\",\"tempoFactor\":2.0}");
    CHECK(st2.ok, "audio.process_stretch x2 ok");
    daw::audio::WavData wStretch;
    std::string rerr;
    bool rd1 = daw::audio::readWav((g_tmp / "stretch2.wav").string(), wStretch, rerr);
    double fStretch = rd1 ? estFreq(wStretch) : 0.0;
    CHECK(rd1 && wStretch.frames() > sr * 1.8 && wStretch.frames() < sr * 2.2 &&
              fStretch > 400.0 && fStretch < 480.0,
          "stretch x2 duplica duracion y conserva 440 Hz");

    // Pitch +12: misma duracion aprox, 880 Hz.
    auto stP = exec(d, "audio.process_stretch",
                    "{\"sourcePath\":\"" + (g_tmp / "sine440.wav").string() +
                        "\",\"outputPath\":\"" + (g_tmp / "pitch12.wav").string() +
                        "\",\"pitchSemitones\":12}");
    CHECK(stP.ok, "audio.process_stretch pitch +12 ok");
    daw::audio::WavData wPitch;
    bool rd2 = daw::audio::readWav((g_tmp / "pitch12.wav").string(), wPitch, rerr);
    double fPitch = rd2 ? estFreq(wPitch) : 0.0;
    CHECK(rd2 && wPitch.frames() > sr * 0.8 && wPitch.frames() < sr * 1.25 &&
              fPitch > 790.0 && fPitch < 970.0,
          "pitch +12 lleva 440 Hz a ~880 Hz sin cambiar duracion");

    // Estereo: antifase -> correlacion ~ -1.
    std::vector<float> anti(static_cast<size_t>(sr) * 2, 0.0f);
    for (int i = 0; i < sr; ++i) {
        float v = static_cast<float>(0.5 * std::sin(2.0 * kPiT * 330.0 * i / sr));
        anti[static_cast<size_t>(i) * 2] = v;
        anti[static_cast<size_t>(i) * 2 + 1] = -v;
    }
    CHECK(writeWavStereo("antiphase.wav", anti), "wav antifase generado");
    auto sa = exec(d, "analysis.stereo", "{\"path\":\"" + (g_tmp / "antiphase.wav").string() + "\"}");
    CHECK(sa.ok && sa.result.find("correlation") &&
              sa.result.find("correlation")->asDouble() < -0.8,
          "analysis.stereo detecta antifase (correlacion < -0.8)");

    // Transitorios: 4 rafagas en 2.2 s.
    std::vector<float> bursts(static_cast<size_t>(sr * 2.2) * 2, 0.0f);
    for (double bt : {0.3, 0.8, 1.3, 1.8}) {
        int start = static_cast<int>(bt * sr);
        for (int i = 0; i < sr / 10 && start + i < sr * 2.2; ++i) {
            double lt = static_cast<double>(i) / sr;
            float v = static_cast<float>(0.8 * std::sin(2.0 * kPiT * 220.0 * lt) * std::exp(-lt * 12.0));
            bursts[static_cast<size_t>(start + i) * 2] = v;
            bursts[static_cast<size_t>(start + i) * 2 + 1] = v;
        }
    }
    CHECK(writeWavStereo("bursts.wav", bursts), "wav de rafagas generado");
    auto trRes = exec(d, "analysis.transients", "{\"path\":\"" + (g_tmp / "bursts.wav").string() + "\"}");
    CHECK(trRes.ok && trRes.result.find("count") && trRes.result.find("count")->asInt() >= 3,
          "analysis.transients detecta >=3 de 4 rafagas");

    // Mastering: LUFS objetivo y techo true-peak.
    Dispatcher md;
    md.allowDir(g_tmp.string());
    auto trk = exec(md, "track.create", R"({"kind":"midi","name":"M"})");
    int64_t mtid = trackIdOf(trk);
    auto clip = exec(md, "midi.create_clip",
                     "{\"trackId\":" + std::to_string(mtid) + ",\"lengthTicks\":3840}");
    int64_t mcid = clipIdOf(clip);
    for (int i = 0; i < 4; ++i)
        exec(md, "midi.add_note",
             "{\"trackId\":" + std::to_string(mtid) + ",\"clipId\":" + std::to_string(mcid) +
                 ",\"pitch\":" + std::to_string(60 + i * 2) + ",\"startTick\":" +
                 std::to_string(i * 960) + ",\"lengthTicks\":900,\"velocity\":90}");
    auto mast = exec(md, "render.master",
                     "{\"outputPath\":\"" + (g_tmp / "mastered.wav").string() +
                         "\",\"targetLufs\":-24,\"ceilingDbTp\":-1}");
    CHECK(mast.ok, "render.master ok");
    double lufsAfter = mast.ok && mast.result.find("lufsAfter") ? mast.result.find("lufsAfter")->asDouble() : 0.0;
    double tpAfter = mast.ok && mast.result.find("truePeakAfterDbTp") ? mast.result.find("truePeakAfterDbTp")->asDouble() : 99.0;
    CHECK(mast.ok && std::fabs(lufsAfter - (-24.0)) <= 2.0, "mastering deja LUFS cerca del objetivo (-24 +-2)");
    CHECK(mast.ok && tpAfter <= -0.5, "mastering respeta el techo true-peak (-1 dBTP)");
    CHECK(fs::exists(g_tmp / "mastered.wav"), "render.master escribe el WAV masterizado");

    // Regresion: el SVF del poly-synth era inestable a cutoff alto (peak -> inf/NaN
    // en renders largos con el preset por defecto). Render de 4 s debe ser finito.
    {
        Dispatcher pd;
        pd.allowDir(g_tmp.string());
        auto ptrk = exec(pd, "track.create", R"({"kind":"midi","name":"P"})");
        int64_t ptid = trackIdOf(ptrk);
        auto pins = exec(pd, "instrument.set_native",
                         "{\"trackId\":" + std::to_string(ptid) + ",\"instrumentId\":\"dawai.poly-synth\"}");
        CHECK(pins.ok, "poly-synth por defecto asignable");
        auto pcl = exec(pd, "midi.create_clip",
                        "{\"trackId\":" + std::to_string(ptid) + ",\"lengthTicks\":7680}");
        int64_t pcid = clipIdOf(pcl);
        exec(pd, "midi.add_note",
             "{\"trackId\":" + std::to_string(ptid) + ",\"clipId\":" + std::to_string(pcid) +
                 ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":7000,\"velocity\":100}");
        auto prr = exec(pd, "render.offline",
                        "{\"outputPath\":\"" + (g_tmp / "poly_long.wav").string() + "\",\"endTick\":7680}");
        double ppeak = prr.ok && prr.result.find("stats") && prr.result.find("stats")->find("peak")
                           ? prr.result.find("stats")->find("peak")->asDouble()
                           : -1.0;
        CHECK(prr.ok && ppeak > 0.01 && ppeak < 2.0,
              "poly-synth estable en render largo (peak finito < 2)");
    }
}

static void testMusicEval() {
    g_current = "music-eval";
    auto hasIssue = [](const ExecResult& r, const char* code) {
        if (!r.ok || !r.result.find("issues")) return false;
        for (const auto& is2 : r.result.find("issues")->asArray())
            if (is2.find("code") && is2.find("code")->asString() == code) return true;
        return false;
    };
    auto addNote = [](Dispatcher& d, int64_t tid, int64_t cid, int pitch, int64_t start, int64_t len) {
        return exec(d, "midi.add_note",
                    "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                        ",\"pitch\":" + std::to_string(pitch) + ",\"startTick\":" + std::to_string(start) +
                        ",\"lengthTicks\":" + std::to_string(len) + ",\"velocity\":100}");
    };

    // A) Repeticion excesiva: mismo patron en 8 compases.
    {
        Dispatcher d;
        d.allowDir(g_tmp.string());
        auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Bajo"})");
        int64_t tid = trackIdOf(tr);
        auto cl = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":30720}");
        int64_t cid = clipIdOf(cl);
        for (int b = 0; b < 8; ++b) {
            addNote(d, tid, cid, 41, b * 3840, 400);
            addNote(d, tid, cid, 48, b * 3840 + 1920, 400);
        }
        auto ev = exec(d, "music.evaluate", "{}");
        CHECK(ev.ok && hasIssue(ev, "REPETITION_EXCESSIVE"), "music.evaluate detecta repeticion excesiva");
    }

    // B) Densidad alta en pista melodica.
    {
        Dispatcher d;
        d.allowDir(g_tmp.string());
        auto tr = exec(d, "track.create", R"({"kind":"midi","name":"Lead"})");
        int64_t tid = trackIdOf(tr);
        auto cl = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":15360}");
        int64_t cid = clipIdOf(cl);
        const int scaleP[7] = {60, 62, 64, 65, 67, 69, 71};
        for (int i = 0; i < 256; ++i)
            addNote(d, tid, cid, scaleP[i % 7], i * 60, 55);
        auto ev = exec(d, "music.evaluate", "{}");
        CHECK(ev.ok && hasIssue(ev, "DENSITY_HIGH"), "music.evaluate detecta densidad alta");
    }

    // C) Solape kick-bajo en los mismos ticks.
    {
        Dispatcher d;
        d.allowDir(g_tmp.string());
        auto tk = exec(d, "track.create", R"({"kind":"midi","name":"Kick"})");
        int64_t kt = trackIdOf(tk);
        auto ck = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(kt) + ",\"lengthTicks\":15360}");
        int64_t kcid = clipIdOf(ck);
        auto tb = exec(d, "track.create", R"({"kind":"midi","name":"Bass"})");
        int64_t bt = trackIdOf(tb);
        auto cb = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(bt) + ",\"lengthTicks\":15360}");
        int64_t bcid = clipIdOf(cb);
        for (int i = 0; i < 8; ++i) {
            addNote(d, kt, kcid, 36, i * 1920, 400);
            addNote(d, bt, bcid, 41, i * 1920, 900); // bajo largo sostenido sobre el kick
        }
        auto ev = exec(d, "music.evaluate", "{}");
        CHECK(ev.ok && hasIssue(ev, "KICK_BASS_OVERLAP"), "music.evaluate detecta solape kick-bajo");
    }

    // D) Patron dembow-ish coordinado: sin issues high.
    {
        Dispatcher d;
        d.allowDir(g_tmp.string());
        auto tk = exec(d, "track.create", R"({"kind":"midi","name":"Kick"})");
        int64_t kt = trackIdOf(tk);
        auto ck = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(kt) + ",\"lengthTicks\":15360}");
        int64_t kcid = clipIdOf(ck);
        auto tb = exec(d, "track.create", R"({"kind":"midi","name":"Bass"})");
        int64_t bt = trackIdOf(tb);
        auto cb = exec(d, "midi.create_clip", "{\"trackId\":" + std::to_string(bt) + ",\"lengthTicks\":15360}");
        int64_t bcid = clipIdOf(cb);
        const int roots[4] = {33, 29, 36, 31};
        for (int b = 0; b < 4; ++b) {
            addNote(d, kt, kcid, 36, b * 3840, 400);
            addNote(d, kt, kcid, 36, b * 3840 + 1920, 400);
            if (b == 2) addNote(d, kt, kcid, 36, b * 3840 + 2400, 300); // variacion
            if (b == 3) addNote(d, kt, kcid, 36, b * 3840 + 960, 300);  // variacion
            addNote(d, bt, bcid, roots[b], b * 3840 + 480, 900);  // bajo desplazado del kick
            addNote(d, bt, bcid, roots[b] + 12, b * 3840 + 2880, 700);
        }
        auto ev = exec(d, "music.evaluate", "{}");
        double high = ev.ok && ev.result.find("highIssueCount") ? ev.result.find("highIssueCount")->asDouble() : -1;
        CHECK(ev.ok && high == 0, "music.evaluate: patron coordinado sin issues high");
    }
}

static void testSoundIntel() {
    g_current = "sound-intel";
    Dispatcher d;
    d.allowDir(g_tmp.string());
    const int sr = 48000;
    const double kPiT = 3.141592653589793;
    auto writeStereo = [&](const char* name, const std::vector<float>& inter) {
        std::string werr;
        return daw::audio::writeWav((g_tmp / name).string(), inter.data(),
                                     static_cast<int>(inter.size() / 2), 2, sr,
                                     daw::audio::BitDepth::Pcm16, werr);
    };
    // Seno 100 Hz (grave, centroid bajo, ratio <150 Hz alto).
    std::vector<float> sine(static_cast<size_t>(sr / 2) * 2, 0.0f);
    for (int i = 0; i < sr / 2; ++i) {
        float v = static_cast<float>(0.6 * std::sin(2.0 * kPiT * 100.0 * i / sr));
        sine[static_cast<size_t>(i) * 2] = v;
        sine[static_cast<size_t>(i) * 2 + 1] = v;
    }
    CHECK(writeStereo("si_sine.wav", sine), "wav seno para sound intel");
    // Ruido (centroide alto, ZCR alto).
    std::vector<float> noise(static_cast<size_t>(sr / 4) * 2, 0.0f);
    uint32_t lcg = 12345u;
    for (int i = 0; i < sr / 4; ++i) {
        lcg = lcg * 1664525u + 1013904223u;
        float v = static_cast<float>(0.7 * (static_cast<int>(lcg >> 9) % 2000 - 1000) / 1000.0);
        noise[static_cast<size_t>(i) * 2] = v;
        noise[static_cast<size_t>(i) * 2 + 1] = v;
    }
    CHECK(writeStereo("si_noise.wav", noise), "wav ruido para sound intel");

    auto an = exec(d, "sound.analyze_samples",
                   "{\"paths\":[\"" + (g_tmp / "si_sine.wav").string() + "\",\"" +
                       (g_tmp / "si_noise.wav").string() + "\",\"" +
                       (g_tmp / "si_missing.wav").string() + "\"]}");
    CHECK(an.ok && an.result.find("samples") && an.result.find("samples")->asArray().size() == 3,
          "sound.analyze_samples devuelve 3 entradas");
    if (an.ok && an.result.find("samples") && an.result.find("samples")->asArray().size() == 3) {
        const auto& s0 = an.result.find("samples")->asArray()[0];
        const auto& s1 = an.result.find("samples")->asArray()[1];
        const auto& s2 = an.result.find("samples")->asArray()[2];
        CHECK(s0.find("ok") && s0.find("ok")->asBool() &&
                  s0.find("centroidHz")->asDouble() < 300.0 && s0.find("lowRatio")->asDouble() > 0.4,
              "seno 100 Hz: centroide bajo y ratio grave alto");
        CHECK(s1.find("ok") && s1.find("ok")->asBool() &&
                  s1.find("centroidHz")->asDouble() > 2500.0 &&
                  s1.find("zeroCrossingRate")->asDouble() > 5000.0,
              "ruido: centroide y ZCR altos");
        CHECK(s2.find("ok") && !s2.find("ok")->asBool(), "ruta ausente -> ok=false sin romper el lote");
        CHECK(s0.find("suggestedRole") && s0.find("roleConfidence"), "rol sugerido + confianza presentes");
    }

    // Groove humanize: determinista, downbeats casi fijos, acentos por clase.
    auto buildClip = [](Dispatcher& dd) {
        auto tr = exec(dd, "track.create", R"({"kind":"midi","name":"Hat"})");
        int64_t tid = trackIdOf(tr);
        auto cl = exec(dd, "midi.create_clip", "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":7680}");
        int64_t cid = clipIdOf(cl);
        for (int i = 0; i < 32; ++i)
            exec(dd, "midi.add_note",
                 "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                     ",\"pitch\":42,\"startTick\":" + std::to_string(i * 240) +
                     ",\"lengthTicks\":200,\"velocity\":80}");
        return std::pair<int64_t, int64_t>(tid, cid);
    };
    auto notesOf = [](Dispatcher& dd, int64_t tid) {
        auto tg = exec(dd, "track.get", "{\"trackId\":" + std::to_string(tid) + "}");
        std::vector<std::pair<int64_t, int64_t>> out;
        if (tg.ok && tg.result.find("midiClips") && !tg.result.find("midiClips")->asArray().empty())
            for (const auto& n : tg.result.find("midiClips")->asArray()[0].find("notes")->asArray())
                out.push_back({n.find("startTick")->asInt(), n.find("velocity")->asInt()});
        return out;
    };
    Dispatcher g1, g2;
    g1.allowDir(g_tmp.string());
    g2.allowDir(g_tmp.string());
    auto [gt1, gc1] = buildClip(g1);
    auto [gt2, gc2] = buildClip(g2);
    auto gh1 = exec(g1, "midi.groove_humanize",
                    "{\"trackId\":" + std::to_string(gt1) + ",\"clipId\":" + std::to_string(gc1) +
                        ",\"seed\":7,\"amount\":1.0,\"timingTicks\":24,\"velocityAmount\":16}");
    auto gh2 = exec(g2, "midi.groove_humanize",
                    "{\"trackId\":" + std::to_string(gt2) + ",\"clipId\":" + std::to_string(gc2) +
                        ",\"seed\":7,\"amount\":1.0,\"timingTicks\":24,\"velocityAmount\":16}");
    CHECK(gh1.ok && gh2.ok, "groove_humanize ok en ambas instancias");
    auto n1 = notesOf(g1, gt1);
    auto n2 = notesOf(g2, gt2);
    CHECK(n1.size() == 32 && n1 == n2, "groove_humanize determinista por semilla");
    if (n1.size() == 32) {
        bool beatsStable = true;
        double beatVel = 0, offVel = 0;
        int beatN = 0, offN = 0;
        for (size_t i = 0; i < n1.size(); ++i) {
            int64_t orig = static_cast<int64_t>(i) * 240;
            if (orig % 960 == 0) {
                if (std::llabs(n1[i].first - orig) > 3) beatsStable = false;
                beatVel += n1[i].second; ++beatN;
            } else {
                offVel += n1[i].second; ++offN;
            }
        }
        CHECK(beatsStable, "downbeats casi fijos (<=3 ticks con timing 24)");
        CHECK(beatN > 0 && offN > 0 && beatVel / beatN > offVel / offN,
              "acentos: velocidad media en tiempos > semicorcheas");
    }
}

static void testProjectPublish() {
    g_current = "project-publish";
    Dispatcher gen;
    gen.allowDir(g_tmp.string());
    exec(gen, "track.create", R"({"kind":"midi","name":"Publicar"})");
    auto tr = exec(gen, "track.create", R"({"kind":"midi","name":"Publicar"})");
    int64_t tid = trackIdOf(tr);
    auto cl = exec(gen, "midi.create_clip", "{\"trackId\":" + std::to_string(tid) + ",\"lengthTicks\":3840}");
    int64_t cid = clipIdOf(cl);
    exec(gen, "midi.add_note", "{\"trackId\":" + std::to_string(tid) + ",\"clipId\":" + std::to_string(cid) +
                               ",\"pitch\":69,\"startTick\":0,\"lengthTicks\":900,\"velocity\":100}");
    auto sp = exec(gen, "project.save", "{\"path\":\"" + (g_tmp / "publicar.daw.json").string() + "\"}");
    CHECK(sp.ok, "proyecto guardado para test de publicacion");

    Dispatcher d;
    d.allowDir(g_tmp.string());
    int publishCalls = 0;
    std::string publishedName;
    d.transport.publish = [&](const Project& proj) -> std::optional<std::string> {
        ++publishCalls;
        if (!proj.tracks.empty()) publishedName = proj.tracks[0].name;
        return std::nullopt;
    };
    auto load = exec(d, "project.load", "{\"path\":\"" + (g_tmp / "publicar.daw.json").string() + "\"}", true);
    CHECK(load.ok, "project.load ok");
    CHECK(publishCalls == 1 && publishedName == "Publicar",
          "project.load publica el proyecto al motor de audio (fix silencio en vivo)");
}

// Registro de suites (Fase de optimizacion): niveles smoke < integration < full.
// Sin argumentos se ejecuta FULL (compatibilidad total con el comportamiento previo).
struct SuiteCase {
    const char* name;
    const char* level; // smoke | integration | full
    const char* deps;
    void (*fn)();
};
static const SuiteCase kSuites[] = {
    {"json", "smoke", "json", testJson},
    {"validation", "smoke", "core,commands", testValidationAndPermissions},
    {"transport", "smoke", "audio,commands", testTransportHonest},
    {"midi-crud", "integration", "core,commands,audio", testMidiCrudAndUndo},
    {"batch", "integration", "core,commands", testBatchAtomic},
    {"persistence", "integration", "core,storage", testPersistence},
    {"render-wav", "integration", "audio,render,core", testRenderAndWav},
    {"audio-clip", "integration", "audio,render", testAudioClip},
    {"mcp", "integration", "ai-mcp,commands", testMcpInProcess},
    {"acceptance", "integration", "core,commands,audio,render", testAcceptance},
    {"automation-buses", "integration", "core,audio,render", testAutomationAndBuses},
    {"midi-processing", "integration", "core,commands,audio", testMidiProcessingAndClips},
    {"stems-analysis", "integration", "audio,analysis,render", testStemsAndAnalysis},
    {"clap-host", "integration", "plugins-clap", testClapHost},
    {"backup-stress", "full", "core,storage,render", testBackupAndStress},
    {"library", "integration", "core,commands,audio", testLibrary},
    {"effects", "integration", "audio-effects,render", testEffects},
    {"delay-echo", "integration", "audio-effects,render", testDelayEcho},
    {"pdc", "integration", "audio-pdc,render,audio-effects", testPdc},
    {"loudness", "integration", "audio-loudness,analysis", testLoudness},
    {"mp3", "integration", "audio-mp3,render", testMp3},
    {"recording", "full", "audio-recording,wasapi,render", testRecording},
    {"vst3-host", "integration", "plugins-vst3", testVst3HostDirect},
    {"vst3-integration", "integration", "plugins-vst3,plugins-clap,core,render,audio-pdc", testVst3Integration},
    {"activity-events", "integration", "core,commands,ai-mcp", testActivityEvents},
    {"jobs", "full", "core,commands,render,audio-mp3,audio-loudness", testJobs},
    {"extensions", "integration", "extensions,scripting,commands", testExtensionsAndScripting},
    {"mcp-acceptance", "integration", "ai-mcp,commands,render,plugins-vst3", testMcpAcceptance},
    {"plugin-state", "integration", "plugins-vst3,core,commands", testPluginStateCommands},
    {"learning", "integration", "core,commands,ai-mcp", testLearnTutor},
    {"native-instruments", "integration", "audio,render,commands", testNativeInstruments},
    {"native-effects", "integration", "audio-effects,render,audio", testNativeEffects},
    {"composition", "integration", "core,commands,audio", testComposition},
    {"advanced-audio", "integration", "audio,analysis,render,commands", testAdvancedAudio},
    {"music-eval", "integration", "core,commands", testMusicEval},
    {"sound-intel", "integration", "audio,commands", testSoundIntel},
    {"project-publish", "integration", "core,commands", testProjectPublish},
};

static int levelRank(const std::string& lvl) {
    if (lvl == "smoke") return 0;
    if (lvl == "integration") return 1;
    if (lvl == "full") return 2;
    return -1;
}

int main(int argc, char** argv) {
    std::string level = "full";
    std::vector<std::string> only;
    bool listOnly = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--list") listOnly = true;
        else if (a == "--level" && i + 1 < argc) level = argv[++i];
        else if (a.rfind("--level=", 0) == 0) level = a.substr(8);
        else if (a == "--only" && i + 1 < argc) {
            std::string spec = argv[++i];
            size_t pos = 0;
            while (pos <= spec.size()) {
                size_t comma = spec.find(',', pos);
                std::string tok = spec.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
                if (!tok.empty()) only.push_back(tok);
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
        } else if (a.rfind("--only=", 0) == 0) {
            std::string spec = a.substr(7);
            size_t pos = 0;
            while (pos <= spec.size()) {
                size_t comma = spec.find(',', pos);
                std::string tok = spec.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
                if (!tok.empty()) only.push_back(tok);
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
        } else {
            std::cerr << "opcion no reconocida: " << a << "\n";
            return 2;
        }
    }
    if (listOnly) {
        for (const auto& s : kSuites)
            std::cout << s.name << "\t" << s.level << "\t" << s.deps << "\n";
        return 0;
    }
    int wantRank = levelRank(level);
    if (wantRank < 0) {
        std::cerr << "nivel invalido: " << level << " (smoke|integration|full)\n";
        return 2;
    }
    // Validar nombres de --only antes de ejecutar nada.
    for (const auto& name : only) {
        bool known = false;
        for (const auto& s : kSuites) if (name == s.name) known = true;
        if (!known) {
            std::cerr << "suite desconocida: " << name << " (usa --list)\n";
            return 2;
        }
    }

    // Temp por proceso: permite ejecuciones paralelas de shards sin colision.
    g_tmp = fs::temp_directory_path() /
            ("daw_phase1_tests_" + std::to_string(static_cast<long long>(GetCurrentProcessId())));
    std::error_code ec;
    fs::remove_all(g_tmp, ec);
    fs::create_directories(g_tmp, ec);
    if (ec) {
        std::cerr << "no se pudo crear el temp de tests: " << ec.message() << "\n";
        return 2;
    }
    std::cout << "temp tests: " << g_tmp.string() << "\n";
    std::cout << "nivel: " << level << " suites: ";
    int ran = 0;
    for (const auto& s : kSuites) {
        bool selected = only.empty() ? (levelRank(s.level) <= wantRank)
                                     : std::find(only.begin(), only.end(), std::string(s.name)) != only.end();
        if (!selected) continue;
        std::cout << s.name << " ";
        s.fn();
        ++ran;
    }
    std::cout << "\n suites ejecutadas: " << ran << "\n";

    fs::remove_all(g_tmp, ec);
    std::cout << "\nRESULTADO: " << g_pass << " ok, " << g_fail << " fallos\n";
    return g_fail == 0 ? 0 : 1;
}
