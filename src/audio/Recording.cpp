#include "audio/Recording.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <propvarutil.h>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "avrt.lib")
#pragma comment(lib, "uuid.lib")

namespace daw::audio {
namespace fs = std::filesystem;

// ---------------- SampleRing ----------------
int64_t SampleRing::push(const float* interleaved, int64_t frames) {
    if (frames <= 0 || capacityFrames_ <= 0) return 0;
    int64_t head = head_.load(std::memory_order_relaxed);
    int64_t tail = tail_.load(std::memory_order_acquire);
    int64_t avail = capacityFrames_ - (head - tail);
    int64_t toWrite = std::min(frames, avail);
    if (toWrite < frames) dropped_.fetch_add(frames - toWrite, std::memory_order_relaxed);
    for (int64_t i = 0; i < toWrite; ++i) {
        int64_t idx = (head + i) % capacityFrames_;
        for (int c = 0; c < channels_; ++c)
            buf_[static_cast<size_t>(idx) * static_cast<size_t>(channels_) + static_cast<size_t>(c)] =
                interleaved[static_cast<size_t>(i) * static_cast<size_t>(channels_) + static_cast<size_t>(c)];
    }
    head_.store(head + toWrite, std::memory_order_release);
    return frames - toWrite;
}

int64_t SampleRing::read(float* dst, int64_t frames, int dstChannels) {
    int64_t head = head_.load(std::memory_order_acquire);
    int64_t tail = tail_.load(std::memory_order_relaxed);
    int64_t avail = head - tail;
    int64_t n = std::min(frames, avail);
    for (int64_t i = 0; i < n; ++i) {
        int64_t idx = (tail + i) % capacityFrames_;
        const float* src = &buf_[static_cast<size_t>(idx) * static_cast<size_t>(channels_)];
        float* d = dst + static_cast<size_t>(i) * static_cast<size_t>(dstChannels);
        if (dstChannels == 1) {
            d[0] = src[0];
        } else {
            d[0] = src[0];
            d[1] = channels_ >= 2 ? src[1] : src[0];
        }
    }
    for (int64_t i = n; i < frames; ++i) {
        float* d = dst + static_cast<size_t>(i) * static_cast<size_t>(dstChannels);
        for (int c = 0; c < dstChannels; ++c) d[c] = 0.0f;
    }
    tail_.store(tail + n, std::memory_order_release);
    return n;
}

// ---------------- Dispositivos ----------------
namespace {

struct ComInit {
    HRESULT hr = S_OK;
    ComInit() { hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED); }
    ~ComInit() { if (SUCCEEDED(hr)) CoUninitialize(); }
};
template <typename T>
void safeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }
std::string hrText(HRESULT hr) {
    char b[64];
    std::snprintf(b, sizeof(b), "0x%08lX", static_cast<unsigned long>(hr));
    return b;
}
std::string wideToUtf8(const wchar_t* w) {
    if (!w) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return "";
    std::string s(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), len, nullptr, nullptr);
    return s;
}
struct DevFull { std::string id; std::string name; };
std::vector<DevFull> listCaptureDevices() {
    std::vector<DevFull> out;
    ComInit com;
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) || !en)
        return out;
    IMMDeviceCollection* coll = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &coll)) && coll) {
        UINT count = 0;
        coll->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* dev = nullptr;
            if (FAILED(coll->Item(i, &dev)) || !dev) continue;
            DevFull d;
            LPWSTR wid = nullptr;
            dev->GetId(&wid);
            if (wid) { d.id = wideToUtf8(wid); CoTaskMemFree(wid); }
            d.name = "Entrada " + std::to_string(i + 1);
            IPropertyStore* store = nullptr;
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &store)) && store) {
                PROPVARIANT pv; PropVariantInit(&pv);
                if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal)
                    d.name = wideToUtf8(pv.pwszVal);
                PropVariantClear(&pv);
                safeRelease(store);
            }
            out.push_back(std::move(d));
            safeRelease(dev);
        }
        safeRelease(coll);
    }
    safeRelease(en);
    return out;
}

void writeU16(std::ostream& o, uint16_t v) {
    unsigned char b[2] = {static_cast<unsigned char>(v), static_cast<unsigned char>(v >> 8)};
    o.write(reinterpret_cast<char*>(b), 2);
}
void writeU32(std::ostream& o, uint32_t v) {
    unsigned char b[4] = {static_cast<unsigned char>(v), static_cast<unsigned char>(v >> 8),
                          static_cast<unsigned char>(v >> 16), static_cast<unsigned char>(v >> 24)};
    o.write(reinterpret_cast<char*>(b), 4);
}
void patchU32At(std::ofstream& o, std::streampos pos, uint32_t v) {
    o.seekp(pos);
    writeU32(o, v);
    o.seekp(0, std::ios::end);
}

} // namespace

