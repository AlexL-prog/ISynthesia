#include "audio/WasapiAudioBackend.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <avrt.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace isynth::audio {

namespace {

// Dedicated EventContext GUID for internal test volume updates so async WASAPI
// OnSimpleVolumeChanged RPC notifications from sequential SetMasterVolume + SetMute
// calls cannot transiently overwrite the committed snapshot.
constexpr GUID kInternalVolumeEventContext = {
    0x9e7f4b2c, 0x1d64, 0x4a89, {0xb3, 0xc5, 0x72, 0xa8, 0xe4, 0x10, 0x9d, 0x31}
};

enum class SampleFormatKind {
    Unsupported,
    Float32,
    Pcm16,
    Pcm24Packed,
    Pcm24In32,
    Pcm32
};

SampleFormatKind detectSampleFormat(const WAVEFORMATEX* wfx) {
    if (!wfx) {
        return SampleFormatKind::Unsupported;
    }

    if (wfx->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && wfx->wBitsPerSample == 32) {
        return SampleFormatKind::Float32;
    }
    if (wfx->wFormatTag == WAVE_FORMAT_PCM) {
        if (wfx->wBitsPerSample == 16) {
            return SampleFormatKind::Pcm16;
        }
        if (wfx->wBitsPerSample == 24) {
            return SampleFormatKind::Pcm24Packed;
        }
        if (wfx->wBitsPerSample == 32) {
            return SampleFormatKind::Pcm32;
        }
    }
    if (wfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        wfx->cbSize >= (sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wfx);
        if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) && wfx->wBitsPerSample == 32) {
            return SampleFormatKind::Float32;
        }
        if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM)) {
            if (wfx->wBitsPerSample == 16) {
                return SampleFormatKind::Pcm16;
            }
            if (wfx->wBitsPerSample == 24) {
                return SampleFormatKind::Pcm24Packed;
            }
            if (wfx->wBitsPerSample == 32) {
                if (ext->Samples.wValidBitsPerSample == 24) {
                    return SampleFormatKind::Pcm24In32;
                }
                return SampleFormatKind::Pcm32;
            }
        }
    }
    return SampleFormatKind::Unsupported;
}

inline float clampSample(float s) {
    if (!std::isfinite(s)) {
        return 0.0f;
    }
    return std::max(-1.0f, std::min(s, 1.0f));
}

inline float clampUnit(float v) {
    if (!std::isfinite(v)) {
        return 1.0f;
    }
    return std::max(0.0f, std::min(v, 1.0f));
}

void writeConvertedFrames(BYTE* dest,
                          const float* stereoSrc,
                          UINT32 numFrames,
                          UINT16 numChannels,
                          SampleFormatKind kind) {
    if (!dest || !stereoSrc || numFrames == 0 || numChannels == 0) {
        return;
    }

    auto channelSample = [&](UINT32 frame, UINT16 ch) -> float {
        const float l = clampSample(stereoSrc[frame * 2]);
        const float r = clampSample(stereoSrc[frame * 2 + 1]);
        if (numChannels == 1) {
            return 0.5f * (l + r);
        }
        if (ch == 0) {
            return l;
        }
        if (ch == 1) {
            return r;
        }
        return 0.0f;
    };

    switch (kind) {
    case SampleFormatKind::Float32: {
        auto* out = reinterpret_cast<float*>(dest);
        for (UINT32 f = 0; f < numFrames; ++f) {
            for (UINT16 ch = 0; ch < numChannels; ++ch) {
                out[static_cast<size_t>(f) * numChannels + ch] = channelSample(f, ch);
            }
        }
        break;
    }
    case SampleFormatKind::Pcm16: {
        auto* out = reinterpret_cast<int16_t*>(dest);
        for (UINT32 f = 0; f < numFrames; ++f) {
            for (UINT16 ch = 0; ch < numChannels; ++ch) {
                const float s = channelSample(f, ch);
                const long v = std::lround(s * 32767.0f);
                out[static_cast<size_t>(f) * numChannels + ch] =
                    static_cast<int16_t>(std::max(-32768L, std::min(v, 32767L)));
            }
        }
        break;
    }
    case SampleFormatKind::Pcm24Packed: {
        BYTE* out = dest;
        for (UINT32 f = 0; f < numFrames; ++f) {
            for (UINT16 ch = 0; ch < numChannels; ++ch) {
                const float s = channelSample(f, ch);
                const long long scaled = std::llround(static_cast<double>(s) * 8388607.0);
                const int32_t clamped = static_cast<int32_t>(
                    std::max(-8388608LL, std::min(scaled, 8388607LL)));
                const uint32_t bits = static_cast<uint32_t>(clamped);
                out[0] = static_cast<BYTE>(bits & 0xFFu);
                out[1] = static_cast<BYTE>((bits >> 8) & 0xFFu);
                out[2] = static_cast<BYTE>((bits >> 16) & 0xFFu);
                out += 3;
            }
        }
        break;
    }
    case SampleFormatKind::Pcm24In32: {
        auto* out = reinterpret_cast<int32_t*>(dest);
        for (UINT32 f = 0; f < numFrames; ++f) {
            for (UINT16 ch = 0; ch < numChannels; ++ch) {
                const float s = channelSample(f, ch);
                const long long scaled = std::llround(static_cast<double>(s) * 8388607.0);
                const int32_t clamped = static_cast<int32_t>(
                    std::max(-8388608LL, std::min(scaled, 8388607LL)));
                out[static_cast<size_t>(f) * numChannels + ch] = clamped << 8;
            }
        }
        break;
    }
    case SampleFormatKind::Pcm32: {
        auto* out = reinterpret_cast<int32_t*>(dest);
        for (UINT32 f = 0; f < numFrames; ++f) {
            for (UINT16 ch = 0; ch < numChannels; ++ch) {
                const float s = channelSample(f, ch);
                const long long scaled = std::llround(static_cast<double>(s) * 2147483647.0);
                out[static_cast<size_t>(f) * numChannels + ch] = static_cast<int32_t>(
                    std::max(-2147483648LL, std::min(scaled, 2147483647LL)));
            }
        }
        break;
    }
    case SampleFormatKind::Unsupported:
        break;
    }
}

