#pragma once

#include "dsp/SynthTypes.h"
#include "gui/PracticeLayout.h"
#include "practice/PracticeSession.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d2d1.h>
#include <dwrite.h>

#ifdef small
#undef small
#endif

namespace isynth::gui {

struct GrandStaffTextFormats {
    IDWriteTextFormat* body = nullptr;
    IDWriteTextFormat* small = nullptr;
    IDWriteTextFormat* center = nullptr;
    IDWriteTextFormat* button = nullptr;
};

class GrandStaffRenderer {
public:
    static void draw(ID2D1HwndRenderTarget* target,
                     ID2D1SolidColorBrush* brush,
                     const GrandStaffTextFormats& formats,
                     const PracticeLayout& layout,
                     const practice::PracticeSession& session,
                     const dsp::PianoParams& pianoParams);
};

} // namespace isynth::gui
