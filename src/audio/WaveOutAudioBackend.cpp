#include "audio/WaveOutAudioBackend.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace isynth::audio {

namespace {

inline int16_t floatToPcm16(float sample) {
    if (!std::isfinite(sample)) {
        return 0;
    }
    const float clamped = std::max(-1.0f, std::min(sample, 1.0f));
    const long v = std::lround(clamped * 32767.0f);
    return static_cast<int16_t>(std::max(-32768L, std::min(v, 32767L)));
}

} // namespace

WaveOutAudioBackend::~WaveOutAudioBackend() {
    stop();
}

bool WaveOutAudioBackend::start(RenderStereoCallback callback,
                                uint32_t preferredSampleRate,
                                uint32_t preferredBufferFrames) {
    stop();
    const uint32_t reqFrames = sanitizeBufferFrames(preferredBufferFrames);
    requestedBufferFrames_.store(reqFrames, std::memory_order_release);
    bufferFrames_.store(0, std::memory_order_release);

    if (!callback) {
        return false;
    }

    const uint32_t targetRate = (preferredSampleRate >= 8000 && preferredSampleRate <= 192000)
                                    ? preferredSampleRate
                                    : 48000u;

    HANDLE readyEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!readyEvent || !stopEvent) {
        if (readyEvent) CloseHandle(readyEvent);
        if (stopEvent) CloseHandle(stopEvent);
        return false;
    }

    stopEvent_ = stopEvent;
    bool initSucceeded = false;

    workerThread_ = std::thread(
        &WaveOutAudioBackend::workerThreadProc,
        this,
        std::move(callback),
        targetRate,
        reqFrames,
        readyEvent,
        stopEvent,
        &initSucceeded);

    WaitForSingleObject(readyEvent, INFINITE);
    CloseHandle(readyEvent);

    if (!initSucceeded) {
        stop();
        return false;
    }
    return true;
}

void WaveOutAudioBackend::stop() {
    if (stopEvent_) {
        SetEvent(static_cast<HANDLE>(stopEvent_));
    }
    if (workerThread_.joinable()) {
        workerThread_.join();
    }
    if (stopEvent_) {
        CloseHandle(static_cast<HANDLE>(stopEvent_));
        stopEvent_ = nullptr;
    }
    bufferFrames_.store(0, std::memory_order_release);
    running_.store(false, std::memory_order_release);
}

uint32_t WaveOutAudioBackend::sampleRate() const {
    return sampleRate_.load(std::memory_order_acquire);
}

uint32_t WaveOutAudioBackend::bufferFrames() const {
    return bufferFrames_.load(std::memory_order_acquire);
}

uint32_t WaveOutAudioBackend::requestedBufferFrames() const {
    return requestedBufferFrames_.load(std::memory_order_acquire);
}

bool WaveOutAudioBackend::isRunning() const {
    return running_.load(std::memory_order_acquire);
}

std::string WaveOutAudioBackend::backendName() const {
    return "waveOut";
}

AudioSessionStatus WaveOutAudioBackend::sessionStatus() const {
    AudioSessionStatus status;
    status.isSharedMode = true;
    status.usesMultimediaEndpoint = true;
    return status;
}