template <typename T>
void safeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

REFERENCE_TIME framesToReferenceTime(UINT32 frames, DWORD samplesPerSec) {
    if (samplesPerSec == 0) {
        return 0;
    }
    return static_cast<REFERENCE_TIME>(
        (10000000.0 * static_cast<double>(frames)) / static_cast<double>(samplesPerSec) + 0.5);
}

UINT32 selectSharedEnginePeriod(UINT32 requestedFrames,
                                UINT32 defaultPeriodInFrames,
                                UINT32 fundamentalPeriodInFrames,
                                UINT32 minPeriodInFrames,
                                UINT32 maxPeriodInFrames) {
    if (fundamentalPeriodInFrames == 0 || minPeriodInFrames == 0 || maxPeriodInFrames < minPeriodInFrames) {
        return defaultPeriodInFrames;
    }

    UINT32 firstValid =
        ((minPeriodInFrames + fundamentalPeriodInFrames - 1u) / fundamentalPeriodInFrames) *
        fundamentalPeriodInFrames;
    if (firstValid > maxPeriodInFrames) {
        firstValid = minPeriodInFrames;
    }

    UINT32 lastValid = (maxPeriodInFrames / fundamentalPeriodInFrames) * fundamentalPeriodInFrames;
    if (lastValid < firstValid) {
        lastValid = firstValid;
    }

    const UINT32 cap = (firstValid <= 512u) ? std::min(lastValid, 512u) : firstValid;
    if (requestedFrames <= firstValid) {
        return firstValid;
    }
    if (requestedFrames >= cap) {
        return cap;
    }

    UINT32 lower = (requestedFrames / fundamentalPeriodInFrames) * fundamentalPeriodInFrames;
    if (lower < firstValid) {
        lower = firstValid;
    }
    const UINT32 upper = lower + fundamentalPeriodInFrames;
    if (upper <= cap) {
        const UINT32 distLower = requestedFrames - lower;
        const UINT32 distUpper = upper - requestedFrames;
        return (distUpper < distLower) ? upper : lower;
    }
    return lower;
}

void applyMediaClientProperties(IAudioClient* audioClient) {
    if (!audioClient) {
        return;
    }
    IAudioClient2* audioClient2 = nullptr;
    if (SUCCEEDED(audioClient->QueryInterface(__uuidof(IAudioClient2),
                                              reinterpret_cast<void**>(&audioClient2))) &&
        audioClient2) {
        AudioClientProperties props{};
        props.cbSize = sizeof(AudioClientProperties);
        props.bIsOffload = FALSE;
        props.eCategory = AudioCategory_Media;
        props.Options = AUDCLNT_STREAMOPTIONS_NONE;
        (void)audioClient2->SetClientProperties(&props);
        safeRelease(audioClient2);
    }
}

bool tryInitializeAudioClient3(IAudioClient* audioClient,
                               const WAVEFORMATEX* mixFormat,
                               UINT32 requestedFrames,
                               bool useMediaProperties) {
    if (!audioClient || !mixFormat) {
        return false;
    }
    if (useMediaProperties) {
        applyMediaClientProperties(audioClient);
    }

    IAudioClient3* audioClient3 = nullptr;
    if (FAILED(audioClient->QueryInterface(__uuidof(IAudioClient3),
                                           reinterpret_cast<void**>(&audioClient3))) ||
        !audioClient3) {
        return false;
    }

    bool initialized = false;
    UINT32 defaultPeriodInFrames = 0;
    UINT32 fundamentalPeriodInFrames = 0;
    UINT32 minPeriodInFrames = 0;
    UINT32 maxPeriodInFrames = 0;
    HRESULT hr = audioClient3->GetSharedModeEnginePeriod(
        mixFormat,
        &defaultPeriodInFrames,
        &fundamentalPeriodInFrames,
        &minPeriodInFrames,
        &maxPeriodInFrames);
    if (SUCCEEDED(hr)) {
        const UINT32 chosenFrames = selectSharedEnginePeriod(
            requestedFrames,
            defaultPeriodInFrames,
            fundamentalPeriodInFrames,
            minPeriodInFrames,
            maxPeriodInFrames);
        if (chosenFrames > 0) {
            hr = audioClient3->InitializeSharedAudioStream(
                AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                chosenFrames,
                mixFormat,
                nullptr);
            if (SUCCEEDED(hr)) {
                initialized = true;
            }
        }
    }
    safeRelease(audioClient3);
    return initialized;
}

HRESULT initializeLegacyWithDuration(IMMDevice* device,
                                     IAudioClient*& audioClient,
                                     const WAVEFORMATEX* mixFormat,
                                     REFERENCE_TIME duration,
                                     bool useMediaProperties) {
    if (!device || !audioClient || !mixFormat) {
        return E_POINTER;
    }

    if (useMediaProperties) {
        applyMediaClientProperties(audioClient);
    }

    HRESULT hr = audioClient->Initialize(
        AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
        duration,
        0,
        mixFormat,
        nullptr);
    if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
        UINT32 alignedFrames = 0;
        if (SUCCEEDED(audioClient->GetBufferSize(&alignedFrames)) && alignedFrames > 0) {
            safeRelease(audioClient);
            hr = device->Activate(
                __uuidof(IAudioClient),
                CLSCTX_ALL,
                nullptr,
                reinterpret_cast<void**>(&audioClient));
            if (SUCCEEDED(hr) && audioClient) {
                if (useMediaProperties) {
                    applyMediaClientProperties(audioClient);
                }
                const REFERENCE_TIME alignedDuration =
                    framesToReferenceTime(alignedFrames, mixFormat->nSamplesPerSec);
                hr = audioClient->Initialize(
                    AUDCLNT_SHAREMODE_SHARED,
                    AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                    alignedDuration,
                    0,
                    mixFormat,
                    nullptr);
            }
        }
    }
    return hr;
}

