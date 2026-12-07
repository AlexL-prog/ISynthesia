#include "app/AppController.h"

#include "audio/WasapiAudioBackend.h"
#include "audio/WaveOutAudioBackend.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <sstream>
#include <utility>
#include <vector>

namespace isynth::app {

namespace {

std::wstring toLowerWide(std::wstring s) {
    for (wchar_t& ch : s) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return s;
}

bool isSfzFile(const std::filesystem::path& p) {
    return toLowerWide(p.extension().wstring()) == L".sfz";
}

bool isRetunedSfz(const std::filesystem::path& p) {
    const std::wstring nameLower = toLowerWide(p.filename().wstring());
    return nameLower.find(L"retuned") != std::wstring::npos;
}

std::wstring findSfzInBaseDir(const std::filesystem::path& baseDir) {
    std::error_code ec;
    if (baseDir.empty() || !std::filesystem::exists(baseDir, ec) ||
        !std::filesystem::is_directory(baseDir, ec)) {
        return {};
    }

    static constexpr const wchar_t* kPreferredNames[] = {
        L"SalamanderGrandPianoV3.sfz",
        L"SalamanderGrandPiano-V3.sfz",
        L"SalamanderGrandPianoV3_44.1khz16bit.sfz"
    };

    for (const wchar_t* name : kPreferredNames) {
        const std::filesystem::path candidate = baseDir / name;
        if (std::filesystem::exists(candidate, ec) &&
            std::filesystem::is_regular_file(candidate, ec)) {
            return candidate.wstring();
        }
    }

    std::vector<std::filesystem::path> nonRetuned;
    std::vector<std::filesystem::path> subdirs;

    for (const auto& entry : std::filesystem::directory_iterator(baseDir, ec)) {
        if (ec) {
            break;
        }
        if (entry.is_regular_file(ec) && isSfzFile(entry.path()) && !isRetunedSfz(entry.path())) {
            nonRetuned.push_back(entry.path());
        } else if (entry.is_directory(ec)) {
            subdirs.push_back(entry.path());
        }
    }

    if (!nonRetuned.empty()) {
        std::sort(nonRetuned.begin(), nonRetuned.end());
        return nonRetuned.front().wstring();
    }

    std::sort(subdirs.begin(), subdirs.end());
    for (const auto& sub : subdirs) {
        for (const wchar_t* name : kPreferredNames) {
            const std::filesystem::path candidate = sub / name;
            if (std::filesystem::exists(candidate, ec) &&
                std::filesystem::is_regular_file(candidate, ec)) {
                return candidate.wstring();
            }
        }
        std::vector<std::filesystem::path> subNonRetuned;
        for (const auto& entry : std::filesystem::directory_iterator(sub, ec)) {
            if (ec) {
                break;
            }
            if (entry.is_regular_file(ec) && isSfzFile(entry.path()) && !isRetunedSfz(entry.path())) {
                subNonRetuned.push_back(entry.path());
            }
        }
        if (!subNonRetuned.empty()) {
            std::sort(subNonRetuned.begin(), subNonRetuned.end());
            return subNonRetuned.front().wstring();
        }
    }

    return {};
}

std::filesystem::path getExecutableDir() {
    std::wstring buf(512, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return {};
        }
        if (len < buf.size() - 1) {
            buf.resize(len);
            return std::filesystem::path(buf).parent_path();
        }
        if (buf.size() >= 32768) {
            return {};
        }
        buf.resize(buf.size() * 2);
    }
}

std::wstring getEnvVarWide(const wchar_t* name) {
    const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) {
        return {};
    }
    std::wstring val(needed, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, val.data(), needed);
    if (written == 0 || written >= needed) {
        return {};
    }
    val.resize(written);
    return val;
}

std::string utf8FilenameFromUtf8Path(const std::string& pathUtf8) {
    if (pathUtf8.empty()) {
        return {};
    }
    const size_t pos = pathUtf8.find_last_of("\\/");
    if (pos == std::string::npos) {
        return pathUtf8;
    }
    return pathUtf8.substr(pos + 1);
}

} // namespace