void WaveOutAudioBackend::workerThreadProc(RenderStereoCallback callback,
                                           uint32_t sampleRateHz,
                                           uint32_t framesPerBuffer,
                                           void* readyEventHandle,
                                           void* stopEventHandle,
                                           bool* initSucceededOut) {
    HANDLE readyEvent = static_cast<HANDLE>(readyEventHandle);
    HANDLE stopEvent = static_cast<HANDLE>(stopEventHandle);
    HANDLE bufferDoneEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    const size_t bufferFramesCount = static_cast<size_t>(sanitizeBufferFrames(framesPerBuffer));

    HWAVEOUT hWaveOut = nullptr;
    bool signaledReady = false;
    auto signalReady = [&](bool ok) {
        if (!signaledReady) {
            *initSucceededOut = ok;
            running_.store(ok, std::memory_order_release);
            SetEvent(readyEvent);
            signaledReady = true;
        }
    };

    if (!bufferDoneEvent) {
        signalReady(false);
        return;
    }

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 2;
    wfx.nSamplesPerSec = sampleRateHz;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = static_cast<WORD>((wfx.nChannels * wfx.wBitsPerSample) / 8);
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;
    wfx.cbSize = 0;

    MMRESULT res = waveOutOpen(
        &hWaveOut,
        WAVE_MAPPER,
        &wfx,
        reinterpret_cast<DWORD_PTR>(bufferDoneEvent),
        0,
        CALLBACK_EVENT);
    if (res != MMSYSERR_NOERROR || !hWaveOut) {
        CloseHandle(bufferDoneEvent);
        signalReady(false);
        return;
    }

    sampleRate_.store(sampleRateHz, std::memory_order_release);
    bufferFrames_.store(static_cast<uint32_t>(bufferFramesCount), std::memory_order_release);

    std::array<std::vector<int16_t>, kNumBuffers> pcmBuffers;
    std::array<WAVEHDR, kNumBuffers> headers{};
    std::vector<float> floatBuffer(bufferFramesCount * 2, 0.0f);

    bool prepareOk = true;
    for (int i = 0; i < kNumBuffers; ++i) {
        pcmBuffers[static_cast<size_t>(i)].assign(bufferFramesCount * 2, 0);
        WAVEHDR& hdr = headers[static_cast<size_t>(i)];
        hdr.lpData = reinterpret_cast<LPSTR>(pcmBuffers[static_cast<size_t>(i)].data());
        hdr.dwBufferLength = static_cast<DWORD>(bufferFramesCount * 2 * sizeof(int16_t));
        hdr.dwFlags = 0;
        if (waveOutPrepareHeader(hWaveOut, &hdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
            prepareOk = false;
            break;
        }
    }

    if (!prepareOk) {
        for (int i = 0; i < kNumBuffers; ++i) {
            if (headers[static_cast<size_t>(i)].dwFlags & WHDR_PREPARED) {
                waveOutUnprepareHeader(hWaveOut, &headers[static_cast<size_t>(i)], sizeof(WAVEHDR));
            }
        }
        waveOutClose(hWaveOut);
        CloseHandle(bufferDoneEvent);
        bufferFrames_.store(0, std::memory_order_release);
        signalReady(false);
        return;
    }

    auto fillAndSubmit = [&](int idx) -> bool {
        WAVEHDR& hdr = headers[static_cast<size_t>(idx)];
        auto& pcm = pcmBuffers[static_cast<size_t>(idx)];
        std::fill(floatBuffer.begin(), floatBuffer.end(), 0.0f);
        callback(floatBuffer.data(), bufferFramesCount);
        for (size_t s = 0; s < bufferFramesCount * 2; ++s) {
            pcm[s] = floatToPcm16(floatBuffer[s]);
        }
        hdr.dwFlags &= ~WHDR_DONE;
        return waveOutWrite(hWaveOut, &hdr, sizeof(WAVEHDR)) == MMSYSERR_NOERROR;
    };

    // Prime all buffers before signaling ready
    for (int i = 0; i < kNumBuffers; ++i) {
        if (!fillAndSubmit(i)) {
            waveOutReset(hWaveOut);
            for (int j = 0; j < kNumBuffers; ++j) {
                waveOutUnprepareHeader(hWaveOut, &headers[static_cast<size_t>(j)], sizeof(WAVEHDR));
            }
            waveOutClose(hWaveOut);
            CloseHandle(bufferDoneEvent);
            bufferFrames_.store(0, std::memory_order_release);
            signalReady(false);
            return;
        }
    }

    signalReady(true);

    HANDLE waitHandles[2] = {stopEvent, bufferDoneEvent};
    while (true) {
        const DWORD waitResult = WaitForMultipleObjects(2, waitHandles, FALSE, 250);
        if (waitResult == WAIT_OBJECT_0) {
            break;
        }
        if (waitResult == WAIT_FAILED) {
            break;
        }
        if (WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) {
            break;
        }

        bool writeFailed = false;
        for (int i = 0; i < kNumBuffers; ++i) {
            if (headers[static_cast<size_t>(i)].dwFlags & WHDR_DONE) {
                if (!fillAndSubmit(i)) {
                    writeFailed = true;
                    break;
                }
            }
        }
        if (writeFailed) {
            break;
        }
    }

    running_.store(false, std::memory_order_release);
    bufferFrames_.store(0, std::memory_order_release);
    waveOutReset(hWaveOut);
    for (int i = 0; i < kNumBuffers; ++i) {
        if (headers[static_cast<size_t>(i)].dwFlags & WHDR_PREPARED) {
            waveOutUnprepareHeader(hWaveOut, &headers[static_cast<size_t>(i)], sizeof(WAVEHDR));
        }
    }
    waveOutClose(hWaveOut);
    CloseHandle(bufferDoneEvent);
}

} // namespace isynth::audio