bool tryInitializeLegacyClient(IMMDevice* device,
                               IAudioClient*& audioClient,
                               const WAVEFORMATEX* mixFormat,
                               UINT32 requestedFrames,
                               bool useMediaProperties) {
    if (!device || !mixFormat) {
        return false;
    }

    safeRelease(audioClient);
    HRESULT hr = device->Activate(
        __uuidof(IAudioClient),
        CLSCTX_ALL,
        nullptr,
        reinterpret_cast<void**>(&audioClient));
    if (FAILED(hr) || !audioClient) {
        return false;
    }

    REFERENCE_TIME defaultPeriod = 0;
    REFERENCE_TIME minPeriod = 0;
    audioClient->GetDevicePeriod(&defaultPeriod, &minPeriod);
    if (defaultPeriod <= 0) {
        defaultPeriod = 100000; // 10 ms fallback
    }

    const REFERENCE_TIME requestedDuration =
        framesToReferenceTime(requestedFrames, mixFormat->nSamplesPerSec);
    REFERENCE_TIME targetDuration =
        (minPeriod > 0) ? std::max(requestedDuration, minPeriod) : requestedDuration;
    if (targetDuration <= 0) {
        targetDuration = defaultPeriod;
    }

    hr = initializeLegacyWithDuration(
        device, audioClient, mixFormat, targetDuration, useMediaProperties);
    if (FAILED(hr) && targetDuration != defaultPeriod) {
        safeRelease(audioClient);
        hr = device->Activate(
            __uuidof(IAudioClient),
            CLSCTX_ALL,
            nullptr,
            reinterpret_cast<void**>(&audioClient));
        if (SUCCEEDED(hr) && audioClient) {
            hr = initializeLegacyWithDuration(
                device, audioClient, mixFormat, defaultPeriod, useMediaProperties);
        }
    }
    return SUCCEEDED(hr) && audioClient != nullptr;
}

} // namespace

struct WasapiComBridge {
    struct CallbackSharedState {
        std::mutex mutex;
        bool active = true;
        HANDLE reconnectEvent = nullptr;
        std::wstring activeEndpointId;
        WasapiAudioBackend* owner = nullptr;
    };

    class NotificationClient final : public IMMNotificationClient {
    public:
        explicit NotificationClient(std::shared_ptr<CallbackSharedState> state)
            : state_(std::move(state)) {}

        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
            if (!ppvObject) {
                return E_POINTER;
            }
            if (riid == IID_IUnknown || riid == __uuidof(IMMNotificationClient)) {
                *ppvObject = static_cast<IMMNotificationClient*>(this);
                AddRef();
                return S_OK;
            }
            *ppvObject = nullptr;
            return E_NOINTERFACE;
        }

        ULONG STDMETHODCALLTYPE AddRef() override {
            return static_cast<ULONG>(InterlockedIncrement(&refCount_));
        }

        ULONG STDMETHODCALLTYPE Release() override {
            const ULONG count = static_cast<ULONG>(InterlockedDecrement(&refCount_));
            if (count == 0) {
                delete this;
            }
            return count;
        }

        HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR pwstrDeviceId, DWORD dwNewState) override {
            if (!pwstrDeviceId || dwNewState == DEVICE_STATE_ACTIVE) {
                return S_OK;
            }
            std::lock_guard<std::mutex> lock(state_->mutex);
            if (!state_->active || !state_->reconnectEvent || state_->activeEndpointId.empty()) {
                return S_OK;
            }
            if (_wcsicmp(pwstrDeviceId, state_->activeEndpointId.c_str()) == 0) {
                SetEvent(state_->reconnectEvent);
            }
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR pwstrDeviceId) override {
            (void)pwstrDeviceId;
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR pwstrDeviceId) override {
            (void)pwstrDeviceId;
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow,
                                                         ERole role,
                                                         LPCWSTR pwstrDefaultDeviceId) override {
            if (flow != eRender || role != eMultimedia) {
                return S_OK;
            }
            std::lock_guard<std::mutex> lock(state_->mutex);
            if (!state_->active || !state_->reconnectEvent) {
                return S_OK;
            }
            const bool differs = (pwstrDefaultDeviceId == nullptr)
                                     ? !state_->activeEndpointId.empty()
                                     : (state_->activeEndpointId.empty() ||
                                        _wcsicmp(pwstrDefaultDeviceId, state_->activeEndpointId.c_str()) != 0);
            if (differs) {
                SetEvent(state_->reconnectEvent);
            }
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR pwstrDeviceId,
                                                         const PROPERTYKEY key) override {
            (void)pwstrDeviceId;
            (void)key;
            return S_OK;
        }

    private:
        ~NotificationClient() = default;
        LONG refCount_{1};
        std::shared_ptr<CallbackSharedState> state_;
    };

    class AudioSessionEvents final : public IAudioSessionEvents {
    public:
        explicit AudioSessionEvents(std::shared_ptr<CallbackSharedState> state)
            : state_(std::move(state)) {}

        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
            if (!ppvObject) {
                return E_POINTER;
            }
            if (riid == IID_IUnknown || riid == __uuidof(IAudioSessionEvents)) {
                *ppvObject = static_cast<IAudioSessionEvents*>(this);
                AddRef();
                return S_OK;
            }
            *ppvObject = nullptr;
            return E_NOINTERFACE;
        }

        ULONG STDMETHODCALLTYPE AddRef() override {
            return static_cast<ULONG>(InterlockedIncrement(&refCount_));
        }

        ULONG STDMETHODCALLTYPE Release() override {
            const ULONG count = static_cast<ULONG>(InterlockedDecrement(&refCount_));
            if (count == 0) {
                delete this;
            }
            return count;
        }

        HRESULT STDMETHODCALLTYPE OnDisplayNameChanged(LPCWSTR NewDisplayName,
                                                       LPCGUID EventContext) override {
            (void)NewDisplayName;
            (void)EventContext;
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnIconPathChanged(LPCWSTR NewIconPath,
                                                    LPCGUID EventContext) override {
            (void)NewIconPath;
            (void)EventContext;
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnSimpleVolumeChanged(float NewVolume,
                                                        BOOL NewMute,
                                                        LPCGUID EventContext) override {
            if (EventContext != nullptr &&
                InlineIsEqualGUID(*EventContext, kInternalVolumeEventContext)) {
                return S_OK;
            }
            std::lock_guard<std::mutex> lock(state_->mutex);
            if (!state_->active || !state_->owner) {
                return S_OK;
            }
            state_->owner->updateSessionVolumeSnapshot(NewVolume, NewMute != FALSE);
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnChannelVolumeChanged(DWORD ChannelCount,
                                                         float NewChannelVolumeArray[],
                                                         DWORD ChangedChannel,
                                                         LPCGUID EventContext) override {
            (void)ChannelCount;
            (void)NewChannelVolumeArray;
            (void)ChangedChannel;
            (void)EventContext;
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnGroupingParamChanged(LPCGUID NewGroupingParam,
                                                         LPCGUID EventContext) override {
            (void)NewGroupingParam;
            (void)EventContext;
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnStateChanged(AudioSessionState NewState) override {
            (void)NewState;
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnSessionDisconnected(
            AudioSessionDisconnectReason DisconnectReason) override {
            (void)DisconnectReason;
            std::lock_guard<std::mutex> lock(state_->mutex);
            if (!state_->active || !state_->reconnectEvent) {
                return S_OK;
            }
            SetEvent(state_->reconnectEvent);
            return S_OK;
        }

    private:
        ~AudioSessionEvents() = default;
        LONG refCount_{1};
        std::shared_ptr<CallbackSharedState> state_;
    };

    class EndpointVolumeCallback final : public IAudioEndpointVolumeCallback {
    public:
        explicit EndpointVolumeCallback(std::shared_ptr<CallbackSharedState> state)
            : state_(std::move(state)) {}

        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
            if (!ppvObject) {
                return E_POINTER;
            }
            if (riid == IID_IUnknown || riid == __uuidof(IAudioEndpointVolumeCallback)) {
                *ppvObject = static_cast<IAudioEndpointVolumeCallback*>(this);
                AddRef();
                return S_OK;
            }
            *ppvObject = nullptr;
            return E_NOINTERFACE;
        }

        ULONG STDMETHODCALLTYPE AddRef() override {
            return static_cast<ULONG>(InterlockedIncrement(&refCount_));
        }

        ULONG STDMETHODCALLTYPE Release() override {
            const ULONG count = static_cast<ULONG>(InterlockedDecrement(&refCount_));
            if (count == 0) {
                delete this;
            }
            return count;
        }

        HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA pNotify) override {
            if (!pNotify) {
                return S_OK;
            }
            std::lock_guard<std::mutex> lock(state_->mutex);
            if (!state_->active || !state_->owner) {
                return S_OK;
            }
            state_->owner->updateEndpointVolumeSnapshot(pNotify->fMasterVolume,
                                                        pNotify->bMuted != FALSE);
            return S_OK;
        }

    private:
        ~EndpointVolumeCallback() = default;
        LONG refCount_{1};
        std::shared_ptr<CallbackSharedState> state_;
    };

    struct ActiveStream {
        IMMDevice* device = nullptr;
        IAudioClient* audioClient = nullptr;
        IAudioRenderClient* renderClient = nullptr;
        IAudioSessionControl* sessionControl = nullptr;
        ISimpleAudioVolume* simpleAudioVolume = nullptr;
        IAudioEndpointVolume* endpointVolume = nullptr;
        WAVEFORMATEX* mixFormat = nullptr;
        HANDLE audioEvent = nullptr;
        UINT32 bufferFrameCount = 0;
        SampleFormatKind formatKind = SampleFormatKind::Unsupported;
        std::wstring endpointId;
        bool usesMultimediaEndpoint = false;
        bool sessionEventsRegistered = false;
        bool endpointCallbackRegistered = false;
        bool started = false;
    };

    static void closeStream(ActiveStream& stream,
                            AudioSessionEvents* sessionEvents,
                            EndpointVolumeCallback* endpointCallback) {
        if (stream.started && stream.audioClient) {
            stream.audioClient->Stop();
            stream.started = false;
        }
        if (stream.sessionEventsRegistered && stream.sessionControl && sessionEvents) {
            stream.sessionControl->UnregisterAudioSessionNotification(sessionEvents);
            stream.sessionEventsRegistered = false;
        }
        if (stream.endpointCallbackRegistered && stream.endpointVolume && endpointCallback) {
            stream.endpointVolume->UnregisterControlChangeNotify(endpointCallback);
            stream.endpointCallbackRegistered = false;
        }
        if (stream.audioEvent) {
            CloseHandle(stream.audioEvent);
            stream.audioEvent = nullptr;
        }
        if (stream.mixFormat) {
            CoTaskMemFree(stream.mixFormat);
            stream.mixFormat = nullptr;
        }
        safeRelease(stream.endpointVolume);
        safeRelease(stream.simpleAudioVolume);
        safeRelease(stream.sessionControl);
        safeRelease(stream.renderClient);
        safeRelease(stream.audioClient);
        safeRelease(stream.device);
        stream.bufferFrameCount = 0;
        stream.formatKind = SampleFormatKind::Unsupported;
        stream.endpointId.clear();
        stream.usesMultimediaEndpoint = false;
    }

    static bool openStream(IMMDeviceEnumerator* enumerator,
                           UINT32 requestedFrames,
                           HANDLE reconnectEvent,
                           const std::shared_ptr<CallbackSharedState>& cbState,
                           AudioSessionEvents* sessionEvents,
                           EndpointVolumeCallback* endpointCallback,
                           ActiveStream& stream,
                           AudioSessionStatus& outStatus) {
        outStatus = AudioSessionStatus{};

        HRESULT hr = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &stream.device);
        if (SUCCEEDED(hr) && stream.device) {
            stream.usesMultimediaEndpoint = true;
        } else {
            safeRelease(stream.device);
            hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &stream.device);
            if (FAILED(hr) || !stream.device) {
                return false;
            }
            stream.usesMultimediaEndpoint = false;
        }

        LPWSTR rawDeviceId = nullptr;
        if (SUCCEEDED(stream.device->GetId(&rawDeviceId)) && rawDeviceId) {
            stream.endpointId = rawDeviceId;
            CoTaskMemFree(rawDeviceId);
            rawDeviceId = nullptr;
        }

        {
            std::lock_guard<std::mutex> lock(cbState->mutex);
            cbState->activeEndpointId = stream.endpointId;
            if (reconnectEvent) {
                ResetEvent(reconnectEvent);
            }
        }

        hr = stream.device->Activate(
            __uuidof(IAudioClient),
            CLSCTX_ALL,
            nullptr,
            reinterpret_cast<void**>(&stream.audioClient));
        if (FAILED(hr) || !stream.audioClient) {
            closeStream(stream, sessionEvents, endpointCallback);
            return false;
        }

        hr = stream.audioClient->GetMixFormat(&stream.mixFormat);
        if (FAILED(hr) || !stream.mixFormat) {
            closeStream(stream, sessionEvents, endpointCallback);
            return false;
        }

        stream.formatKind = detectSampleFormat(stream.mixFormat);
        if (stream.formatKind == SampleFormatKind::Unsupported || stream.mixFormat->nChannels == 0) {
            closeStream(stream, sessionEvents, endpointCallback);
            return false;
        }

        bool initialized = tryInitializeAudioClient3(
            stream.audioClient, stream.mixFormat, requestedFrames, true);
        if (!initialized) {
            initialized = tryInitializeLegacyClient(
                stream.device, stream.audioClient, stream.mixFormat, requestedFrames, true);
        }
        if (!initialized) {
            safeRelease(stream.audioClient);
            hr = stream.device->Activate(
                __uuidof(IAudioClient),
                CLSCTX_ALL,
                nullptr,
                reinterpret_cast<void**>(&stream.audioClient));
            if (SUCCEEDED(hr) && stream.audioClient) {
                initialized = tryInitializeAudioClient3(
                    stream.audioClient, stream.mixFormat, requestedFrames, false);
            }
        }
        if (!initialized) {
            initialized = tryInitializeLegacyClient(
                stream.device, stream.audioClient, stream.mixFormat, requestedFrames, false);
        }
        if (!initialized || !stream.audioClient) {
            closeStream(stream, sessionEvents, endpointCallback);
            return false;
        }

        stream.audioEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!stream.audioEvent) {
            closeStream(stream, sessionEvents, endpointCallback);
            return false;
        }

        hr = stream.audioClient->SetEventHandle(stream.audioEvent);
        if (FAILED(hr)) {
            closeStream(stream, sessionEvents, endpointCallback);
            return false;
        }

        hr = stream.audioClient->GetBufferSize(&stream.bufferFrameCount);
        if (FAILED(hr) || stream.bufferFrameCount == 0) {
            closeStream(stream, sessionEvents, endpointCallback);
            return false;
        }

        hr = stream.audioClient->GetService(
            __uuidof(IAudioRenderClient),
            reinterpret_cast<void**>(&stream.renderClient));
        if (FAILED(hr) || !stream.renderClient) {
            closeStream(stream, sessionEvents, endpointCallback);
            return false;
        }

        outStatus.isSharedMode = true;
        outStatus.usesMultimediaEndpoint = stream.usesMultimediaEndpoint;

        if (SUCCEEDED(stream.audioClient->GetService(
                __uuidof(IAudioSessionControl),
                reinterpret_cast<void**>(&stream.sessionControl))) &&
            stream.sessionControl) {
            LPWSTR existingName = nullptr;
            if (SUCCEEDED(stream.sessionControl->GetDisplayName(&existingName))) {
                const bool empty = (!existingName || existingName[0] == L'\0');
                if (existingName) {
                    CoTaskMemFree(existingName);
                }
                if (empty) {
                    (void)stream.sessionControl->SetDisplayName(L"\x0406Synthesia", nullptr);
                }
            }
            if (sessionEvents &&
                SUCCEEDED(stream.sessionControl->RegisterAudioSessionNotification(sessionEvents))) {
                stream.sessionEventsRegistered = true;
            }
        }

        if (SUCCEEDED(stream.audioClient->GetService(
                __uuidof(ISimpleAudioVolume),
                reinterpret_cast<void**>(&stream.simpleAudioVolume))) &&
            stream.simpleAudioVolume) {
            float sessionVol = 1.0f;
            BOOL sessionMuted = FALSE;
            if (SUCCEEDED(stream.simpleAudioVolume->GetMasterVolume(&sessionVol)) &&
                SUCCEEDED(stream.simpleAudioVolume->GetMute(&sessionMuted))) {
                outStatus.sessionVolumeAvailable = true;
                outStatus.sessionVolume = clampUnit(sessionVol);
                outStatus.sessionMuted = (sessionMuted != FALSE);
            }
        }

        if (SUCCEEDED(stream.device->Activate(
                __uuidof(IAudioEndpointVolume),
                CLSCTX_ALL,
                nullptr,
                reinterpret_cast<void**>(&stream.endpointVolume))) &&
            stream.endpointVolume) {
            float endpointVol = 1.0f;
            BOOL endpointMuted = FALSE;
            if (SUCCEEDED(stream.endpointVolume->GetMasterVolumeLevelScalar(&endpointVol)) &&
                SUCCEEDED(stream.endpointVolume->GetMute(&endpointMuted))) {
                outStatus.endpointVolumeAvailable = true;
                outStatus.endpointVolume = clampUnit(endpointVol);
                outStatus.endpointMuted = (endpointMuted != FALSE);
            }
            if (endpointCallback &&
                SUCCEEDED(stream.endpointVolume->RegisterControlChangeNotify(endpointCallback))) {
                stream.endpointCallbackRegistered = true;
            }
        }

        BYTE* initialData = nullptr;
        hr = stream.renderClient->GetBuffer(stream.bufferFrameCount, &initialData);
        if (FAILED(hr)) {
            closeStream(stream, sessionEvents, endpointCallback);
            return false;
        }
        stream.renderClient->ReleaseBuffer(stream.bufferFrameCount, AUDCLNT_BUFFERFLAGS_SILENT);

        hr = stream.audioClient->Start();
        if (FAILED(hr)) {
            closeStream(stream, sessionEvents, endpointCallback);
            return false;
        }
        stream.started = true;
        return true;
    }
};