AppController::AppController(bool autoLoadInstrument)
    : pianoEngine_(48000.0f),
      keyboardController_([this](int midiNote, bool isNoteOn) {
          if (isNoteOn) {
              pianoEngine_.noteOn(midiNote, 0.85f);
              chordRecognizer_.noteOn(midiNote);
              if (practiceMode_) {
                  practiceSession_.onNoteOn(midiNote);
              }
          } else {
              pianoEngine_.noteOff(midiNote);
              chordRecognizer_.noteOff(midiNote);
              if (practiceMode_) {
                  practiceSession_.onNoteOff(midiNote);
              }
          }
      }) {
    resize(viewportWidth_, viewportHeight_);
    if (autoLoadInstrument) {
        loadDefaultInstrument();
    }
}

AppController::AppController(std::unique_ptr<dsp::ISfizzAdapter> sfizzAdapter)
    : pianoEngine_(48000.0f, std::move(sfizzAdapter)),
      keyboardController_([this](int midiNote, bool isNoteOn) {
          if (isNoteOn) {
              pianoEngine_.noteOn(midiNote, 0.85f);
              chordRecognizer_.noteOn(midiNote);
              if (practiceMode_) {
                  practiceSession_.onNoteOn(midiNote);
              }
          } else {
              pianoEngine_.noteOff(midiNote);
              chordRecognizer_.noteOff(midiNote);
              if (practiceMode_) {
                  practiceSession_.onNoteOff(midiNote);
              }
          }
      }) {
    resize(viewportWidth_, viewportHeight_);
}

AppController::~AppController() {
    stopAudio();
}

std::wstring AppController::locateDefaultSfzPath() {
    std::error_code ec;

    const std::wstring envPath = getEnvVarWide(L"ISYNTH_SFZ_PATH");
    if (!envPath.empty()) {
        const std::filesystem::path p(envPath);
        if (std::filesystem::exists(p, ec) && std::filesystem::is_regular_file(p, ec)) {
            return p.wstring();
        }
        if (std::filesystem::exists(p, ec) && std::filesystem::is_directory(p, ec)) {
            const std::wstring foundInEnvDir = findSfzInBaseDir(p);
            if (!foundInEnvDir.empty()) {
                return foundInEnvDir;
            }
        }
    }

    std::vector<std::filesystem::path> baseCandidates;
    const std::filesystem::path exeDir = getExecutableDir();
    if (!exeDir.empty()) {
        baseCandidates.push_back(exeDir / L"assets" / L"salamander");
        baseCandidates.push_back(exeDir / L".." / L"assets" / L"salamander");
        baseCandidates.push_back(exeDir / L".." / L".." / L"assets" / L"salamander");
    }
    const std::filesystem::path cwd = std::filesystem::current_path(ec);
    if (!cwd.empty()) {
        baseCandidates.push_back(cwd / L"assets" / L"salamander");
    }

    for (const auto& base : baseCandidates) {
        const std::wstring found = findSfzInBaseDir(base);
        if (!found.empty()) {
            return found;
        }
    }

    return {};
}

bool AppController::loadDefaultInstrument() {
    const std::wstring sfzPath = locateDefaultSfzPath();
    if (sfzPath.empty()) {
        lastLoadFailureText_ = "Missing: SalamanderGrandPianoV3.sfz not found (run scripts\\fetch_deps.ps1)";
        return false;
    }
    return loadInstrumentWide(sfzPath);
}

bool AppController::loadInstrumentWide(const std::wstring& sfzPath) {
    if (sfzPath.empty()) {
        lastLoadFailureText_ = "Missing: Empty instrument path";
        return false;
    }
    const bool ok = pianoEngine_.loadInstrumentWide(sfzPath);
    if (ok) {
        lastLoadFailureText_.clear();
    } else {
        const std::string utf8Name = dsp::widePathToUtf8(std::filesystem::path(sfzPath).filename().wstring());
        lastLoadFailureText_ = utf8Name.empty()
            ? "Load failed: Could not load Salamander .sfz"
            : ("Load failed: " + utf8Name);
    }
    return ok;
}

bool AppController::isInstrumentLoaded() const {
    return pianoEngine_.isInstrumentLoaded();
}

std::string AppController::instrumentStatusText() const {
    if (pianoEngine_.isInstrumentLoaded()) {
        const std::string filename = utf8FilenameFromUtf8Path(pianoEngine_.loadedInstrumentPath());
        if (filename.empty()) {
            return "Salamander Grand Piano V3 (Loaded)";
        }
        return "Salamander Grand Piano V3 (" + filename + ")";
    }
    if (!lastLoadFailureText_.empty()) {
        return lastLoadFailureText_;
    }
    return "Instrument not loaded (run scripts\\fetch_deps.ps1)";
}

