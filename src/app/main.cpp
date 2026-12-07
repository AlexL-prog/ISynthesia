#include "app/AppController.h"
#include "gui/MainWindow.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstring>
#include <cwchar>

namespace {

bool hasSmokeTestFlag() {
    const wchar_t* cmd = GetCommandLineW();
    if (!cmd) {
        return false;
    }
    return std::wcsstr(cmd, L"--smoke-test") != nullptr;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR pCmdLine, int nCmdShow) {
    (void)hInstance;
    (void)hPrevInstance;
    (void)pCmdLine;

    isynth::gui::MainWindow::enableDpiAwareness();

    const bool smokeTest = hasSmokeTestFlag();

    isynth::app::AppController controller;
    if (smokeTest && !controller.isInstrumentLoaded()) {
        controller.stopAudio();
        return 3;
    }

    controller.startAudio();

    isynth::gui::MainWindow window(controller, true);
    if (!window.create(L"\x0406Synthesia \u2014 Grand Piano", 1160, 720, true)) {
        controller.stopAudio();
        return 1;
    }

    if (smokeTest) {
        if (!window.renderOnce()) {
            window.destroy();
            controller.stopAudio();
            return 2;
        }

        const ULONGLONG startMs = GetTickCount64();
        MSG msg{};
        while (GetTickCount64() - startMs < 300) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    controller.stopAudio();
                    return static_cast<int>(msg.wParam);
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(16);
        }

        window.destroy();
        MSG drain{};
        while (PeekMessageW(&drain, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&drain);
            DispatchMessageW(&drain);
        }
        controller.stopAudio();
        return 0;
    }

    window.show(nCmdShow);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    controller.stopAudio();
    return static_cast<int>(msg.wParam);
}