std::vector<InputDeviceInfo> enumerateInputDevices(const std::string&) {
    std::vector<InputDeviceInfo> out;
    auto devs = listCaptureDevices();
    for (size_t i = 0; i < devs.size(); ++i) out.push_back(InputDeviceInfo{static_cast<int>(i), devs[i].name});
    return out;
}

// ---------------- RecordingEngine ----------------
RecordingEngine::RecordingEngine() = default;
RecordingEngine::~RecordingEngine() { cancel(); }

bool RecordingEngine::start(int deviceIndex, int channelsOut, const std::string& tempWavPath, std::string& error) {
    if (running_.load()) { error = "ya hay una grabación en curso"; return false; }
    if (channelsOut != 1 && channelsOut != 2) { error = "channelsOut debe ser 1 o 2"; return false; }
    auto devs = listCaptureDevices();
    if (deviceIndex >= static_cast<int>(devs.size())) {
        error = "deviceIndex fuera de rango (hay " + std::to_string(devs.size()) + " entradas)";
        return false;
    }
    inputDeviceId_ = (deviceIndex >= 0 && !devs.empty()) ? devs[static_cast<size_t>(deviceIndex)].id : "";
    {
        std::lock_guard<std::mutex> lk(mutex_);
        deviceName_ = (deviceIndex >= 0 && !devs.empty()) ? devs[static_cast<size_t>(deviceIndex)].name : "entrada por defecto";
        lastError_.clear();
    }
    tempPath_ = tempWavPath;
    channelsOut_.store(channelsOut);
    framesWritten_.store(0);
    stopRequested_.store(false);
    running_.store(true);
    captureThread_ = std::thread([this, deviceIndex]() { captureThreadMain(deviceIndex); });
    writerThread_ = std::thread([this]() { writerThreadMain(); });
    // Esperar hasta 3 s a que el formato esté listo o falle.
    for (int i = 0; i < 300; ++i) {
        if (sampleRate_.load() > 0) return true;
        std::string e = lastError();
        if (!running_.load() || !e.empty()) {
            stopRequested_.store(true);
            if (captureEventHandle_) SetEvent(reinterpret_cast<HANDLE>(captureEventHandle_));
            if (captureThread_.joinable()) captureThread_.join();
            if (writerThread_.joinable()) writerThread_.join();
            error = e.empty() ? "la captura no arrancó" : e;
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    cancel();
    error = "timeout esperando el dispositivo de entrada";
    return false;
}

bool RecordingEngine::stop(int64_t& framesWritten, std::string& error) {
    if (!running_.load() && !captureThread_.joinable()) { error = "no hay grabación en curso"; return false; }
    stopRequested_.store(true);
    if (captureEventHandle_) SetEvent(reinterpret_cast<HANDLE>(captureEventHandle_));
    if (captureThread_.joinable()) captureThread_.join();
    if (writerThread_.joinable()) writerThread_.join();
    running_.store(false);
    framesWritten = framesWritten_.load();
    std::string e = lastError();
    ring_.reset();
    if (!e.empty()) { error = e; return false; }
    return true;
}

void RecordingEngine::cancel() {
    if (running_.load() || captureThread_.joinable() || writerThread_.joinable()) {
        stopRequested_.store(true);
        if (captureEventHandle_) SetEvent(reinterpret_cast<HANDLE>(captureEventHandle_));
        if (captureThread_.joinable()) captureThread_.join();
        if (writerThread_.joinable()) writerThread_.join();
        running_.store(false);
    }
    std::error_code ec;
    if (!tempPath_.empty()) fs::remove(tempPath_, ec);
    ring_.reset();
}

void RecordingEngine::captureThreadMain(int deviceIndex) {
    (void)deviceIndex;
    DWORD taskIdx = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Audio", &taskIdx);
    ComInit com;
    auto fail = [&](const std::string& m) {
        setError(m);
        running_.store(false);
        if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
    };

    IMMDeviceEnumerator* en = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en));
    if (FAILED(hr) || !en) { fail("captura: sin MMDeviceEnumerator (" + hrText(hr) + ")"); return; }
    IMMDevice* device = nullptr;
    if (!inputDeviceId_.empty()) {
        int len = MultiByteToWideChar(CP_UTF8, 0, inputDeviceId_.c_str(), -1, nullptr, 0);
        std::wstring w(static_cast<size_t>(std::max(0, len - 1)), L'\0');
        if (len > 1) MultiByteToWideChar(CP_UTF8, 0, inputDeviceId_.c_str(), -1, w.data(), len);
        hr = en->GetDevice(w.c_str(), &device);
        if (FAILED(hr)) device = nullptr;
    }
    if (!device) {
        hr = en->GetDefaultAudioEndpoint(eCapture, eConsole, &device);
        if (FAILED(hr) || !device) {
            safeRelease(en);
            fail("captura: sin dispositivo de entrada (" + hrText(hr) + ")");
            return;
        }
    }
    IAudioClient* client = nullptr;
    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
    if (FAILED(hr) || !client) { safeRelease(device); safeRelease(en); fail("captura: Activate (" + hrText(hr) + ")"); return; }
    WAVEFORMATEX* mix = nullptr;
    hr = client->GetMixFormat(&mix);
    if (FAILED(hr) || !mix) { safeRelease(client); safeRelease(device); safeRelease(en); fail("captura: GetMixFormat (" + hrText(hr) + ")"); return; }
    const int ch = mix->nChannels;
    const int sr = mix->nSamplesPerSec;
    const int bits = mix->wBitsPerSample;
    bool isFloat = false;
    if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mix);
        isFloat = ext->SubFormat.Data1 == 3;
    } else if (mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) isFloat = true;
    CoTaskMemFree(mix);
    mix = nullptr;

    ring_ = std::make_shared<SampleRing>(static_cast<int64_t>(sr) * 10, std::max(1, ch));
    sampleRate_.store(sr);

    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    captureEventHandle_ = ev;
    hr = client->GetMixFormat(&mix);
    if (FAILED(hr) || !mix) { CloseHandle(ev); captureEventHandle_ = nullptr; safeRelease(client); safeRelease(device); safeRelease(en); fail("captura: GetMixFormat(2) (" + hrText(hr) + ")"); return; }
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 0, 0, mix, nullptr);
    CoTaskMemFree(mix);
    if (FAILED(hr)) { CloseHandle(ev); captureEventHandle_ = nullptr; safeRelease(client); safeRelease(device); safeRelease(en); fail("captura: Initialize (" + hrText(hr) + ")"); return; }
    hr = client->SetEventHandle(ev);
    if (FAILED(hr)) { CloseHandle(ev); captureEventHandle_ = nullptr; safeRelease(client); safeRelease(device); safeRelease(en); fail("captura: SetEventHandle (" + hrText(hr) + ")"); return; }
    IAudioCaptureClient* capture = nullptr;
    hr = client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&capture));
    if (FAILED(hr) || !capture) { CloseHandle(ev); captureEventHandle_ = nullptr; safeRelease(client); safeRelease(device); safeRelease(en); fail("captura: GetService IAudioCaptureClient (" + hrText(hr) + ")"); return; }
    hr = client->Start();
    if (FAILED(hr)) { CloseHandle(ev); captureEventHandle_ = nullptr; safeRelease(capture); safeRelease(client); safeRelease(device); safeRelease(en); fail("captura: Start (" + hrText(hr) + ")"); return; }

    std::vector<float> conv;
    conv.reserve(8192 * static_cast<size_t>(std::max(1, ch)));
    while (!stopRequested_.load(std::memory_order_acquire)) {
        WaitForSingleObject(ev, 100);
        UINT32 nextFrames = 0;
        hr = capture->GetNextPacketSize(&nextFrames);
        if (FAILED(hr)) { setError("captura: GetNextPacketSize (" + hrText(hr) + ")"); break; }
        while (nextFrames > 0) {
            BYTE* data = nullptr;
            UINT32 frameCount = 0;
            DWORD flags = 0;
            hr = capture->GetBuffer(&data, &frameCount, &flags, nullptr, nullptr);
            if (FAILED(hr)) { setError("captura: GetBuffer (" + hrText(hr) + ")"); nextFrames = 0; break; }
            if (frameCount > 0 && ring_) {
                conv.assign(static_cast<size_t>(frameCount) * static_cast<size_t>(std::max(1, ch)), 0.0f);
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                    // ceros ya
                } else if (isFloat) {
                    const float* src = reinterpret_cast<const float*>(data);
                    std::copy(src, src + static_cast<size_t>(frameCount) * static_cast<size_t>(ch), conv.begin());
                } else if (bits == 16) {
                    const int16_t* src = reinterpret_cast<const int16_t*>(data);
                    for (size_t i = 0; i < conv.size(); ++i) conv[i] = src[i] / 32768.0f;
                } else if (bits == 32) {
                    const int32_t* src = reinterpret_cast<const int32_t*>(data);
                    for (size_t i = 0; i < conv.size(); ++i) conv[i] = src[i] / 2147483648.0f;
                } else if (bits == 24) {
                    for (UINT32 i = 0; i < frameCount; ++i) {
                        for (int c = 0; c < ch; ++c) {
                            const unsigned char* p = data + (static_cast<size_t>(i) * ch + c) * 3;
                            int32_t v = static_cast<int32_t>(p[0]) | (static_cast<int32_t>(p[1]) << 8) | (static_cast<int32_t>(p[2]) << 16);
                            if (v & 0x800000) v -= 0x1000000;
                            conv[static_cast<size_t>(i) * ch + c] = v / 8388608.0f;
                        }
                    }
                }
                if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT))
                    ring_->push(conv.data(), frameCount);
                else
                    ring_->push(conv.data(), frameCount); // ceros: mantiene tiempo real
            }
            hr = capture->ReleaseBuffer(frameCount);
            if (FAILED(hr)) break;
            // ¿Quedan más paquetes?
            hr = capture->GetNextPacketSize(&nextFrames);
            if (FAILED(hr)) { nextFrames = 0; break; }
            if (stopRequested_.load()) break;
        }
    }
    client->Stop();
    CloseHandle(ev);
    captureEventHandle_ = nullptr;
    safeRelease(capture); safeRelease(client); safeRelease(device); safeRelease(en);
    if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
}

