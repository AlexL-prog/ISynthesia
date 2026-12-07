#pragma once

#include "app/AppController.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include <string>

namespace isynth::gui {

class MainWindow {
public:
    explicit MainWindow(app::AppController& controller, bool postQuitOnDestroy = true);
    ~MainWindow();

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    bool create(const wchar_t* title = L"\x0406Synthesia \u2014 Grand Piano",
                int width = 1160,
                int height = 720,
                bool showWindow = true);
    void destroy();
    void show(int nCmdShow = SW_SHOW);

    HWND hwnd() const;
    float dpiScale() const;
    POINT dipToClientPixels(float dipX, float dipY) const;
    bool renderOnce();

    static void enableDpiAwareness();

private:
    static constexpr UINT_PTR kPracticeTimerId = 1;

    static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void syncPracticeTimer();

    bool createDeviceIndependentResources();
    void discardDeviceIndependentResources();
    bool createDeviceResources();
    void discardDeviceResources();

    void drawFrame();
    void drawHeader(float width);
    void drawChordPanel();
    void drawControlsPanel();
    void drawPiano();

    void drawCard(const RectF& rect, const D2D1_COLOR_F& fill, const D2D1_COLOR_F& border, float radius = 8.0f);
    void drawButton(const RectF& rect,
                    const wchar_t* label,
                    bool active,
                    bool isDanger = false);
    void drawSlider(ControlPanelLayout::SliderId id,
                    const wchar_t* label,
                    const wchar_t* valueText,
                    float normalizedValue,
                    const D2D1_COLOR_F& accentColor);
    void drawText(const std::wstring& text,
                  const RectF& rect,
                  IDWriteTextFormat* format,
                  const D2D1_COLOR_F& color);

    app::AppController& controller_;
    bool postQuitOnDestroy_ = true;
    HWND hwnd_ = nullptr;
    LARGE_INTEGER qpcFreq_{};
    LARGE_INTEGER lastPracticeTick_{};
    bool hasPracticeTick_ = false;
    bool practiceTimerActive_ = false;

    ID2D1Factory* d2dFactory_ = nullptr;
    IDWriteFactory* dwriteFactory_ = nullptr;
    ID2D1HwndRenderTarget* renderTarget_ = nullptr;
    ID2D1SolidColorBrush* brush_ = nullptr;

    IDWriteTextFormat* fmtTitle_ = nullptr;
    IDWriteTextFormat* fmtSub_ = nullptr;
    IDWriteTextFormat* fmtChordName_ = nullptr;
    IDWriteTextFormat* fmtChordQuality_ = nullptr;
    IDWriteTextFormat* fmtBody_ = nullptr;
    IDWriteTextFormat* fmtSmall_ = nullptr;
    IDWriteTextFormat* fmtKeyLabel_ = nullptr;
    IDWriteTextFormat* fmtCenter_ = nullptr;
    IDWriteTextFormat* fmtButton_ = nullptr;
};

} // namespace isynth::gui