WasapiAudioBackend::~WasapiAudioBackend() {
    stop();
}

bool WasapiAudioBackend::start(RenderStereoCallback callback,
                               uint32_t preferredSampleRate,
                               uint32_t preferredBufferFrames) {
    stop();
    const uint32_t reqFrames = sanitizeBufferFrames(preferredBufferFrames);
    requestedBufferFrames_.store(reqFrames, std::memory_order_release);
    bufferFrames_.store(0, std::memory_order_release);

    if (!callback) {
        return false;
    }

    HANDLE readyEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE testCmdEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!readyEvent || !stopEvent || !testCmdEvent) {
        if (readyEvent) CloseHandle(readyEvent);
        if (stopEvent) CloseHandle(stopEvent);
        if (testCmdEvent) CloseHandle(testCmdEvent);
        return false;
    }

    stopEvent_ = stopEvent;
    testCmdEvent_ = testCmdEvent;
    bool initSucceeded = false;

    workerThread_ = std::thread(
        &WasapiAudioBackend::workerThreadProc,
        this,
        std::move(callback),
        preferredSampleRate,
        reqFrames,
        readyEvent,
        stopEvent,
        testCmdEvent,
        &initSucceeded);

    WaitForSingleObject(readyEvent, INFINITE);
    CloseHandle(readyEvent);

    if (!initSucceeded) {
        stop();
        return false;
    }
    return true;
}