void RecordingEngine::writerThreadMain() {
    const int outCh = channelsOut_.load();
    std::ofstream o(tempPath_, std::ios::binary | std::ios::trunc);
    if (!o) { setError("no se puede crear el archivo temporal de grabación: " + tempPath_); running_.store(false); return; }
    // Esperar al formato (sampleRate) si la captura aún no lo fijó.
    for (int i = 0; i < 500 && sampleRate_.load() == 0; ++i) {
        if (stopRequested_.load()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const int sr = std::max(1, sampleRate_.load());
    o.write("RIFF", 4); writeU32(o, 36); o.write("WAVE", 4);
    o.write("fmt ", 4); writeU32(o, 16);
    writeU16(o, 1); writeU16(o, static_cast<uint16_t>(outCh));
    writeU32(o, static_cast<uint32_t>(sr));
    writeU32(o, static_cast<uint32_t>(sr * outCh * 2));
    writeU16(o, static_cast<uint16_t>(outCh * 2)); writeU16(o, 16);
    o.write("data", 4); writeU32(o, 0);

    std::vector<float> chunk(4096 * 2);
    std::vector<unsigned char> bytes;
    bytes.reserve(65536);
    int64_t totalFrames = 0;
    while (true) {
        bool stopping = stopRequested_.load(std::memory_order_acquire);
        int64_t avail = ring_ ? ring_->availableFrames() : 0;
        if (avail == 0) {
            if (stopping) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        int64_t n = std::min<int64_t>(4096, avail);
        ring_->read(chunk.data(), n, outCh);
        for (int64_t i = 0; i < n * outCh; ++i) {
            float s = std::max(-1.0f, std::min(1.0f, chunk[static_cast<size_t>(i)]));
            int16_t v = static_cast<int16_t>(std::lround(s * 32767.0f));
            uint16_t u = static_cast<uint16_t>(v);
            bytes.push_back(static_cast<unsigned char>(u));
            bytes.push_back(static_cast<unsigned char>(u >> 8));
        }
        if (bytes.size() >= 65536) {
            o.write(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            bytes.clear();
        }
        totalFrames += n;
        framesWritten_.store(totalFrames, std::memory_order_release);
    }
    if (!bytes.empty()) o.write(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    o.flush();
    const uint32_t dataBytes = static_cast<uint32_t>(totalFrames * outCh * 2);
    patchU32At(o, 4, 36 + dataBytes);
    patchU32At(o, 40, dataBytes);
    o.close();
    framesWritten_.store(totalFrames, std::memory_order_release);
}

} // namespace daw::audio
