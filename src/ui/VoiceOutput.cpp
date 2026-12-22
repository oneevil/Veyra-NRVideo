// SPDX-License-Identifier: GPL-3.0-only
#include "VoiceOutput.h"
#include "veyra/Log.h"
#include "veyra/sink/WasapiAudioSink.h"

#include <windows.h>
#include <objbase.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <wrl/client.h>

#include <algorithm>
#include <iterator>
#include <chrono>
#include <cmath>
#include <format>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace veyra::ui {
namespace {

constexpr size_t maxBufferedSamples = size_t(VoiceOutput::rate) * 90; // a bound, never reached in use
constexpr double duckDownMs = 120.0, duckUpMs = 450.0;   // how fast the player goes down and comes back
constexpr double holdMs = 350.0;                          // the player stays down this long after a line
constexpr auto lookEvery = std::chrono::milliseconds(1000);   // how often the output in use is checked
constexpr auto stalledAfter = std::chrono::milliseconds(3000); // silence from the device before it is reopened
constexpr float overlapGain = 0.8f;                       // the second lane against the main one

struct Stream {
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioRenderClient> render;
    UINT32 frames = 0;
    uint64_t generation = 0;
    std::wstring id;         // the endpoint opened
};

std::wstring endpointId(IMMDevice* device) {
    LPWSTR raw = nullptr;
    if (!device || FAILED(device->GetId(&raw)) || !raw) return {};
    std::wstring id = raw;
    CoTaskMemFree(raw);
    return id;
}

// The endpoint the voice should be heard on now: the one chosen in Veyra while it is there, else
// the Windows default. Empty: none at the moment.
std::wstring wantedEndpoint(IMMDeviceEnumerator* devices) {
    ComPtr<IMMDevice> device;
    const auto preferred = sink::preferredRenderEndpoint();
    DWORD state = 0;
    if (!preferred.empty() && SUCCEEDED(devices->GetDevice(preferred.c_str(), &device))
        && SUCCEEDED(device->GetState(&state)) && state == DEVICE_STATE_ACTIVE)
        return endpointId(device.Get());
    device.Reset();
    if (FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &device))) return {};
    return endpointId(device.Get());
}

bool open(Stream& stream, IMMDeviceEnumerator* devices, HANDLE event) {
    stream.generation = sink::renderEndpointGeneration();
    stream.id = wantedEndpoint(devices);
    if (stream.id.empty() || FAILED(devices->GetDevice(stream.id.c_str(), &stream.device))) return false;
    if (FAILED(stream.device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                       reinterpret_cast<void**>(stream.client.GetAddressOf())))) return false;
    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    format.nChannels = 1;
    format.nSamplesPerSec = VoiceOutput::rate;
    format.wBitsPerSample = 32;
    format.nBlockAlign = 4;
    format.nAvgBytesPerSec = VoiceOutput::rate * 4;
    // Windows converts the voice's mono 44.1 kHz to the device's own format.
    const HRESULT hr = stream.client->Initialize(AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
        REFERENCE_TIME(400000), 0, &format, nullptr); // 40 ms
    if (FAILED(hr)) {
        log::warn("voice", std::format("output Initialize hr=0x{:08X}", unsigned(hr)));
        return false;
    }
    return SUCCEEDED(stream.client->SetEventHandle(event))
        && SUCCEEDED(stream.client->GetBufferSize(&stream.frames))
        && SUCCEEDED(stream.client->GetService(IID_PPV_ARGS(&stream.render)))
        && SUCCEEDED(stream.client->Start());
}

} // namespace

VoiceOutput::VoiceOutput() : wake_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

VoiceOutput::~VoiceOutput() {
    stop();
    if (wake_) CloseHandle(static_cast<HANDLE>(wake_));
}

void VoiceOutput::start() {
    if (running_.exchange(true)) return;
    failed_ = false;
    ResetEvent(static_cast<HANDLE>(wake_));
    thread_ = std::thread([this] { run(); });
}

void VoiceOutput::stop() {
    if (!running_.exchange(false)) return;
    SetEvent(static_cast<HANDLE>(wake_));
    if (thread_.joinable()) thread_.join();
    clear();
    sink::setVoiceDuck(1.0f);
}

void VoiceOutput::push(const float* samples, size_t count, int lane) {
    lane = std::clamp(lane, 0, lanes - 1);
    std::lock_guard lock(mutex_);
    auto& pcm = pcm_[lane];
    if (pcm.size() + count > maxBufferedSamples) return;
    pcm.insert(pcm.end(), samples, samples + count);
}

void VoiceOutput::clear(int lane) {
    std::lock_guard lock(mutex_);
    for (int i = 0; i < lanes; ++i)
        if (lane < 0 || lane == i) pcm_[i].clear();
}

