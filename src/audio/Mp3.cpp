#include "audio/Mp3.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mfapi.h>
#include <mftransform.h>
#include <mferror.h>
#include <wmcodecdsp.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

namespace daw::audio {
namespace fs = std::filesystem;
namespace {

template <typename T>
void safeRelease(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

std::string hrText(HRESULT hr) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(hr));
    return buf;
}

struct MfInit {
    bool ok = false;
    MfInit() { ok = SUCCEEDED(MFStartup(MF_VERSION)); }
    ~MfInit() { if (ok) MFShutdown(); }
};

bool writeAllAtomic(const std::string& path, const std::vector<unsigned char>& data, std::string& error) {
    fs::path target(path);
    fs::path tmp = target;
    tmp += ".tmp";
    {
        std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
        if (!o) { error = "no se puede escribir: " + tmp.string(); return false; }
        o.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        o.flush();
        if (!o) { error = "error escribiendo MP3 temporal"; return false; }
    }
    std::error_code ec;
    fs::rename(tmp, target, ec);
    if (ec) {
        fs::remove(target, ec);
        fs::rename(tmp, target, ec);
        if (ec) { error = "no se pudo publicar el MP3: " + ec.message(); fs::remove(tmp, ec); return false; }
    }
    return true;
}

} // namespace