bool AppController::startAudio() {
    stopAudio();
    pianoEngine_.clearPendingEvents();

    auto renderCb = [this](float* interleavedStereo, size_t numFrames) {
        pianoEngine_.renderStereo(interleavedStereo, numFrames);
    };

    auto wasapi = std::make_unique<audio::WasapiAudioBackend>();
    wasapi->setSampleRateChangedCallback([this](uint32_t newSr) {
        pianoEngine_.setSampleRate(static_cast<float>(newSr));
    });
    if (wasapi->start(renderCb, 48000, 256)) {
        pianoEngine_.setSampleRate(static_cast<float>(wasapi->sampleRate()));
        audio_ = std::move(wasapi);
        return true;
    }

    auto waveOut = std::make_unique<audio::WaveOutAudioBackend>();
    if (waveOut->start(renderCb, 48000, 512)) {
        pianoEngine_.setSampleRate(static_cast<float>(waveOut->sampleRate()));
        audio_ = std::move(waveOut);
        return true;
    }

    audio_.reset();
    return false;
}

void AppController::stopAudio() {
    if (audio_) {
        audio_->stop();
        audio_.reset();
    }
}

std::string AppController::audioStatusText() const {
    if (!audio_) {
        return "Silent Mode (No Audio Device)";
    }
    if (!audio_->isRunning()) {
        return "Audio Disconnected (Silent)";
    }
    std::ostringstream oss;
    oss << "Audio: " << audio_->backendName()
        << " (" << audio_->sampleRate() << " Hz, "
        << audio_->bufferFrames() << "f)";
    return oss.str();
}

uint32_t AppController::audioBufferFrames() const {
    return audio_ ? audio_->bufferFrames() : 0u;
}

uint32_t AppController::requestedAudioBufferFrames() const {
    return audio_ ? audio_->requestedBufferFrames() : 0u;
}

std::string AppController::audioBackendName() const {
    return audio_ ? audio_->backendName() : std::string{};
}

uint32_t AppController::audioSampleRate() const {
    return audio_ ? audio_->sampleRate() : 0u;
}

bool AppController::handleKeyDown(uint32_t vk, bool isRepeat) {
    if (vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU) {
        return false;
    }
    if ((GetKeyState(VK_MENU) & 0x8000) != 0) {
        return false;
    }
    if (vk == VK_ESCAPE) {
        if (!isRepeat) {
            panic();
        }
        return true;
    }

    const int prevOctave = keyboardController_.baseOctave();
    const bool handled = keyboardController_.handleKeyDown(vk, isRepeat);
    if (practiceMode_ && keyboardController_.baseOctave() > 4) {
        keyboardController_.setBaseOctave(4);
    }
    if (keyboardController_.baseOctave() != prevOctave) {
        if (practiceMode_) {
            practiceSession_.setBaseOctave(keyboardController_.baseOctave());
        }
        relayoutPiano();
    }
    return handled;
}

bool AppController::handleKeyUp(uint32_t vk) {
    return keyboardController_.handleKeyUp(vk);
}

void AppController::handleMouseDown(float x, float y) {
    if (practiceMode_ && practiceLayout_.openDropdown() != gui::PracticeLayout::DropdownKind::None) {
        const int itemIndex = practiceLayout_.hitTestDropdown(x, y);
        if (itemIndex >= 0) {
            dragMode_ = MouseDragMode::Button;
            applyDropdownSelection(practiceLayout_.openDropdown(), itemIndex);
            practiceLayout_.closeDropdown();
            return;
        }
        practiceLayout_.closeDropdown();
        dragMode_ = MouseDragMode::None;
        return;
    }

    if (const auto practiceHit = practiceLayout_.hitTest(x, y, practiceMode_); practiceHit.has_value()) {
        dragMode_ = MouseDragMode::Button;
        handlePracticeAction(*practiceHit);
        return;
    }

    const auto hit = controlPanelLayout_.hitTest(x, y);
    if (!practiceMode_ && hit.kind == gui::ControlPanelLayout::ControlHit::Kind::Slider) {
        dragMode_ = MouseDragMode::Slider;
        activeSlider_ = hit.slider;
        applySliderValue(hit.slider, controlPanelLayout_.sliderValueFromX(hit.slider, x));
        return;
    }
    if (hit.kind == gui::ControlPanelLayout::ControlHit::Kind::Button) {
        dragMode_ = MouseDragMode::Button;
        handleButtonAction(hit.button);
        return;
    }

    const auto midiHit = pianoLayout_.hitTest(x, y);
    if (midiHit.has_value()) {
        dragMode_ = MouseDragMode::PianoKey;
        keyboardController_.handleMouseNoteDown(*midiHit);
        return;
    }

    dragMode_ = MouseDragMode::None;
}