double VoiceOutput::bufferedSeconds(int lane) const {
    lane = std::clamp(lane, 0, lanes - 1);
    std::lock_guard lock(mutex_);
    return double(pcm_[lane].size()) / rate;
}

bool VoiceOutput::anyBuffered() const {
    std::lock_guard lock(mutex_);
    return std::any_of(std::begin(pcm_), std::end(pcm_), [](const auto& pcm) { return !pcm.empty(); });
}

bool VoiceOutput::take(float* out, size_t count) {
    std::lock_guard lock(mutex_);
    std::fill(out, out + count, 0.0f);
    bool any = false;
    for (int lane = 0; lane < lanes; ++lane) {
        auto& pcm = pcm_[lane];
        const size_t have = std::min(count, pcm.size());
        // The line said over another is a little quieter, so that the main one stays clear.
        const float gain = lane == 0 ? 1.0f : overlapGain;
        for (size_t i = 0; i < have; ++i) out[i] += pcm[i] * gain;
        pcm.erase(pcm.begin(), pcm.begin() + std::ptrdiff_t(have));
        any = any || have > 0;
    }
    return any;
}

void VoiceOutput::run() {
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    const HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    const HANDLE waits[2]{static_cast<HANDLE>(wake_), event};
    using clock = std::chrono::steady_clock;
    auto lastSound = clock::time_point{};
    auto lastStep = clock::now();
    float duck = 1.0f;
    std::vector<float> block;
    int failures = 0;
    ComPtr<IMMDeviceEnumerator> devices;
    while (running_) {
        Stream stream;
        if (!devices) CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices));
        if (!devices || !open(stream, devices.Get(), event)) {
            if (++failures == 5) {
                failed_ = true;
                log::warn("voice", "cannot open the audio output for the voice");
            }
            if (WaitForSingleObject(static_cast<HANDLE>(wake_), 1000) == WAIT_OBJECT_0) break;
            continue;
        }
        failures = 0;
        failed_ = false;
        log::info("voice", std::format("output opened buffer={} frames", stream.frames));
        auto lastAsked = clock::now(), lastLook = lastAsked;
        while (running_) {
            const DWORD woke = WaitForMultipleObjects(2, waits, FALSE, 200);
            if (woke == WAIT_OBJECT_0) break;
            const auto wokeAt = clock::now();
            if (woke == WAIT_OBJECT_0 + 1) lastAsked = wokeAt;
            // An output that went away without an error simply stops asking for sound.
            if (wokeAt - lastAsked > stalledAfter) {
                log::warn("voice", "the output stopped asking for sound; opening it again");
                break;
            }
            // Headphones or speakers connected, unplugged or made the default: what is still to be
            // said goes on there (the buffer is kept).
            if (wokeAt - lastLook > lookEvery) {
                lastLook = wokeAt;
                if (const auto now = wantedEndpoint(devices.Get()); !now.empty() && now != stream.id) {
                    log::info("voice", "the output changed; the voice follows it");
                    break;
                }
            }
            // The output chosen in Veyra changed: follow it, as the player's renderer does.
            if (stream.generation != sink::renderEndpointGeneration()) break;
            UINT32 padding = 0;
            if (FAILED(stream.client->GetCurrentPadding(&padding))) break; // device lost: reopen
            const UINT32 room = stream.frames - std::min(padding, stream.frames);
            if (room) {
                BYTE* data = nullptr;
                if (FAILED(stream.render->GetBuffer(room, &data))) break;
                block.resize(room);
                if (take(block.data(), room)) lastSound = clock::now();
                const float volume = std::clamp(volume_.load(), 0.0f, 2.0f);
                auto* out = reinterpret_cast<float*>(data);
                for (UINT32 i = 0; i < room; ++i) out[i] = std::clamp(block[i] * volume, -1.0f, 1.0f);
                if (FAILED(stream.render->ReleaseBuffer(room, 0))) break;
            }
            // The player goes down while the voice speaks and comes back a moment after.
            const auto now = clock::now();
            const double stepMs = std::chrono::duration<double, std::milli>(now - lastStep).count();
            lastStep = now;
            const bool speaking = anyBuffered() ||
                std::chrono::duration<double, std::milli>(now - lastSound).count() < holdMs;
            const float wanted = speaking ? std::clamp(duck_.load(), 0.0f, 1.0f) : 1.0f;
            const float step = float(stepMs / (wanted < duck ? duckDownMs : duckUpMs));
            const float next = wanted < duck ? std::max(wanted, duck - step) : std::min(wanted, duck + step);
            if (next != duck) {
                duck = next;
                sink::setVoiceDuck(duck);
            }
        }
        if (stream.client) stream.client->Stop();
    }
    sink::setVoiceDuck(1.0f);
    devices.Reset(); // before COM is left
    CloseHandle(event);
    if (com) CoUninitialize();
}

}