void WasapiAudioBackend::stop() {
    if (stopEvent_) {
        SetEvent(static_cast<HANDLE>(stopEvent_));
    }
    if (workerThread_.joinable()) {
        workerThread_.join();
    }
    if (testCmdEvent_) {
        CloseHandle(static_cast<HANDLE>(testCmdEvent_));
        testCmdEvent_ = nullptr;
    }
    if (stopEvent_) {
        CloseHandle(static_cast<HANDLE>(stopEvent_));
        stopEvent_ = nullptr;
    }
    bufferFrames_.store(0, std::memory_order_release);
    running_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(sessionMutex_);
        sessionStatus_ = AudioSessionStatus{};
    }
}

uint32_t WasapiAudioBackend::sampleRate() const {
    return sampleRate_.load(std::memory_order_acquire);
}

uint32_t WasapiAudioBackend::bufferFrames() const {
    return bufferFrames_.load(std::memory_order_acquire);
}

uint32_t WasapiAudioBackend::requestedBufferFrames() const {
    return requestedBufferFrames_.load(std::memory_order_acquire);
}

bool WasapiAudioBackend::isRunning() const {
    return running_.load(std::memory_order_acquire);
}

std::string WasapiAudioBackend::backendName() const {
    return "WASAPI";
}

void WasapiAudioBackend::setSampleRateChangedCallback(SampleRateChangedCallback callback) {
    std::lock_guard<std::mutex> lock(callbackMutex_);
    sampleRateChangedCallback_ = std::move(callback);
}

AudioSessionStatus WasapiAudioBackend::sessionStatus() const {
    std::lock_guard<std::mutex> lock(sessionMutex_);
    return sessionStatus_;
}

bool WasapiAudioBackend::setSessionVolumeForTest(float volumeScalar, bool muted) {
    std::lock_guard<std::mutex> callLock(testCmdCallMutex_);
    HANDLE doneEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!doneEvent) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(testCmdMutex_);
        if (!workerActive_ || !testCmdEvent_ || !running_.load(std::memory_order_acquire)) {
            CloseHandle(doneEvent);
            return false;
        }
        testCmdVolume_ = clampUnit(volumeScalar);
        testCmdMuted_ = muted;
        testCmdResult_ = false;
        testCmdPending_ = true;
        testCmdDoneEvent_ = doneEvent;
        SetEvent(static_cast<HANDLE>(testCmdEvent_));
    }

    WaitForSingleObject(doneEvent, INFINITE);

    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(testCmdMutex_);
        ok = testCmdResult_;
        if (testCmdDoneEvent_ == doneEvent) {
            testCmdDoneEvent_ = nullptr;
        }
    }
    CloseHandle(doneEvent);
    return ok;
}

