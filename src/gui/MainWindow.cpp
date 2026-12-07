#include "gui/MainWindow.h"
#include "gui/GrandStaffRenderer.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace isynth::gui {

namespace {

constexpr wchar_t kWindowClassName[] = L"ISynthesiaMainWindowClass";

template <typename T>
void safeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

std::wstring utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) {
        return L"";
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return L"";
    }
    std::wstring result(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), result.data(), needed);
    return result;
}

D2D1_COLOR_F rgbHex(uint32_t hex, float alpha = 1.0f) {
    const float r = static_cast<float>((hex >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((hex >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(hex & 0xFFu) / 255.0f;
    return D2D1::ColorF(r, g, b, alpha);
}

D2D1_RECT_F toD2D(const RectF& r) {
    return D2D1::RectF(r.left, r.top, r.right, r.bottom);
}

D2D1_RECT_F toD2D(const KeyRect& k) {
    return D2D1::RectF(k.left, k.top, k.right, k.bottom);
}

std::wstring formatPercent(float v) {
    wchar_t buf[32]{};
    std::swprintf(buf, 32, L"%.0f%%", static_cast<double>(v * 100.0f));
    return buf;
}

} // namespace

void MainWindow::enableDpiAwareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
        auto setDpiCtx = reinterpret_cast<SetDpiCtxFn>(
            GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (setDpiCtx) {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == (HANDLE)-4
            if (setDpiCtx(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)))) {
                return;
            }
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE == (HANDLE)-3
            if (setDpiCtx(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-3)))) {
                return;
            }
        }
    }
    SetProcessDPIAware();
}

MainWindow::MainWindow(app::AppController& controller, bool postQuitOnDestroy)
    : controller_(controller), postQuitOnDestroy_(postQuitOnDestroy) {
    QueryPerformanceFrequency(&qpcFreq_);
}

MainWindow::~MainWindow() {
    destroy();
    discardDeviceResources();
    discardDeviceIndependentResources();
}

bool MainWindow::create(const wchar_t* title, int width, int height, bool showWindow) {
    if (hwnd_) {
        return true;
    }

    if (!createDeviceIndependentResources()) {
        return false;
    }

    HINSTANCE hInstance = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &MainWindow::windowProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClassName;

    if (!GetClassInfoExW(hInstance, kWindowClassName, &wc)) {
        if (!RegisterClassExW(&wc)) {
            return false;
        }
    }

    RECT rc{0, 0, width, height};
    AdjustWindowRectEx(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0);

    hwnd_ = CreateWindowExW(
        0,
        kWindowClassName,
        title ? title : L"\x0406Synthesia \u2014 Grand Piano",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        rc.right - rc.left,
        rc.bottom - rc.top,
        nullptr,
        nullptr,
        hInstance,
        this);

    if (!hwnd_) {
        return false;
    }

    RECT client{};
    GetClientRect(hwnd_, &client);
    const float scale = dpiScale();
    const float dipW = static_cast<float>(client.right - client.left) / scale;
    const float dipH = static_cast<float>(client.bottom - client.top) / scale;
    controller_.resize(dipW, dipH);
    syncPracticeTimer();

    if (showWindow) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    }

    return true;
}

void MainWindow::destroy() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void MainWindow::show(int nCmdShow) {
    if (hwnd_) {
        ShowWindow(hwnd_, nCmdShow);
        UpdateWindow(hwnd_);
    }
}

HWND MainWindow::hwnd() const {
    return hwnd_;
}

float MainWindow::dpiScale() const {
    if (hwnd_) {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (user32) {
            using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
            auto getDpi = reinterpret_cast<GetDpiForWindowFn>(
                GetProcAddress(user32, "GetDpiForWindow"));
            if (getDpi) {
                const UINT dpi = getDpi(hwnd_);
                if (dpi >= 96) {
                    return static_cast<float>(dpi) / 96.0f;
                }
            }
        }
    }
    return 1.0f;
}

POINT MainWindow::dipToClientPixels(float dipX, float dipY) const {
    const float scale = dpiScale();
    POINT pt{};
    pt.x = static_cast<LONG>(std::lround(dipX * scale));
    pt.y = static_cast<LONG>(std::lround(dipY * scale));
    return pt;
}