void AppController::handleMouseMove(float x, float y, bool leftButtonDown) {
    if (!leftButtonDown) {
        if (dragMode_ != MouseDragMode::None) {
            handleMouseUp(x, y);
        }
        return;
    }

    switch (dragMode_) {
    case MouseDragMode::Slider:
        applySliderValue(activeSlider_, controlPanelLayout_.sliderValueFromX(activeSlider_, x));
        break;
    case MouseDragMode::PianoKey: {
        const auto midiHit = pianoLayout_.hitTest(x, y);
        if (midiHit.has_value()) {
            keyboardController_.handleMouseNoteDown(*midiHit);
        } else {
            keyboardController_.handleMouseNoteUp();
        }
        break;
    }
    case MouseDragMode::Button:
    case MouseDragMode::None:
        break;
    }
}

void AppController::handleMouseUp(float x, float y) {
    (void)x;
    (void)y;
    dragMode_ = MouseDragMode::None;
    keyboardController_.handleMouseNoteUp();
}

void AppController::handleFocusLost() {
    dragMode_ = MouseDragMode::None;
    keyboardController_.releaseAll();
    practiceLayout_.closeDropdown();
}

void AppController::resize(float width, float height) {
    viewportWidth_ = std::max(100.0f, width);
    viewportHeight_ = std::max(100.0f, height);
    controlPanelLayout_.layout(viewportWidth_, viewportHeight_);
    practiceLayout_.layout(viewportWidth_, viewportHeight_, controlPanelLayout_, practiceMode_);
    relayoutPiano();
}

void AppController::setPianoParams(const dsp::PianoParams& params) {
    pianoEngine_.setParams(params);
}

dsp::PianoParams AppController::pianoParams() const {
    return pianoEngine_.params();
}

chord::ChordAnalysis AppController::chordAnalysis() const {
    return chordRecognizer_.analyze();
}

std::vector<int> AppController::activeNotes() const {
    return keyboardController_.activeNotes();
}

int AppController::baseOctave() const {
    return keyboardController_.baseOctave();
}

void AppController::panic() {
    dragMode_ = MouseDragMode::None;
    keyboardController_.releaseAll();
    chordRecognizer_.clear();
    pianoEngine_.panic();
}

dsp::PianoEngine& AppController::pianoEngine() {
    return pianoEngine_;
}

const dsp::PianoEngine& AppController::pianoEngine() const {
    return pianoEngine_;
}

const gui::PianoLayout& AppController::pianoLayout() const {
    return pianoLayout_;
}

const gui::ControlPanelLayout& AppController::controlPanelLayout() const {
    return controlPanelLayout_;
}

AppController::MouseDragMode AppController::mouseDragMode() const {
    return dragMode_;
}

bool AppController::isPracticeMode() const {
    return practiceMode_;
}

void AppController::setPracticeMode(bool enabled) {
    if (practiceMode_ == enabled) {
        return;
    }
    practiceMode_ = enabled;
    practiceLayout_.closeDropdown();
    if (practiceMode_) {
        keyboardController_.setBaseOctave(std::min(keyboardController_.baseOctave(), 4));
        practiceSession_.setBaseOctave(keyboardController_.baseOctave());
        if (practiceSession_.config().keySelection == practice::KeySelection::Random) {
            practiceSession_.advanceRandomKeySeed();
        }
        practiceSession_.restart(true);
    } else {
        practiceSession_.pause();
    }
    resize(viewportWidth_, viewportHeight_);
}

void AppController::updatePractice(double dtSeconds) {
    if (practiceMode_) {
        practiceSession_.update(dtSeconds);
    }
}

practice::PracticeSession& AppController::practiceSession() {
    return practiceSession_;
}

const practice::PracticeSession& AppController::practiceSession() const {
    return practiceSession_;
}

const gui::PracticeLayout& AppController::practiceLayout() const {
    return practiceLayout_;
}

void AppController::applySliderValue(gui::ControlPanelLayout::SliderId id, float value) {
    using S = gui::ControlPanelLayout::SliderId;
    dsp::PianoParams p = pianoEngine_.params();
    switch (id) {
    case S::MasterGain: p.masterGain = value; break;
    case S::Count:      return;
    }
    pianoEngine_.setParams(p);
}