bool encodeMp3File(const float* samples, int64_t frames, int channels, int sampleRate,
                   int bitrateKbps, const std::string& path, std::string& error,
                   const std::function<void(double)>* progress,
                   const std::atomic<bool>* cancelRequested) {
    if (channels != 1 && channels != 2) { error = "MP3: canales deben ser 1 o 2"; return false; }
    if (sampleRate < 16000 || sampleRate > 48000) { error = "MP3: sampleRate fuera de 16k..48k"; return false; }
    if (frames < 0) { error = "MP3: frames negativos"; return false; }

    MfInit mf;
    if (!mf.ok) { error = "MFStartup fallo"; return false; }

    // Enumerar MFTs de codificacion con salida MP3.
    MFT_REGISTER_TYPE_INFO outType{MFMediaType_Audio, MFAudioFormat_MP3};
    IMFActivate** acts = nullptr;
    UINT32 count = 0;
    HRESULT hr = MFTEnumEx(MFT_CATEGORY_AUDIO_ENCODER, MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT,
                           nullptr, &outType, &acts, &count);
    if (FAILED(hr) || count == 0 || !acts) {
        error = "sin codificador MP3 de Media Foundation en este Windows (" + hrText(hr) + ")";
        if (acts) { for (UINT32 i = 0; i < count; ++i) safeRelease(acts[i]); CoTaskMemFree(acts); }
        return false;
    }
    IMFTransform* transform = nullptr;
    hr = acts[0]->ActivateObject(__uuidof(IMFTransform), reinterpret_cast<void**>(&transform));
    for (UINT32 i = 0; i < count; ++i) safeRelease(acts[i]);
    CoTaskMemFree(acts);
    acts = nullptr;
    if (FAILED(hr) || !transform) {
        error = "no se pudo activar el codificador MP3 (" + hrText(hr) + ")";
        safeRelease(transform);
        return false;
    }
    auto fail = [&](const std::string& msg) {
        error = msg;
        safeRelease(transform);
        return false;
    };

    const UINT32 avgBytes = static_cast<UINT32>(bitrateKbps * 1000 / 8);
    // Tipo de salida: enumerar disponibles y elegir sr/canales compatibles.
    bool outSet = false;
    for (UINT32 idx = 0; idx < 64 && !outSet; ++idx) {
        IMFMediaType* mt = nullptr;
        hr = transform->GetOutputAvailableType(0, idx, &mt);
        if (hr != S_OK || !mt) break;
        UINT32 sr = 0, ch = 0;
        bool okSr = SUCCEEDED(mt->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sr));
        bool okCh = SUCCEEDED(mt->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch));
        if (okSr && okCh && static_cast<int>(sr) == sampleRate && static_cast<int>(ch) == channels) {
            mt->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, avgBytes);
            mt->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 1);
            hr = transform->SetOutputType(0, mt, 0);
            outSet = SUCCEEDED(hr);
        }
        safeRelease(mt);
    }
    if (!outSet) {
        // Construir el tipo manualmente con la tasa pedida.
        IMFMediaType* mt = nullptr;
        hr = MFCreateMediaType(&mt);
        if (FAILED(hr) || !mt) return fail("MFCreateMediaType (salida): " + hrText(hr));
        mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        mt->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_MP3);
        mt->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, static_cast<UINT32>(sampleRate));
        mt->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, static_cast<UINT32>(channels));
        mt->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, avgBytes);
        mt->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 1);
        hr = transform->SetOutputType(0, mt, 0);
        safeRelease(mt);
        if (FAILED(hr)) return fail("SetOutputType MP3: " + hrText(hr));
    }

    // Tipo de entrada PCM16.
    {
        IMFMediaType* mt = nullptr;
        hr = MFCreateMediaType(&mt);
        if (FAILED(hr) || !mt) return fail("MFCreateMediaType (entrada): " + hrText(hr));
        mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        mt->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        mt->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, static_cast<UINT32>(channels));
        mt->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, static_cast<UINT32>(sampleRate));
        mt->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        mt->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, static_cast<UINT32>(channels * 2));
        mt->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, static_cast<UINT32>(sampleRate * channels * 2));
        hr = transform->SetInputType(0, mt, 0);
        safeRelease(mt);
        if (FAILED(hr)) return fail("SetInputType PCM: " + hrText(hr));
    }

    // Info de salida para dimensionar buffers.
    MFT_OUTPUT_STREAM_INFO outInfo{};
    hr = transform->GetOutputStreamInfo(0, &outInfo);
    if (FAILED(hr)) return fail("GetOutputStreamInfo: " + hrText(hr));
    const UINT32 outSize = std::max<UINT32>(outInfo.cbSize, 8192);
    const UINT32 inChunkFrames = 4096;

    transform->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    std::vector<unsigned char> mp3;
    mp3.reserve(static_cast<size_t>(avgBytes * 2 + 65536));

    auto drainOutput = [&](bool final) -> bool {
        while (true) {
            IMFMediaBuffer* buffer = nullptr;
            hr = MFCreateMemoryBuffer(outSize, &buffer);
            if (FAILED(hr) || !buffer) { error = "MFCreateMemoryBuffer: " + hrText(hr); return false; }
            IMFSample* sample = nullptr;
            hr = MFCreateSample(&sample);
            if (FAILED(hr) || !sample) { safeRelease(buffer); error = "MFCreateSample: " + hrText(hr); return false; }
            sample->AddBuffer(buffer);
            safeRelease(buffer);
            MFT_OUTPUT_DATA_BUFFER outBuf{};
            outBuf.pSample = sample;
            DWORD status = 0;
            hr = transform->ProcessOutput(0, 1, &outBuf, &status);
            if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
                safeRelease(sample);
                if (final) return true;
                return true;
            }
            if (FAILED(hr)) {
                safeRelease(sample);
                error = "ProcessOutput: " + hrText(hr);
                return false;
            }
            IMFMediaBuffer* ob = nullptr;
            sample->GetBufferByIndex(0, &ob);
            if (ob) {
                BYTE* data = nullptr;
                DWORD len = 0;
                if (SUCCEEDED(ob->Lock(&data, nullptr, &len)) && data && len > 0)
                    mp3.insert(mp3.end(), data, data + len);
                if (data) ob->Unlock();
                safeRelease(ob);
            }
            safeRelease(outBuf.pEvents);
            safeRelease(sample);
            if (!final) {
                // Tras un buffer de salida, intentar vaciar más solo si hay
                // datos pendientes: lo indicará NEED_MORE_INPUT arriba.
                // Seguimos el bucle hasta agotar en modo final; en intermedio
                // paramos tras el primer buffer para no bloquear.
                return true;
            }
        }
    };

    int64_t done = 0;
    while (done < frames) {
        if (cancelRequested && cancelRequested->load(std::memory_order_relaxed)) {
            error = "cancelled";
            safeRelease(transform);
            return false;
        }
        int n = static_cast<int>(std::min<int64_t>(inChunkFrames, frames - done));
        const size_t byteCount = static_cast<size_t>(n) * static_cast<size_t>(channels) * 2;
        IMFMediaBuffer* buffer = nullptr;
        hr = MFCreateMemoryBuffer(static_cast<UINT32>(byteCount), &buffer);
        if (FAILED(hr) || !buffer) return fail("MFCreateMemoryBuffer (in): " + hrText(hr));
        BYTE* dst = nullptr;
        hr = buffer->Lock(&dst, nullptr, nullptr);
        if (FAILED(hr) || !dst) { safeRelease(buffer); return fail("Lock entrada: " + hrText(hr)); }
        int16_t* pcm = reinterpret_cast<int16_t*>(dst);
        for (int64_t i = 0; i < static_cast<int64_t>(n) * channels; ++i) {
            float s = samples[static_cast<size_t>(done) * static_cast<size_t>(channels) + static_cast<size_t>(i)];
            if (!std::isfinite(s)) s = 0;
            s = std::max(-1.0f, std::min(1.0f, s));
            pcm[i] = static_cast<int16_t>(std::lround(s * 32767.0f));
        }
        buffer->Unlock();
        buffer->SetCurrentLength(static_cast<DWORD>(byteCount));
        IMFSample* sample = nullptr;
        hr = MFCreateSample(&sample);
        if (FAILED(hr) || !sample) { safeRelease(buffer); return fail("MFCreateSample (in): " + hrText(hr)); }
        sample->AddBuffer(buffer);
        safeRelease(buffer);
        sample->SetSampleTime(done * 10000000LL / sampleRate);
        sample->SetSampleDuration(static_cast<LONGLONG>(n) * 10000000LL / sampleRate);
        hr = transform->ProcessInput(0, sample, 0);
        safeRelease(sample);
        if (FAILED(hr)) return fail("ProcessInput: " + hrText(hr));
        if (!drainOutput(false)) return fail(error);
        done += n;
        if (progress) (*progress)(frames > 0 ? static_cast<double>(done) / static_cast<double>(frames) : 1.0);
    }
    // Drenaje final.
    transform->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
    if (!drainOutput(true)) return fail(error);
    transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
    safeRelease(transform);

    if (mp3.empty()) { error = "el codificador no produjo datos MP3"; return false; }
    return writeAllAtomic(path, mp3, error);
}

} // namespace daw::audio
