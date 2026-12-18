// Fase 2B.2: benchmark C++ sin Qt de render peak (>1.0 float vs clipping PCM)
// y coste de reconstruccion de BlockRenderer para 50 pistas/300 clips/20k notas.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "audio/Render.hpp"
#include "audio/Wav.hpp"
#include "core/Project.hpp"
#include "json/Json.hpp"

#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace json = daw::json;
using namespace daw::core;
using namespace daw::audio;

namespace {
double msSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
}

int main(int argc, char** argv) {
    fs::path tmp = fs::temp_directory_path() / ("dawai-bench2b2-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(tmp);
    std::string fixture = argc > 1 ? argv[1] : "tests/fixtures/phase2_demo.daw.json";

    // 1) Fixture phase2_demo: render float vs PCM16 y analisis de clipping.
    json::Value out = json::Value::object();
    json::Value renderInfo = json::Value::object();
    std::ifstream in(fixture, std::ios::binary);
    if (in) {
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        auto parsed = json::parse(text);
        Project p;
        std::string err;
        bool loaded = false;
        if (parsed.value) {
            auto perr = projectFromDocumentJson(*parsed.value, p);
            if (!perr) loaded = true;
            else if (parsed.value->find("project")) {
                // Documento envuelto {formatVersion, project} o proyecto directo.
                json::Value doc = json::Value::object();
                doc.set("formatVersion", json::Value::integer(7));
                doc.set("project", *parsed.value->find("project"));
                loaded = !projectFromDocumentJson(doc, p);
            }
        }
        if (loaded) {
            RenderOptions opt;
            opt.sampleRate = p.sampleRate;
            opt.channels = 2;
            opt.bitDepth = BitDepth::Pcm16;
            opt.normalize = false;
            auto t0 = std::chrono::steady_clock::now();
            RenderResult rr = renderProject(p, opt, ".");
            double renderMs = msSince(t0);
            if (rr.ok) {
                fs::path pcmPath = tmp / "demo_pcm16.wav";
                std::string werr;
                writeWav(pcmPath.string(), rr.samples.data(), rr.stats.frames, rr.stats.channels,
                         rr.stats.sampleRate, BitDepth::Pcm16, werr);
                std::ifstream f(pcmPath, std::ios::binary);
                std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
                int64_t clipped = 0, total = 0;
                for (size_t i = 0; i + 1 < raw.size(); i += 2) {
                    int16_t v = 0;
                    std::memcpy(&v, raw.data() + i, 2);
                    if (i >= 44) {
                        ++total;
                        if (v >= 32767 || v <= -32767) ++clipped;
                    }
                }
                RenderOptions fo = opt;
                fo.bitDepth = BitDepth::Float32;
                RenderResult rf = renderProject(p, fo, ".");
                fs::path floatPath = tmp / "demo_float32.wav";
                writeWav(floatPath.string(), rf.samples.data(), rf.stats.frames, rf.stats.channels,
                         rf.stats.sampleRate, BitDepth::Float32, werr);
                std::ifstream ff(floatPath, std::ios::binary);
                std::string fraw((std::istreambuf_iterator<char>(ff)), std::istreambuf_iterator<char>());
                float fileMax = 0.0f;
                int64_t overUnity = 0;
                for (size_t i = 44; i + 3 < fraw.size(); i += 4) {
                    float v = 0.0f;
                    std::memcpy(&v, fraw.data() + i, 4);
                    const float a = std::fabs(v);
                    if (a > fileMax) fileMax = a;
                    if (a > 1.0f) ++overUnity;
                }
                renderInfo.set("fixture", json::Value::str(fixture));
                renderInfo.set("bandRenderMs", json::Value::number(renderMs));
                renderInfo.set("floatStatsPeak", json::Value::number(rr.stats.peak));
                renderInfo.set("floatStatsRms", json::Value::number(rr.stats.rms));
                renderInfo.set("frames", json::Value::integer(rr.stats.frames));
                renderInfo.set("pcm16ClippedSamples", json::Value::integer(clipped));
                renderInfo.set("pcm16TotalSamples", json::Value::integer(total));
                renderInfo.set("pcm16ClippedPercent", json::Value::number(100.0 * double(clipped) / std::max<int64_t>(1, total)));
                renderInfo.set("float32FilePeak", json::Value::number(fileMax));
                renderInfo.set("float32SamplesOverUnity", json::Value::integer(overUnity));
                renderInfo.set("autoNormalize", json::Value::boolean(false));
            }
        }
    }
    out.set("renderPeak", renderInfo);

    // 2) Proyecto stress 50 pistas / 300 clips / 20.000 notas: BlockRenderer::init.
    Project stress;
    stress.name = "Stress 20k";
    stress.tempoBpm = 120.0;
    stress.sampleRate = 48000;
    Id next = 1;
    int remaining = 20000;
    for (int t = 0; t < 50; ++t) {
        Track tr;
        tr.id = next++;
        tr.kind = TrackKind::Midi;
        tr.name = "Track " + std::to_string(t);
        tr.instrument = InstrumentRef{"dawai.piano", "Grand", "", "", {}};
        for (int c = 0; c < 6; ++c) {
            MidiClip clip;
            clip.id = next++;
            clip.name = "Clip";
            clip.startTick = c * 15360;
            clip.lengthTicks = 15360;
            int per = remaining / std::max(1, (50 - t) * 6 - c) + (remaining % std::max(1, (50 - t) * 6 - c) ? 1 : 0);
            per = std::min(per, remaining);
            for (int n = 0; n < per; ++n) {
                MidiNote note;
                note.id = next++;
                note.pitch = 48 + (n % 24);
                note.startTick = (n % 60) * 200;
                note.lengthTicks = 120;
                note.velocity = 80;
                clip.notes.push_back(note);
                --remaining;
            }
            tr.midiClips.push_back(std::move(clip));
            if (remaining <= 0) break;
        }
        stress.tracks.push_back(std::move(tr));
        if (remaining <= 0) break;
    }
    stress.nextId = next;
    json::Value stressInfo = json::Value::object();
    std::string b64;
    json::Value doc = projectToJson(stress);
    auto ts0 = std::chrono::steady_clock::now();
    const std::string serialized = json::stringify(doc);
    double serializeMs = msSince(ts0);
    double initMsTotal = 0.0;
    bool okInit = false;
    std::unique_ptr<BlockRenderer> br;
    for (int i = 0; i < 3; ++i) {
        auto r = std::make_unique<BlockRenderer>();
        std::string err;
        auto t0 = std::chrono::steady_clock::now();
        okInit = r->init(stress, 48000, 2, ".", err);
        initMsTotal += msSince(t0);
        if (i == 0) br = std::move(r);
        if (!okInit) break;
    }
    double blockMs = 0.0;
    if (okInit && br) {
        std::vector<float> buf(4096 * 2, 0.0f);
        br->seekSample(0);
        auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < 100; ++b) br->renderBlock(buf.data(), 4096, int64_t(b) * 4096);
        blockMs = msSince(t0);
    }
    stressInfo.set("tracks", json::Value::integer(static_cast<int64_t>(stress.tracks.size())));
    stressInfo.set("projectJsonBytes", json::Value::integer(static_cast<int64_t>(serialized.size())));
    stressInfo.set("projectSerializeMs", json::Value::number(serializeMs));
    stressInfo.set("blockRendererInitOk", json::Value::boolean(okInit));
    stressInfo.set("blockRendererInitAvgMs", json::Value::number(initMsTotal / 3.0));
    stressInfo.set("render100Blocks4096Ms", json::Value::number(blockMs));
    out.set("blockRenderer", stressInfo);
    std::cout << json::stringify(out, true) << "\n";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    return 0;
}