void WasapiAudioBackend::updateSessionVolumeSnapshot(float volumeScalar, bool muted) {
    const float clamped = clampUnit(volumeScalar);
    std::lock_guard<std::mutex> lock(sessionMutex_);
    sessionStatus_.sessionVolumeAvailable = true;
    sessionStatus_.sessionVolume = clamped;
    sessionStatus_.sessionMuted = muted;
}

void WasapiAudioBackend::updateEndpointVolumeSnapshot(float volumeScalar, bool muted) {
    const float clamped = clampUnit(volumeScalar);
    std::lock_guard<std::mutex> lock(sessionMutex_);
    sessionStatus_.endpointVolumeAvailable = true;
    sessionStatus_.endpointVolume = clamped;
    sessionStatus_.endpointMuted = muted;
}

void WasapiAudioBackend::processPendingTestCommand(void* simpleAudioVolumePtr) {
    bool hasCmd = false;
    float vol = 1.0f;
    bool muted = false;
    {
        std::lock_guard<std::mutex> lock(testCmdMutex_);
        if (testCmdPending_) {
            hasCmd = true;
            vol = testCmdVolume_;
            muted = testCmdMuted_;
        }
    }
    if (!hasCmd) {
        return;
    }

    bool ok = false;
    auto* simpleVolume = static_cast<ISimpleAudioVolume*>(simpleAudioVolumePtr);
    if (simpleVolume) {
        const HRESULT hrVol = simpleVolume->SetMasterVolume(vol, &kInternalVolumeEventContext);
        const HRESULT hrMute = simpleVolume->SetMute(muted ? TRUE : FALSE, &kInternalVolumeEventContext);
        ok = SUCCEEDED(hrVol) && SUCCEEDED(hrMute);
        if (ok) {
            float actualVol = vol;
            BOOL actualMute = muted ? TRUE : FALSE;
            (void)simpleVolume->GetMasterVolume(&actualVol);
            (void)simpleVolume->GetMute(&actualMute);
            updateSessionVolumeSnapshot(actualVol, actualMute != FALSE);
        }
    }

    {
        std::lock_guard<std::mutex> lock(testCmdMutex_);
        testCmdResult_ = ok;
        testCmdPending_ = false;
        if (testCmdDoneEvent_) {
            SetEvent(static_cast<HANDLE>(testCmdDoneEvent_));
            testCmdDoneEvent_ = nullptr;
        }
    }
}