void AppController::handleButtonAction(gui::ControlPanelLayout::ButtonId id) {
    using B = gui::ControlPanelLayout::ButtonId;
    switch (id) {
    case B::OctaveDown:
        keyboardController_.octaveDown();
        if (practiceMode_) {
            keyboardController_.setBaseOctave(std::min(keyboardController_.baseOctave(), 4));
            practiceSession_.setBaseOctave(keyboardController_.baseOctave());
        }
        relayoutPiano();
        break;
    case B::OctaveUp:
        keyboardController_.octaveUp();
        if (practiceMode_) {
            keyboardController_.setBaseOctave(std::min(keyboardController_.baseOctave(), 4));
            practiceSession_.setBaseOctave(keyboardController_.baseOctave());
        }
        relayoutPiano();
        break;
    case B::Panic:
        panic();
        break;
    case B::Count:
        break;
    }
}

void AppController::handlePracticeAction(gui::PracticeLayout::ControlId id) {
    using C = gui::PracticeLayout::ControlId;
    switch (id) {
    case C::TogglePracticeMode:
        setPracticeMode(!practiceMode_);
        break;
    case C::ModeWaitToggle: {
        const auto nextMode = (practiceSession_.config().mode == practice::PracticeModeKind::Wait)
            ? practice::PracticeModeKind::Continuous
            : practice::PracticeModeKind::Wait;
        practiceSession_.setMode(nextMode);
        break;
    }
    case C::BpmDown:
        practiceSession_.setBpm(practiceSession_.config().bpm - 5);
        break;
    case C::BpmUp:
        practiceSession_.setBpm(practiceSession_.config().bpm + 5);
        break;
    case C::DifficultyDropdown:
    case C::TimeSigDropdown:
    case C::KeyDropdown:
    case C::ProgressionDropdown:
        practiceLayout_.toggleDropdown(gui::PracticeLayout::dropdownForControl(id));
        break;
    case C::PlayPause:
        if (practiceSession_.isRunning()) {
            practiceSession_.pause();
        } else {
            practiceSession_.start();
        }
        break;
    case C::Restart:
        if (practiceSession_.config().keySelection == practice::KeySelection::Random) {
            practiceSession_.advanceRandomKeySeed();
        }
        practiceSession_.restart(true);
        break;
    case C::VolumeDown: {
        dsp::PianoParams p = pianoEngine_.params();
        p.masterGain = std::clamp(p.masterGain - 0.10f, 0.0f, 1.0f);
        pianoEngine_.setParams(p);
        break;
    }
    case C::VolumeUp: {
        dsp::PianoParams p = pianoEngine_.params();
        p.masterGain = std::clamp(p.masterGain + 0.10f, 0.0f, 1.0f);
        pianoEngine_.setParams(p);
        break;
    }
    case C::Count:
        break;
    }
}

void AppController::applyDropdownSelection(gui::PracticeLayout::DropdownKind kind, int index) {
    using D = gui::PracticeLayout::DropdownKind;
    switch (kind) {
    case D::Difficulty:
        if (index >= 0 && index < static_cast<int>(practice::PracticeDifficulty::Count)) {
            practiceSession_.setDifficulty(static_cast<practice::PracticeDifficulty>(index));
        }
        break;
    case D::TimeSignature:
        if (index >= 0 && index < static_cast<int>(practice::TimeSignatureKind::Count)) {
            practiceSession_.setTimeSignature(static_cast<practice::TimeSignatureKind>(index));
        }
        break;
    case D::Key:
        if (index >= 0 && index < static_cast<int>(practice::KeySelection::Count)) {
            const auto sel = static_cast<practice::KeySelection>(index);
            practiceSession_.setKeySelection(sel);
            if (sel == practice::KeySelection::Random) {
                practiceSession_.advanceRandomKeySeed();
            }
        }
        break;
    case D::Progression:
        if (index >= 0 && index < static_cast<int>(practice::ProgressionType::Count)) {
            practiceSession_.setProgression(static_cast<practice::ProgressionType>(index));
        }
        break;
    case D::None:
        break;
    }
}

void AppController::relayoutPiano() {
    const float topOffset = practiceMode_
        ? practiceLayout_.pianoTopOffset()
        : controlPanelLayout_.pianoTopOffset();
    pianoLayout_.layout(
        viewportWidth_,
        viewportHeight_,
        topOffset,
        keyboardController_.baseOctave());
}

} // namespace isynth::app