bool MainWindow::renderOnce() {
    if (!hwnd_) {
        return false;
    }
    if (!createDeviceResources()) {
        return false;
    }

    renderTarget_->BeginDraw();
    drawFrame();
    const HRESULT hr = renderTarget_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        discardDeviceResources();
        return false;
    }
    return SUCCEEDED(hr);
}

LRESULT CALLBACK MainWindow::windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) {
            self->hwnd_ = hwnd;
        }
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->handleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT MainWindow::handleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        syncPracticeTimer();
        return 0;
    }

    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        const float scale = dpiScale();
        mmi->ptMinTrackSize.x = static_cast<LONG>(std::lround(800.0f * scale));
        mmi->ptMinTrackSize.y = static_cast<LONG>(std::lround(520.0f * scale));
        return 0;
    }

    case WM_SIZE: {
        const UINT pxW = LOWORD(lParam);
        const UINT pxH = HIWORD(lParam);
        if (renderTarget_) {
            renderTarget_->Resize(D2D1::SizeU(pxW, pxH));
        }
        const float scale = dpiScale();
        controller_.resize(
            static_cast<float>(pxW) / scale,
            static_cast<float>(pxH) / scale);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd_, &ps);
        renderOnce();
        EndPaint(hwnd_, &ps);
        return 0;
    }

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        // Preserve Alt+F4, Alt+Space, and other system Alt chords
        if ((lParam & (1LL << 29)) != 0) {
            return DefWindowProcW(hwnd_, msg, wParam, lParam);
        }
        const bool isRepeat = (lParam & (1LL << 30)) != 0;
        if (controller_.handleKeyDown(static_cast<uint32_t>(wParam), isRepeat)) {
            syncPracticeTimer();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }

    case WM_KEYUP:
    case WM_SYSKEYUP: {
        if (controller_.handleKeyUp(static_cast<uint32_t>(wParam))) {
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }

    case WM_LBUTTONDOWN: {
        SetCapture(hwnd_);
        const float scale = dpiScale();
        const float dipX = static_cast<float>(GET_X_LPARAM(lParam)) / scale;
        const float dipY = static_cast<float>(GET_Y_LPARAM(lParam)) / scale;
        controller_.handleMouseDown(dipX, dipY);
        syncPracticeTimer();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_MOUSEMOVE: {
        const bool leftDown = (wParam & MK_LBUTTON) != 0;
        const float scale = dpiScale();
        const float dipX = static_cast<float>(GET_X_LPARAM(lParam)) / scale;
        const float dipY = static_cast<float>(GET_Y_LPARAM(lParam)) / scale;
        const auto prevMode = controller_.mouseDragMode();
        controller_.handleMouseMove(dipX, dipY, leftDown);
        if (leftDown && prevMode != app::AppController::MouseDragMode::None) {
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        if (GetCapture() == hwnd_) {
            ReleaseCapture();
        }
        const float scale = dpiScale();
        const float dipX = static_cast<float>(GET_X_LPARAM(lParam)) / scale;
        const float dipY = static_cast<float>(GET_Y_LPARAM(lParam)) / scale;
        controller_.handleMouseUp(dipX, dipY);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_CAPTURECHANGED: {
        if (reinterpret_cast<HWND>(lParam) != hwnd_) {
            controller_.handleMouseUp(0.0f, 0.0f);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    }

    case WM_KILLFOCUS: {
        controller_.handleFocusLost();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_TIMER: {
        if (wParam == kPracticeTimerId) {
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            double dt = 0.016;
            if (hasPracticeTick_ && qpcFreq_.QuadPart > 0) {
                dt = static_cast<double>(now.QuadPart - lastPracticeTick_.QuadPart) /
                     static_cast<double>(qpcFreq_.QuadPart);
            }
            lastPracticeTick_ = now;
            hasPracticeTick_ = true;
            dt = std::clamp(dt, 0.0, 0.05);
            controller_.updatePractice(dt);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }

    case WM_DESTROY: {
        if (practiceTimerActive_) {
            KillTimer(hwnd_, kPracticeTimerId);
            practiceTimerActive_ = false;
            hasPracticeTick_ = false;
        }
        controller_.handleFocusLost();
        discardDeviceResources();
        hwnd_ = nullptr;
        if (postQuitOnDestroy_) {
            PostQuitMessage(0);
        }
        return 0;
    }

    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

void MainWindow::syncPracticeTimer() {
    const bool shouldRun = (hwnd_ != nullptr) && controller_.isPracticeMode();
    if (shouldRun && !practiceTimerActive_) {
        QueryPerformanceCounter(&lastPracticeTick_);
        hasPracticeTick_ = true;
        SetTimer(hwnd_, kPracticeTimerId, 16, nullptr);
        practiceTimerActive_ = true;
    } else if (!shouldRun && practiceTimerActive_) {
        if (hwnd_) {
            KillTimer(hwnd_, kPracticeTimerId);
        }
        practiceTimerActive_ = false;
        hasPracticeTick_ = false;
    }
}

bool MainWindow::createDeviceIndependentResources() {
    if (!d2dFactory_) {
        const HRESULT hr = D2D1CreateFactory(
            D2D1_FACTORY_TYPE_SINGLE_THREADED,
            &d2dFactory_);
        if (FAILED(hr) || !d2dFactory_) {
            return false;
        }
    }

    if (!dwriteFactory_) {
        const HRESULT hr = DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(&dwriteFactory_));
        if (FAILED(hr) || !dwriteFactory_) {
            return false;
        }
    }

    auto makeFormat = [&](IDWriteTextFormat*& out,
                          float size,
                          DWRITE_FONT_WEIGHT weight,
                          DWRITE_TEXT_ALIGNMENT align,
                          DWRITE_PARAGRAPH_ALIGNMENT palign) -> bool {
        if (out) {
            return true;
        }
        const HRESULT hr = dwriteFactory_->CreateTextFormat(
            L"Segoe UI",
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            size,
            L"en-us",
            &out);
        if (FAILED(hr) || !out) {
            return false;
        }
        out->SetTextAlignment(align);
        out->SetParagraphAlignment(palign);
        out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        return true;
    };

    if (!makeFormat(fmtTitle_, 19.0f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER)) return false;
    if (!makeFormat(fmtSub_, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER)) return false;
    if (!makeFormat(fmtChordName_, 40.0f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER)) return false;
    if (!makeFormat(fmtChordQuality_, 14.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER)) return false;
    if (!makeFormat(fmtBody_, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER)) return false;
    if (!makeFormat(fmtSmall_, 10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER)) return false;
    if (!makeFormat(fmtKeyLabel_, 10.5f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_FAR)) return false;
    if (!makeFormat(fmtCenter_, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER)) return false;
    if (!makeFormat(fmtButton_, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER)) return false;

    return true;
}

void MainWindow::discardDeviceIndependentResources() {
    safeRelease(fmtButton_);
    safeRelease(fmtCenter_);
    safeRelease(fmtKeyLabel_);
    safeRelease(fmtSmall_);
    safeRelease(fmtBody_);
    safeRelease(fmtChordQuality_);
    safeRelease(fmtChordName_);
    safeRelease(fmtSub_);
    safeRelease(fmtTitle_);
    safeRelease(dwriteFactory_);
    safeRelease(d2dFactory_);
}

bool MainWindow::createDeviceResources() {
    if (renderTarget_) {
        return true;
    }
    if (!hwnd_ || !d2dFactory_) {
        return false;
    }

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const UINT32 w = static_cast<UINT32>(std::max<LONG>(1, rc.right - rc.left));
    const UINT32 h = static_cast<UINT32>(std::max<LONG>(1, rc.bottom - rc.top));

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties();
    const float dpi = dpiScale() * 96.0f;
    rtProps.dpiX = dpi;
    rtProps.dpiY = dpi;

    const HRESULT hr = d2dFactory_->CreateHwndRenderTarget(
        rtProps,
        D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(w, h)),
        &renderTarget_);
    if (FAILED(hr) || !renderTarget_) {
        return false;
    }

    if (FAILED(renderTarget_->CreateSolidColorBrush(rgbHex(0xFFFFFF), &brush_)) || !brush_) {
        safeRelease(renderTarget_);
        return false;
    }

    return true;
}

void MainWindow::discardDeviceResources() {
    safeRelease(brush_);
    safeRelease(renderTarget_);
}

void MainWindow::drawFrame() {
    const D2D1_SIZE_F size = renderTarget_->GetSize();
    renderTarget_->Clear(rgbHex(0x0F131A));

    drawHeader(size.width);
    if (controller_.isPracticeMode()) {
        GrandStaffRenderer::draw(
            renderTarget_,
            brush_,
            GrandStaffTextFormats{fmtBody_, fmtSmall_, fmtCenter_, fmtButton_},
            controller_.practiceLayout(),
            controller_.practiceSession(),
            controller_.pianoParams());
    } else {
        drawChordPanel();
        drawControlsPanel();
    }
    drawPiano();
}

void MainWindow::drawHeader(float width) {
    (void)width;
    const auto& cp = controller_.controlPanelLayout();
    const RectF hdr = cp.headerRect();
    drawCard(hdr, rgbHex(0x161C27), rgbHex(0x263144), 8.0f);

    drawText(
        L"\x0406Synthesia",
        RectF{hdr.left + 14.0f, hdr.top, hdr.left + 150.0f, hdr.bottom},
        fmtTitle_,
        rgbHex(0xF8FAFC));

    const RectF practiceBtn = controller_.practiceLayout().buttonRect(PracticeLayout::ControlId::TogglePracticeMode);
    const RectF octDown = cp.buttonRect(ControlPanelLayout::ButtonId::OctaveDown);
    const RectF octUp = cp.buttonRect(ControlPanelLayout::ButtonId::OctaveUp);

    const std::wstring statusW = utf8ToWide(controller_.audioStatusText());
    const bool audioOk = statusW.find(L"Audio:") == 0;
    const float maxPillRight = (practiceBtn.width() > 0.0f) ? (practiceBtn.left - 10.0f) : (octDown.left - 12.0f);
    const float pillRight = std::max(hdr.left + 220.0f, std::min(hdr.left + 444.0f, maxPillRight));
    const RectF statusPill{hdr.left + 154.0f, hdr.top + 8.0f, pillRight, hdr.bottom - 8.0f};
    drawCard(
        statusPill,
        audioOk ? rgbHex(0x0F2922) : rgbHex(0x2B2114),
        audioOk ? rgbHex(0x10B981) : rgbHex(0xF59E0B),
        12.0f);
    drawText(
        statusW,
        RectF{statusPill.left + 10.0f, statusPill.top, statusPill.right - 10.0f, statusPill.bottom},
        fmtSmall_,
        audioOk ? rgbHex(0x6EE7B7) : rgbHex(0xFCD34D));

    if (practiceBtn.width() > 0.0f) {
        drawButton(practiceBtn, L"Practice", controller_.isPracticeMode());
    }
    drawButton(octDown, L"Oct -", false);
    drawButton(octUp, L"Oct +", false);

    const int baseOct = controller_.baseOctave();
    wchar_t octLabel[32]{};
    std::swprintf(octLabel, 32, L"C%d - B%d", baseOct, baseOct + 2);
    drawText(
        octLabel,
        RectF{octDown.right + 2.0f, hdr.top, octUp.left - 2.0f, hdr.bottom},
        fmtCenter_,
        rgbHex(0xE2E8F0));

    drawButton(cp.buttonRect(ControlPanelLayout::ButtonId::Panic), L"PANIC", false, true);
}

void MainWindow::drawChordPanel() {
    const auto& cp = controller_.controlPanelLayout();
    const RectF card = cp.chordDisplayRect();
    drawCard(card, rgbHex(0x161C27), rgbHex(0x263144), 10.0f);

    // Subtle top accent bar
    brush_->SetColor(rgbHex(0x38BDF8, 0.7f));
    renderTarget_->FillRectangle(
        D2D1::RectF(card.left + 12.0f, card.top + 1.0f, card.right - 12.0f, card.top + 3.0f),
        brush_);

    const chord::ChordAnalysis analysis = controller_.chordAnalysis();

    const float splitX = card.left + card.width() * 0.56f;

    // Left section: Chord name + quality + inversion badge
    const std::wstring chordNameW = utf8ToWide(analysis.displayName);
    drawText(
        chordNameW,
        RectF{card.left + 22.0f, card.top + 12.0f, splitX - 12.0f, card.top + 68.0f},
        fmtChordName_,
        analysis.hasChord ? rgbHex(0xF8FAFC) : rgbHex(0x64748B));

    if (analysis.hasChord) {
        const std::wstring qualityW = utf8ToWide(analysis.quality);
        drawText(
            qualityW,
            RectF{card.left + 24.0f, card.top + 70.0f, splitX - 160.0f, card.top + 96.0f},
            fmtChordQuality_,
            rgbHex(0x7DD3FC));

        if (!analysis.inversionText.empty()) {
            const std::wstring invW = utf8ToWide(analysis.inversionText);
            const RectF badge{splitX - 156.0f, card.top + 70.0f, splitX - 16.0f, card.top + 96.0f};
            D2D1_COLOR_F bg = rgbHex(0x1E293B);
            D2D1_COLOR_F fg = rgbHex(0xCBD5E1);
            D2D1_COLOR_F bd = rgbHex(0x475569);
            if (analysis.isInversion) {
                bg = rgbHex(0x172554);
                fg = rgbHex(0x93C5FD);
                bd = rgbHex(0x3B82F6);
            } else if (analysis.isSlashChord) {
                bg = rgbHex(0x422006);
                fg = rgbHex(0xFCD34D);
                bd = rgbHex(0xF59E0B);
            }
            drawCard(badge, bg, bd, 11.0f);
            drawText(invW, badge, fmtCenter_, fg);
        }

        if (!analysis.alternates.empty()) {
            std::string altLine = "Alternates: ";
            for (size_t i = 0; i < analysis.alternates.size(); ++i) {
                if (i > 0) altLine += "  |  ";
                altLine += analysis.alternates[i];
            }
            drawText(
                utf8ToWide(altLine),
                RectF{card.left + 24.0f, card.top + 98.0f, splitX - 14.0f, card.bottom - 8.0f},
                fmtSmall_,
                rgbHex(0x94A3B8));
        }
    } else {
        drawText(
            L"Play notes using computer keyboard (Z..M / Q..P) or click piano keys",
            RectF{card.left + 24.0f, card.top + 72.0f, splitX - 12.0f, card.top + 102.0f},
            fmtBody_,
            rgbHex(0x94A3B8));
    }

    // Vertical divider
    brush_->SetColor(rgbHex(0x263144));
    renderTarget_->DrawLine(
        D2D1::Point2F(splitX, card.top + 14.0f),
        D2D1::Point2F(splitX, card.bottom - 14.0f),
        brush_,
        1.0f);

    // Right section: Active notes pills + voice count
    const int activeVoices = controller_.pianoEngine().activeVoiceCount();
    wchar_t rightHeader[64]{};
    std::swprintf(
        rightHeader,
        64,
        L"ACTIVE NOTES (%zu)   |   VOICES: %d",
        analysis.activeNoteNames.size(),
        activeVoices);
    drawText(
        rightHeader,
        RectF{splitX + 16.0f, card.top + 12.0f, card.right - 16.0f, card.top + 34.0f},
        fmtSmall_,
        rgbHex(0x94A3B8));

    if (analysis.activeNoteNames.empty()) {
        drawText(
            L"No active notes",
            RectF{splitX + 16.0f, card.top + 46.0f, card.right - 16.0f, card.top + 76.0f},
            fmtBody_,
            rgbHex(0x64748B));
    } else {
        const float pillW = 54.0f;
        const float pillH = 30.0f;
        const float pillGap = 8.0f;
        float px = splitX + 16.0f;
        float py = card.top + 42.0f;

        for (size_t i = 0; i < analysis.activeNoteNames.size(); ++i) {
            if (px + pillW > card.right - 14.0f) {
                px = splitX + 16.0f;
                py += pillH + 8.0f;
                if (py + pillH > card.bottom - 6.0f) {
                    break;
                }
            }
            const bool isBass = (i == 0);
            const RectF pill{px, py, px + pillW, py + pillH};
            drawCard(
                pill,
                isBass ? rgbHex(0x1E3A5F) : rgbHex(0x232C3D),
                isBass ? rgbHex(0x38BDF8) : rgbHex(0x475569),
                8.0f);
            drawText(
                utf8ToWide(analysis.activeNoteNames[i]),
                pill,
                fmtCenter_,
                isBass ? rgbHex(0xE0F2FE) : rgbHex(0xF1F5F9));
            px += pillW + pillGap;
        }
    }
}

void MainWindow::drawControlsPanel() {
    const auto& cp = controller_.controlPanelLayout();
    const dsp::PianoParams p = controller_.pianoParams();
    const RectF masterCard = cp.masterCardRect();

    drawCard(masterCard, rgbHex(0x161C27), rgbHex(0x263144), 10.0f);

    const float splitX = masterCard.left + masterCard.width() * 0.56f;

    // Left section: Acoustic Piano instrument status & room reverb indicator
    drawText(
        L"ACOUSTIC PIANO (SFIZZ)",
        RectF{masterCard.left + 14.0f, masterCard.top + 8.0f, splitX - 14.0f, masterCard.top + 26.0f},
        fmtSmall_,
        rgbHex(0x94A3B8));

    const bool instrumentLoaded = controller_.isInstrumentLoaded();
    const std::wstring instStatusW = utf8ToWide(controller_.instrumentStatusText());
    const float rowY0 = masterCard.top + 30.0f;
    const float rowY1 = masterCard.bottom - 10.0f;

    if (instrumentLoaded) {
        const float reverbW = 166.0f;
        const float reverbX1 = splitX - 14.0f;
        const float reverbX0 = std::max(masterCard.left + 210.0f, reverbX1 - reverbW);
        const RectF statusPill{masterCard.left + 14.0f, rowY0, reverbX0 - 10.0f, rowY1};
        drawCard(statusPill, rgbHex(0x0F2922), rgbHex(0x10B981), 8.0f);
        drawText(
            instStatusW,
            RectF{statusPill.left + 10.0f, statusPill.top, statusPill.right - 10.0f, statusPill.bottom},
            fmtSmall_,
            rgbHex(0x6EE7B7));

        wchar_t reverbText[48]{};
        const int wetPct = static_cast<int>(std::lround(p.reverbWet * 100.0f));
        std::swprintf(reverbText, 48, L"Room Reverb: %d%% Wet", wetPct);
        const RectF reverbPill{reverbX0, rowY0, reverbX1, rowY1};
        drawCard(reverbPill, rgbHex(0x172554), rgbHex(0x3B82F6), 8.0f);
        drawText(
            reverbText,
            RectF{reverbPill.left + 8.0f, reverbPill.top, reverbPill.right - 8.0f, reverbPill.bottom},
            fmtCenter_,
            rgbHex(0x93C5FD));
    } else {
        const RectF warnPill{masterCard.left + 14.0f, rowY0, splitX - 14.0f, rowY1};
        drawCard(warnPill, rgbHex(0x3B1618), rgbHex(0xEF4444), 8.0f);
        drawText(
            instStatusW,
            RectF{warnPill.left + 10.0f, warnPill.top, warnPill.right - 10.0f, warnPill.bottom},
            fmtSmall_,
            rgbHex(0xFCA5A5));
    }

    // Vertical divider
    brush_->SetColor(rgbHex(0x263144));
    renderTarget_->DrawLine(
        D2D1::Point2F(splitX, masterCard.top + 10.0f),
        D2D1::Point2F(splitX, masterCard.bottom - 10.0f),
        brush_,
        1.0f);

    // Right section: Master output volume
    drawText(
        L"MASTER OUTPUT",
        RectF{splitX + 14.0f, masterCard.top + 8.0f, masterCard.right - 14.0f, masterCard.top + 26.0f},
        fmtSmall_,
        rgbHex(0x94A3B8));

    using S = ControlPanelLayout::SliderId;
    drawSlider(
        S::MasterGain,
        L"Volume",
        formatPercent(p.masterGain).c_str(),
        ControlPanelLayout::sliderNormalizedFromValue(S::MasterGain, p.masterGain),
        rgbHex(0x10B981));
}

void MainWindow::drawPiano() {
    const auto& piano = controller_.pianoLayout();
    const RectF bounds = piano.bounds();

    // Frame behind the keyboard
    drawCard(
        RectF{bounds.left - 3.0f, bounds.top - 4.0f, bounds.right + 3.0f, bounds.bottom + 3.0f},
        rgbHex(0x0B0E14),
        rgbHex(0x263144),
        8.0f);

    const std::vector<int> active = controller_.activeNotes();
    auto isPressed = [&](int midi) {
        return std::binary_search(active.begin(), active.end(), midi);
    };

    const chord::ChordAnalysis chord = controller_.chordAnalysis();
    const int baseOct = controller_.baseOctave();

    // Pass 1: White keys
    for (const auto& k : piano.keys()) {
        if (k.isBlack) continue;
        const bool pressed = isPressed(k.midiNote);
        const D2D1_RECT_F r = D2D1::RectF(k.left + 0.5f, k.top, k.right - 0.5f, k.bottom);

        brush_->SetColor(pressed ? rgbHex(0xBAE6FD) : rgbHex(0xF1F5F9));
        renderTarget_->FillRectangle(r, brush_);

        // Top subtle shadow lip
        brush_->SetColor(pressed ? rgbHex(0x7DD3FC) : rgbHex(0xCBD5E1));
        renderTarget_->FillRectangle(D2D1::RectF(r.left, r.top, r.right, r.top + 4.0f), brush_);

        // Border
        brush_->SetColor(pressed ? rgbHex(0x0284C7) : rgbHex(0x334155));
        renderTarget_->DrawRectangle(r, brush_, pressed ? 1.8f : 1.0f);

        // Key label (C note octave + computer shortcut)
        const std::string shortcut = input::KeyboardPianoController::keyLabelForMidi(k.midiNote, baseOct);
        std::wstring label;
        if (k.midiNote % 12 == 0) {
            const int oct = (k.midiNote / 12) - 1;
            wchar_t cbuf[16]{};
            std::swprintf(cbuf, 16, L"C%d", oct);
            label = cbuf;
            if (!shortcut.empty()) {
                label += L"\n[" + utf8ToWide(shortcut) + L"]";
            }
        } else if (!shortcut.empty()) {
            label = utf8ToWide(shortcut);
        }

        if (!label.empty()) {
            fmtKeyLabel_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            drawText(
                label,
                RectF{k.left + 2.0f, k.bottom - 44.0f, k.right - 2.0f, k.bottom - 8.0f},
                fmtKeyLabel_,
                pressed ? rgbHex(0x0C4A6E) : rgbHex(0x475569));
            fmtKeyLabel_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }

        // Root note indicator dot when active
        if (pressed && chord.hasChord && chord.rootPitchClass == (k.midiNote % 12)) {
            const float cx = 0.5f * (k.left + k.right);
            const float cy = k.bottom - 52.0f;
            brush_->SetColor(rgbHex(0xF59E0B));
            renderTarget_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 5.0f, 5.0f), brush_);
        }
    }

    // Pass 2: Black keys
    for (const auto& k : piano.keys()) {
        if (!k.isBlack) continue;
        const bool pressed = isPressed(k.midiNote);
        const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(toD2D(k), 3.0f, 3.0f);

        brush_->SetColor(pressed ? rgbHex(0x0284C7) : rgbHex(0x181E29));
        renderTarget_->FillRoundedRectangle(rr, brush_);

        brush_->SetColor(pressed ? rgbHex(0x7DD3FC) : rgbHex(0x334155));
        renderTarget_->DrawRoundedRectangle(rr, brush_, pressed ? 1.5f : 1.0f);

        const std::string shortcut = input::KeyboardPianoController::keyLabelForMidi(k.midiNote, baseOct);
        if (!shortcut.empty()) {
            drawText(
                utf8ToWide(shortcut),
                RectF{k.left, k.bottom - 26.0f, k.right, k.bottom - 6.0f},
                fmtKeyLabel_,
                pressed ? rgbHex(0xF0F9FF) : rgbHex(0x94A3B8));
        }

        if (pressed && chord.hasChord && chord.rootPitchClass == (k.midiNote % 12)) {
            const float cx = 0.5f * (k.left + k.right);
            const float cy = k.bottom - 34.0f;
            brush_->SetColor(rgbHex(0xF59E0B));
            renderTarget_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 4.5f, 4.5f), brush_);
        }
    }
}

void MainWindow::drawCard(const RectF& rect,
                          const D2D1_COLOR_F& fill,
                          const D2D1_COLOR_F& border,
                          float radius) {
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(toD2D(rect), radius, radius);
    brush_->SetColor(fill);
    renderTarget_->FillRoundedRectangle(rr, brush_);
    brush_->SetColor(border);
    renderTarget_->DrawRoundedRectangle(rr, brush_, 1.0f);
}

void MainWindow::drawButton(const RectF& rect,
                            const wchar_t* label,
                            bool active,
                            bool isDanger) {
    D2D1_COLOR_F fill = rgbHex(0x232C3D);
    D2D1_COLOR_F border = rgbHex(0x3B4963);
    D2D1_COLOR_F textColor = rgbHex(0xCBD5E1);

    if (isDanger) {
        fill = rgbHex(0x7F1D1D);
        border = rgbHex(0xEF4444);
        textColor = rgbHex(0xFEF2F2);
    } else if (active) {
        fill = rgbHex(0x0284C7);
        border = rgbHex(0x38BDF8);
        textColor = rgbHex(0xFFFFFF);
    }

    drawCard(rect, fill, border, 6.0f);
    drawText(label ? label : L"", rect, fmtButton_, textColor);
}

void MainWindow::drawSlider(ControlPanelLayout::SliderId id,
                            const wchar_t* label,
                            const wchar_t* valueText,
                            float normalizedValue,
                            const D2D1_COLOR_F& accentColor) {
    const auto& cp = controller_.controlPanelLayout();
    const RectF labelRect = cp.sliderLabelRect(id);
    const RectF track = cp.sliderTrackRect(id);
    const RectF valueRect = cp.sliderValueRect(id);
    const float cy = 0.5f * (track.top + track.bottom);
    const float norm = std::max(0.0f, std::min(normalizedValue, 1.0f));
    const float thumbX = track.left + norm * track.width();

    // Label on the left
    drawText(
        label ? label : L"",
        labelRect,
        fmtSmall_,
        rgbHex(0xCBD5E1));

    // Track background
    const D2D1_ROUNDED_RECT trackRR = D2D1::RoundedRect(toD2D(track), 3.0f, 3.0f);
    brush_->SetColor(rgbHex(0x0B0F15));
    renderTarget_->FillRoundedRectangle(trackRR, brush_);
    brush_->SetColor(rgbHex(0x334155));
    renderTarget_->DrawRoundedRectangle(trackRR, brush_, 1.0f);

    // Active fill
    if (thumbX > track.left + 1.0f) {
        const D2D1_ROUNDED_RECT fillRR = D2D1::RoundedRect(
            D2D1::RectF(track.left, track.top, thumbX, track.bottom),
            3.0f,
            3.0f);
        brush_->SetColor(accentColor);
        renderTarget_->FillRoundedRectangle(fillRR, brush_);
    }

    // Thumb
    const D2D1_ELLIPSE thumb = D2D1::Ellipse(
        D2D1::Point2F(thumbX, cy),
        ControlPanelLayout::kSliderThumbRadius,
        ControlPanelLayout::kSliderThumbRadius);
    brush_->SetColor(rgbHex(0xF8FAFC));
    renderTarget_->FillEllipse(thumb, brush_);
    brush_->SetColor(accentColor);
    renderTarget_->DrawEllipse(thumb, brush_, ControlPanelLayout::kSliderThumbStrokeWidth);

    // Value text on the right
    drawText(
        valueText ? valueText : L"",
        valueRect,
        fmtSmall_,
        rgbHex(0x94A3B8));
}

void MainWindow::drawText(const std::wstring& text,
                          const RectF& rect,
                          IDWriteTextFormat* format,
                          const D2D1_COLOR_F& color) {
    if (!format || text.empty()) {
        return;
    }
    brush_->SetColor(color);
    renderTarget_->DrawTextW(
        text.data(),
        static_cast<UINT32>(text.size()),
        format,
        toD2D(rect),
        brush_);
}

} // namespace isynth::gui