void WasapiAudioBackend::workerThreadProc(RenderStereoCallback callback,
                                          uint32_t preferredSampleRate,
                                          uint32_t requestedFrames,
                                          void* readyEventHandle,
                                          void* stopEventHandle,
                                          void* testCmdEventHandle,
                                          bool* initSucceededOut) {
    (void)preferredSampleRate;
    HANDLE readyEvent = static_cast<HANDLE>(readyEventHandle);
    HANDLE stopEvent = static_cast<HANDLE>(stopEventHandle);
    HANDLE testCmdEvent = static_cast<HANDLE>(testCmdEventHandle);

    DWORD mmcssTaskIndex = 0;
    HANDLE mmcssHandle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcssTaskIndex);
    if (!mmcssHandle) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    }

    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInitialized = SUCCEEDED(comHr);

    bool signaledReady = false;
    auto signalReady = [&](bool ok) {
        if (!signaledReady) {
            *initSucceededOut = ok;
            running_.store(ok, std::memory_order_release);
            SetEvent(readyEvent);
            signaledReady = true;
        }
    };

    HANDLE reconnectEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    IMMDeviceEnumerator* enumerator = nullptr;
    WasapiComBridge::NotificationClient* notificationClient = nullptr;
    WasapiComBridge::AudioSessionEvents* sessionEvents = nullptr;
    WasapiComBridge::EndpointVolumeCallback* endpointCallback = nullptr;
    bool notificationRegistered = false;
    std::shared_ptr<WasapiComBridge::CallbackSharedState> cbState;

    if (reconnectEvent) {
        HRESULT hr = CoCreateInstance(
            __uuidof(MMDeviceEnumerator),
            nullptr,
            CLSCTX_ALL,
            __uuidof(IMMDeviceEnumerator),
            reinterpret_cast<void**>(&enumerator));
        if (SUCCEEDED(hr) && enumerator) {
            cbState = std::make_shared<WasapiComBridge::CallbackSharedState>();
            cbState->active = true;
            cbState->reconnectEvent = reconnectEvent;
            cbState->owner = this;

            notificationClient = new WasapiComBridge::NotificationClient(cbState);
            sessionEvents = new WasapiComBridge::AudioSessionEvents(cbState);
            endpointCallback = new WasapiComBridge::EndpointVolumeCallback(cbState);

            if (SUCCEEDED(enumerator->RegisterEndpointNotificationCallback(notificationClient))) {
                notificationRegistered = true;
            }
        }
    }

    if (!reconnectEvent || !enumerator || !cbState) {
        signalReady(false);
    } else {
        std::vector<float> stereoBuffer;
        const UINT32 maxChunkFrames = std::max<UINT32>(1u, requestedFrames);
        bool stopRequested = false;

        while (!stopRequested) {
            if (WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) {
                break;
            }

            WasapiComBridge::ActiveStream stream;
            AudioSessionStatus initialStatus;
            bool opened = WasapiComBridge::openStream(
                enumerator,
                requestedFrames,
                reconnectEvent,
                cbState,
                sessionEvents,
                endpointCallback,
                stream,
                initialStatus);

            if (!opened && signaledReady) {
                // Brief retry in case Windows audio endpoint is mid-transition on device switch.
                if (WaitForSingleObject(stopEvent, 100) == WAIT_TIMEOUT) {
                    opened = WasapiComBridge::openStream(
                        enumerator,
                        requestedFrames,
                        reconnectEvent,
                        cbState,
                        sessionEvents,
                        endpointCallback,
                        stream,
                        initialStatus);
                } else {
                    stopRequested = true;
                }
            }

            if (!opened) {
                if (!signaledReady) {
                    signalReady(false);
                }
                break;
            }

            const uint32_t activeSampleRate = stream.mixFormat->nSamplesPerSec;
            sampleRate_.store(activeSampleRate, std::memory_order_release);
            bufferFrames_.store(stream.bufferFrameCount, std::memory_order_release);
            {
                std::lock_guard<std::mutex> lock(sessionMutex_);
                sessionStatus_ = initialStatus;
            }

            stereoBuffer.assign(static_cast<size_t>(stream.bufferFrameCount) * 2, 0.0f);

            if (!signaledReady) {
                {
                    std::lock_guard<std::mutex> lock(testCmdMutex_);
                    workerActive_ = true;
                }
                signalReady(true);
            } else {
                SampleRateChangedCallback srCb;
                {
                    std::lock_guard<std::mutex> lock(callbackMutex_);
                    srCb = sampleRateChangedCallback_;
                }
                if (srCb) {
                    srCb(activeSampleRate);
                }
            }

            processPendingTestCommand(stream.simpleAudioVolume);

            HANDLE waitHandles[4] = {stopEvent, stream.audioEvent, reconnectEvent, testCmdEvent};
            bool needReconnect = false;

            while (!stopRequested && !needReconnect) {
                const DWORD waitResult = WaitForMultipleObjects(4, waitHandles, FALSE, 500);
                if (waitResult == WAIT_OBJECT_0 || waitResult == WAIT_FAILED) {
                    stopRequested = true;
                    break;
                }
                if (WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) {
                    stopRequested = true;
                    break;
                }
                if (waitResult == WAIT_OBJECT_0 + 2) {
                    needReconnect = true;
                    break;
                }
                if (waitResult == WAIT_OBJECT_0 + 3) {
                    processPendingTestCommand(stream.simpleAudioVolume);
                    continue;
                }
                if (WaitForSingleObject(reconnectEvent, 0) == WAIT_OBJECT_0) {
                    needReconnect = true;
                    break;
                }

                UINT32 padding = 0;
                HRESULT hr = stream.audioClient->GetCurrentPadding(&padding);
                if (hr == AUDCLNT_E_DEVICE_INVALIDATED || FAILED(hr)) {
                    needReconnect = true;
                    break;
                }
                if (padding >= stream.bufferFrameCount) {
                    continue;
                }

                const UINT32 framesToWrite = stream.bufferFrameCount - padding;
                BYTE* renderData = nullptr;
                hr = stream.renderClient->GetBuffer(framesToWrite, &renderData);
                if (hr == AUDCLNT_E_DEVICE_INVALIDATED || FAILED(hr)) {
                    needReconnect = true;
                    break;
                }

                std::fill(stereoBuffer.begin(),
                          stereoBuffer.begin() + static_cast<size_t>(framesToWrite) * 2,
                          0.0f);
                UINT32 offset = 0;
                while (offset < framesToWrite) {
                    const UINT32 chunkFrames = std::min(maxChunkFrames, framesToWrite - offset);
                    callback(stereoBuffer.data() + static_cast<size_t>(offset) * 2,
                             static_cast<size_t>(chunkFrames));
                    offset += chunkFrames;
                }

                writeConvertedFrames(
                    renderData,
                    stereoBuffer.data(),
                    framesToWrite,
                    stream.mixFormat->nChannels,
                    stream.formatKind);

                hr = stream.renderClient->ReleaseBuffer(framesToWrite, 0);
                if (hr == AUDCLNT_E_DEVICE_INVALIDATED || FAILED(hr)) {
                    needReconnect = true;
                    break;
                }
            }

            WasapiComBridge::closeStream(stream, sessionEvents, endpointCallback);
        }
    }

    {
        std::lock_guard<std::mutex> lock(testCmdMutex_);
        workerActive_ = false;
        if (testCmdPending_) {
            testCmdResult_ = false;
            testCmdPending_ = false;
            if (testCmdDoneEvent_) {
                SetEvent(static_cast<HANDLE>(testCmdDoneEvent_));
                testCmdDoneEvent_ = nullptr;
            }
        }
    }

    running_.store(false, std::memory_order_release);
    bufferFrames_.store(0, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(sessionMutex_);
        sessionStatus_ = AudioSessionStatus{};
    }

    if (notificationRegistered && enumerator && notificationClient) {
        enumerator->UnregisterEndpointNotificationCallback(notificationClient);
        notificationRegistered = false;
    }

    if (cbState) {
        std::lock_guard<std::mutex> lock(cbState->mutex);
        cbState->active = false;
        cbState->reconnectEvent = nullptr;
        cbState->owner = nullptr;
        cbState->activeEndpointId.clear();
    }

    safeRelease(endpointCallback);
    safeRelease(sessionEvents);
    safeRelease(notificationClient);
    safeRelease(enumerator);

    if (reconnectEvent) {
        CloseHandle(reconnectEvent);
        reconnectEvent = nullptr;
    }

    if (mmcssHandle) {
        AvRevertMmThreadCharacteristics(mmcssHandle);
        mmcssHandle = nullptr;
    }
    if (comInitialized) {
        CoUninitialize();
    }
}

} // namespace isynth::audio
