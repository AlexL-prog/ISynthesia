#include "gui/GrandStaffRenderer.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace isynth::gui {
namespace {

template <typename T>
struct ScopedCom {
    T* ptr = nullptr;
    ScopedCom() = default;
    ~ScopedCom() { reset(); }
    ScopedCom(const ScopedCom&) = delete;
    ScopedCom& operator=(const ScopedCom&) = delete;

    void reset() noexcept {
        if (ptr) {
            ptr->Release();
            ptr = nullptr;
        }
    }
    T** put() noexcept {
        reset();
        return &ptr;
    }
    T* get() const noexcept { return ptr; }
    T* operator->() const noexcept { return ptr; }
    explicit operator bool() const noexcept { return ptr != nullptr; }
};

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

void drawCard(ID2D1HwndRenderTarget* target,
              ID2D1SolidColorBrush* brush,
              const RectF& rect,
              const D2D1_COLOR_F& fill,
              const D2D1_COLOR_F& border,
              float radius) {
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(toD2D(rect), radius, radius);
    brush->SetColor(fill);
    target->FillRoundedRectangle(rr, brush);
    brush->SetColor(border);
    target->DrawRoundedRectangle(rr, brush, 1.0f);
}

void drawText(ID2D1HwndRenderTarget* target,
              ID2D1SolidColorBrush* brush,
              const std::wstring& text,
              const RectF& rect,
              IDWriteTextFormat* format,
              const D2D1_COLOR_F& color) {
    if (!format || text.empty() || rect.width() <= 0.0f || rect.height() <= 0.0f) {
        return;
    }
    brush->SetColor(color);
    target->DrawTextW(
        text.data(),
        static_cast<UINT32>(text.size()),
        format,
        toD2D(rect),
        brush);
}

void drawTextAligned(ID2D1HwndRenderTarget* target,
                     ID2D1SolidColorBrush* brush,
                     const std::wstring& text,
                     const RectF& rect,
                     IDWriteTextFormat* format,
                     const D2D1_COLOR_F& color,
                     DWRITE_TEXT_ALIGNMENT align) {
    if (!format || text.empty()) {
        return;
    }
    const DWRITE_TEXT_ALIGNMENT prev = format->GetTextAlignment();
    format->SetTextAlignment(align);
    drawText(target, brush, text, rect, format, color);
    format->SetTextAlignment(prev);
}

void drawButtonStyled(ID2D1HwndRenderTarget* target,
                      ID2D1SolidColorBrush* brush,
                      IDWriteTextFormat* format,
                      const RectF& rect,
                      const std::wstring& label,
                      const D2D1_COLOR_F& fill,
                      const D2D1_COLOR_F& border,
                      const D2D1_COLOR_F& textColor,
                      bool hasChevron = false) {
    drawCard(target, brush, rect, fill, border, 6.0f);
    RectF textRect = rect;
    if (hasChevron) {
        textRect.left += 6.0f;
        textRect.right -= 16.0f;
    }
    drawText(target, brush, label, textRect, format, textColor);

    if (hasChevron && rect.width() > 22.0f) {
        const float cx = rect.right - 10.0f;
        const float cy = 0.5f * (rect.top + rect.bottom) - 1.5f;
        brush->SetColor(textColor);
        target->DrawLine(D2D1::Point2F(cx - 3.5f, cy), D2D1::Point2F(cx, cy + 3.5f), brush, 1.4f);
        target->DrawLine(D2D1::Point2F(cx, cy + 3.5f), D2D1::Point2F(cx + 3.5f, cy), brush, 1.4f);
    }
}

void drawAccidentalGlyph(ID2D1HwndRenderTarget* target,
                         ID2D1SolidColorBrush* brush,
                         practice::Accidental acc,
                         float cx,
                         float cy,
                         float spacing,
                         const D2D1_COLOR_F& color) {
    if (acc == practice::Accidental::None) {
        return;
    }

    brush->SetColor(color);
    const float h = std::max(5.5f, spacing * 0.92f);
    const float w = std::max(3.2f, spacing * 0.42f);

    if (acc == practice::Accidental::Sharp) {
        const float dx = w * 0.48f;
        const float dy = h * 0.30f;
        target->DrawLine(D2D1::Point2F(cx - dx, cy - h), D2D1::Point2F(cx - dx, cy + h), brush, 1.25f);
        target->DrawLine(D2D1::Point2F(cx + dx, cy - h), D2D1::Point2F(cx + dx, cy + h), brush, 1.25f);
        target->DrawLine(D2D1::Point2F(cx - w, cy - dy + 1.0f), D2D1::Point2F(cx + w, cy - dy - 1.0f), brush, 1.85f);
        target->DrawLine(D2D1::Point2F(cx - w, cy + dy + 1.0f), D2D1::Point2F(cx + w, cy + dy - 1.0f), brush, 1.85f);
        return;
    }

    if (acc == practice::Accidental::Flat) {
        const float stemX = cx - w * 0.45f;
        target->DrawLine(
            D2D1::Point2F(stemX, cy - h * 1.15f),
            D2D1::Point2F(stemX, cy + h * 0.55f),
            brush,
            1.45f);

        ScopedCom<ID2D1Factory> factory;
        target->GetFactory(factory.put());
        if (factory) {
            ScopedCom<ID2D1PathGeometry> path;
            if (SUCCEEDED(factory->CreatePathGeometry(path.put())) && path) {
                {
                    ScopedCom<ID2D1GeometrySink> sink;
                    if (SUCCEEDED(path->Open(sink.put())) && sink) {
                        sink->BeginFigure(D2D1::Point2F(stemX, cy - h * 0.15f), D2D1_FIGURE_BEGIN_HOLLOW);
                        sink->AddBezier(D2D1::BezierSegment(
                            D2D1::Point2F(stemX + w * 1.45f, cy - h * 0.52f),
                            D2D1::Point2F(stemX + w * 1.35f, cy + h * 0.25f),
                            D2D1::Point2F(stemX, cy + h * 0.55f)));
                        sink->EndFigure(D2D1_FIGURE_END_OPEN);
                        sink->Close();
                    }
                }
                target->DrawGeometry(path.get(), brush, 1.45f);
            }
        }
        return;
    }

    if (acc == practice::Accidental::Natural) {
        const float dx = w * 0.45f;
        const float dy = h * 0.30f;
        target->DrawLine(D2D1::Point2F(cx - dx, cy - h * 1.05f), D2D1::Point2F(cx - dx, cy + dy + 1.0f), brush, 1.3f);
        target->DrawLine(D2D1::Point2F(cx + dx, cy - dy - 1.0f), D2D1::Point2F(cx + dx, cy + h * 1.05f), brush, 1.3f);
        target->DrawLine(D2D1::Point2F(cx - dx, cy - dy + 0.8f), D2D1::Point2F(cx + dx, cy - dy - 1.2f), brush, 1.7f);
        target->DrawLine(D2D1::Point2F(cx - dx, cy + dy + 1.2f), D2D1::Point2F(cx + dx, cy + dy - 0.8f), brush, 1.7f);
    }
}

void drawBrace(ID2D1HwndRenderTarget* target,
               ID2D1SolidColorBrush* brush,
               float x,
               float topY,
               float bottomY,
               const D2D1_COLOR_F& color) {
    const float midY = 0.5f * (topY + bottomY);
    const float h = bottomY - topY;
    const float curveW = 9.0f;

    ScopedCom<ID2D1Factory> factory;
    target->GetFactory(factory.put());
    if (!factory) {
        return;
    }

    ScopedCom<ID2D1PathGeometry> path;
    if (FAILED(factory->CreatePathGeometry(path.put())) || !path) {
        return;
    }

    {
        ScopedCom<ID2D1GeometrySink> sink;
        if (SUCCEEDED(path->Open(sink.put())) && sink) {
            sink->BeginFigure(D2D1::Point2F(x + 2.0f, topY), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(x - curveW, topY + h * 0.14f),
                D2D1::Point2F(x + 1.0f, midY - h * 0.14f),
                D2D1::Point2F(x - curveW * 0.85f, midY)));
            sink->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(x + 1.0f, midY + h * 0.14f),
                D2D1::Point2F(x - curveW, bottomY - h * 0.14f),
                D2D1::Point2F(x + 2.0f, bottomY)));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
        }
    }

    brush->SetColor(color);
    target->DrawGeometry(path.get(), brush, 2.0f);
}

void drawTrebleClef(ID2D1HwndRenderTarget* target,
                    ID2D1SolidColorBrush* brush,
                    const PracticeLayout& layout,
                    float cx,
                    const D2D1_COLOR_F& color) {
    const float s = layout.staffLineSpacing();
    const float f5Y = layout.diatonicStepToY(practice::Clef::Treble, 38);
    const float b4Y = layout.diatonicStepToY(practice::Clef::Treble, 34);
    const float g4Y = layout.diatonicStepToY(practice::Clef::Treble, 32);
    const float e4Y = layout.diatonicStepToY(practice::Clef::Treble, 30);

    ScopedCom<ID2D1Factory> factory;
    target->GetFactory(factory.put());
    if (!factory) {
        return;
    }

    ScopedCom<ID2D1PathGeometry> path;
    if (FAILED(factory->CreatePathGeometry(path.put())) || !path) {
        return;
    }

    {
        ScopedCom<ID2D1GeometrySink> sink;
        if (SUCCEEDED(path->Open(sink.put())) && sink) {
            // Start inside G4 spiral, curl around G4, rise to top loop above F5, and descend through tail
            sink->BeginFigure(D2D1::Point2F(cx - 0.10f * s, g4Y + 0.15f * s), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(cx + 0.65f * s, g4Y - 0.55f * s),
                D2D1::Point2F(cx + 0.95f * s, e4Y + 0.20f * s),
                D2D1::Point2F(cx + 0.05f * s, e4Y + 0.10f * s)));
            sink->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(cx - 0.95f * s, e4Y),
                D2D1::Point2F(cx - 0.90f * s, b4Y + 0.25f * s),
                D2D1::Point2F(cx + 0.10f * s, f5Y + 0.65f * s)));
            sink->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(cx + 0.72f * s, f5Y - 0.35f * s),
                D2D1::Point2F(cx + 0.52f * s, f5Y - 1.95f * s),
                D2D1::Point2F(cx + 0.02f * s, f5Y - 1.90f * s)));
            sink->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(cx - 0.45f * s, f5Y - 1.80f * s),
                D2D1::Point2F(cx - 0.25f * s, f5Y - 0.20f * s),
                D2D1::Point2F(cx + 0.05f * s, g4Y)));
            sink->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(cx + 0.22f * s, e4Y + 0.85f * s),
                D2D1::Point2F(cx + 0.12f * s, e4Y + 1.85f * s),
                D2D1::Point2F(cx - 0.48f * s, e4Y + 1.75f * s)));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
        }
    }

    brush->SetColor(color);
    target->DrawGeometry(path.get(), brush, 1.85f);

    // Small terminal dot at bottom hook
    target->FillEllipse(
        D2D1::Ellipse(D2D1::Point2F(cx - 0.52f * s, e4Y + 1.55f * s), 0.24f * s, 0.24f * s),
        brush);
}

void drawBassClef(ID2D1HwndRenderTarget* target,
                  ID2D1SolidColorBrush* brush,
                  const PracticeLayout& layout,
                  float cx,
                  const D2D1_COLOR_F& color) {
    const float s = layout.staffLineSpacing();
    const float a3Y = layout.diatonicStepToY(practice::Clef::Bass, 26);
    const float f3Y = layout.diatonicStepToY(practice::Clef::Bass, 24);
    const float g2Y = layout.diatonicStepToY(practice::Clef::Bass, 18);

    brush->SetColor(color);
    const float dotX = cx - 0.62f * s;
    target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, f3Y), 0.34f * s, 0.34f * s), brush);

    ScopedCom<ID2D1Factory> factory;
    target->GetFactory(factory.put());
    if (factory) {
        ScopedCom<ID2D1PathGeometry> path;
        if (SUCCEEDED(factory->CreatePathGeometry(path.put())) && path) {
            {
                ScopedCom<ID2D1GeometrySink> sink;
                if (SUCCEEDED(path->Open(sink.put())) && sink) {
                    sink->BeginFigure(D2D1::Point2F(dotX, f3Y), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddBezier(D2D1::BezierSegment(
                        D2D1::Point2F(cx - 0.55f * s, a3Y - 0.45f * s),
                        D2D1::Point2F(cx + 0.90f * s, a3Y - 0.35f * s),
                        D2D1::Point2F(cx + 0.85f * s, f3Y + 0.35f * s)));
                    sink->AddBezier(D2D1::BezierSegment(
                        D2D1::Point2F(cx + 0.80f * s, f3Y + 1.55f * s),
                        D2D1::Point2F(cx - 0.15f * s, g2Y + 0.15f * s),
                        D2D1::Point2F(cx - 0.78f * s, g2Y + 0.35f * s)));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    sink->Close();
                }
            }
            target->DrawGeometry(path.get(), brush, 2.0f);
        }
    }

    const float twoDotX = cx + 1.25f * s;
    const float dotR = std::max(1.5f, 0.21f * s);
    target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(twoDotX, f3Y - 0.50f * s), dotR, dotR), brush);
    target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(twoDotX, f3Y + 0.50f * s), dotR, dotR), brush);
}

int activeDropdownIndex(PracticeLayout::DropdownKind kind, const practice::PracticeConfig& cfg) {
    switch (kind) {
    case PracticeLayout::DropdownKind::Difficulty:
        return static_cast<int>(cfg.difficulty);
    case PracticeLayout::DropdownKind::TimeSignature:
        return static_cast<int>(cfg.timeSignature);
    case PracticeLayout::DropdownKind::Key:
        return static_cast<int>(cfg.keySelection);
    case PracticeLayout::DropdownKind::Progression:
        return static_cast<int>(cfg.progression);
    case PracticeLayout::DropdownKind::None:
    default:
        return -1;
    }
}

void drawClefNotesGroup(ID2D1HwndRenderTarget* target,
                        ID2D1SolidColorBrush* brush,
                        const PracticeLayout& layout,
                        const practice::PracticeEvent& ev,
                        const std::vector<size_t>& noteIndices,
                        practice::Clef clef,
                        float baseX,
                        bool isActiveTarget) {
    if (noteIndices.empty()) {
        return;
    }

    const float s = layout.staffLineSpacing();
    const float noteRx = std::max(4.5f, 0.64f * s);
    const float noteRy = std::max(3.3f, 0.45f * s);

    struct PositionedNote {
        size_t origIndex = 0;
        practice::StaffNote note{};
        float x = 0.0f;
        float y = 0.0f;
        bool offsetRight = false;
    };

    std::vector<PositionedNote> placed;
    placed.reserve(noteIndices.size());

    int sumSteps = 0;
    int prevStep = -999;
    bool prevOffset = false;

    for (size_t idx : noteIndices) {
        const auto& n = ev.notes[idx];
        sumSteps += n.diatonicStep;

        bool offsetRight = false;
        if (prevStep != -999 && std::abs(n.diatonicStep - prevStep) <= 1 && !prevOffset) {
            offsetRight = true;
        }
        prevStep = n.diatonicStep;
        prevOffset = offsetRight;

        PositionedNote pn;
        pn.origIndex = idx;
        pn.note = n;
        pn.x = baseX + (offsetRight ? noteRx * 1.85f : 0.0f);
        pn.y = layout.diatonicStepToY(clef, n.diatonicStep);
        pn.offsetRight = offsetRight;
        placed.push_back(pn);
    }

    const int midStep = (clef == practice::Clef::Treble) ? 34 : 22; // B4 / D3
    const float avgStep = static_cast<float>(sumSteps) / static_cast<float>(placed.size());
    const bool stemUp = (avgStep < static_cast<float>(midStep));

    // Determine event-group color for the shared stem
    D2D1_COLOR_F stemColor = isActiveTarget ? rgbHex(0x38BDF8) : rgbHex(0xE2E8F0);
    if (ev.status == practice::EventStatus::Hit) {
        stemColor = rgbHex(0x10B981);
    } else if (ev.status == practice::EventStatus::Missed) {
        stemColor = rgbHex(0xEF4444);
    } else if (ev.matchedNoteMask != 0) {
        stemColor = rgbHex(0x7DD3FC);
    }

    // Draw stem connecting all notes in this clef group
    float minY = placed.front().y;
    float maxY = placed.front().y;
    for (const auto& pn : placed) {
        minY = std::min(minY, pn.y);
        maxY = std::max(maxY, pn.y);
    }

    const float stemLen = 3.1f * s;
    const float stemX = stemUp ? (baseX + noteRx * 0.86f) : (baseX - noteRx * 0.86f);
    const float stemY0 = stemUp ? (minY - stemLen) : minY;
    const float stemY1 = stemUp ? maxY : (maxY + stemLen);
    brush->SetColor(stemColor);
    target->DrawLine(D2D1::Point2F(stemX, stemY0), D2D1::Point2F(stemX, stemY1), brush, 1.5f);

    // Track accidental horizontal staggering to avoid collisions on close intervals
    int lastAccStep = -999;
    int accLane = 0;

    D2D1_MATRIX_3X2_F savedTransform{};
    target->GetTransform(&savedTransform);

    for (const auto& pn : placed) {
        D2D1_COLOR_F noteColor = isActiveTarget ? rgbHex(0x38BDF8) : rgbHex(0xE2E8F0);
        if (ev.status == practice::EventStatus::Hit) {
            noteColor = rgbHex(0x10B981);
        } else if (ev.status == practice::EventStatus::Missed) {
            noteColor = rgbHex(0xEF4444);
        } else if (pn.origIndex < 32 && ((ev.matchedNoteMask & (1u << pn.origIndex)) != 0)) {
            noteColor = rgbHex(0x34D399);
        }

        // Ledger lines for out-of-staff notes
        brush->SetColor(rgbHex(0x94A3B8));
        const float ledgerHalfW = noteRx * 1.65f;
        if (clef == practice::Clef::Treble) {
            for (int step = 28; step >= pn.note.diatonicStep; step -= 2) {
                const float ly = layout.diatonicStepToY(clef, step);
                target->DrawLine(D2D1::Point2F(pn.x - ledgerHalfW, ly), D2D1::Point2F(pn.x + ledgerHalfW, ly), brush, 1.25f);
            }
            for (int step = 40; step <= pn.note.diatonicStep; step += 2) {
                const float ly = layout.diatonicStepToY(clef, step);
                target->DrawLine(D2D1::Point2F(pn.x - ledgerHalfW, ly), D2D1::Point2F(pn.x + ledgerHalfW, ly), brush, 1.25f);
            }
        } else {
            for (int step = 16; step >= pn.note.diatonicStep; step -= 2) {
                const float ly = layout.diatonicStepToY(clef, step);
                target->DrawLine(D2D1::Point2F(pn.x - ledgerHalfW, ly), D2D1::Point2F(pn.x + ledgerHalfW, ly), brush, 1.25f);
            }
            for (int step = 28; step <= pn.note.diatonicStep; step += 2) {
                const float ly = layout.diatonicStepToY(clef, step);
                target->DrawLine(D2D1::Point2F(pn.x - ledgerHalfW, ly), D2D1::Point2F(pn.x + ledgerHalfW, ly), brush, 1.25f);
            }
        }

        // Accidental glyph immediately left of notehead
        if (pn.note.accidental != practice::Accidental::None) {
            if (lastAccStep != -999 && std::abs(pn.note.diatonicStep - lastAccStep) <= 3) {
                accLane = (accLane + 1) % 2;
            } else {
                accLane = 0;
            }
            lastAccStep = pn.note.diatonicStep;
            const float accX = baseX - noteRx * 2.0f - static_cast<float>(accLane) * (s * 0.95f);
            drawAccidentalGlyph(target, brush, pn.note.accidental, accX, pn.y, s, noteColor);
        }

        // Tilted oval notehead
        const D2D1_MATRIX_3X2_F rot =
            D2D1::Matrix3x2F::Rotation(-20.0f, D2D1::Point2F(pn.x, pn.y)) * savedTransform;
        target->SetTransform(rot);
        brush->SetColor(noteColor);
        target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(pn.x, pn.y), noteRx, noteRy), brush);
        target->SetTransform(savedTransform);
    }
}

void drawControlsCard(ID2D1HwndRenderTarget* target,
                      ID2D1SolidColorBrush* brush,
                      const GrandStaffTextFormats& formats,
                      const PracticeLayout& layout,
                      const practice::PracticeSession& session,
                      const dsp::PianoParams& pianoParams) {
    const RectF card = layout.practiceControlsRect();
    drawCard(target, brush, card, rgbHex(0x161C27), rgbHex(0x263144), 10.0f);

    const auto& cfg = session.config();
    const auto openDrop = layout.openDropdown();

    const D2D1_COLOR_F btnFill = rgbHex(0x232C3D);
    const D2D1_COLOR_F btnBorder = rgbHex(0x3B4963);
    const D2D1_COLOR_F btnText = rgbHex(0xCBD5E1);
    const D2D1_COLOR_F activeDropBorder = rgbHex(0x38BDF8);

    // Wait / Flow mode toggle
    const bool isWait = (cfg.mode == practice::PracticeModeKind::Wait);
    drawButtonStyled(
        target,
        brush,
        formats.button,
        layout.buttonRect(PracticeLayout::ControlId::ModeWaitToggle),
        isWait ? L"Mode: Wait" : L"Mode: Flow",
        isWait ? rgbHex(0x0C4A6E) : rgbHex(0x78350F),
        isWait ? rgbHex(0x38BDF8) : rgbHex(0xF59E0B),
        isWait ? rgbHex(0xE0F2FE) : rgbHex(0xFEF3C7));

    // BPM - [value] +
    drawButtonStyled(target, brush, formats.button, layout.buttonRect(PracticeLayout::ControlId::BpmDown), L"-", btnFill, btnBorder, btnText);
    wchar_t bpmBuf[32]{};
    std::swprintf(bpmBuf, 32, L"%d BPM", cfg.bpm);
    drawCard(target, brush, layout.bpmValueRect(), rgbHex(0x0F141D), rgbHex(0x263144), 5.0f);
    drawText(target, brush, bpmBuf, layout.bpmValueRect(), formats.center, rgbHex(0xF8FAFC));
    drawButtonStyled(target, brush, formats.button, layout.buttonRect(PracticeLayout::ControlId::BpmUp), L"+", btnFill, btnBorder, btnText);

    // Difficulty dropdown
    drawButtonStyled(
        target,
        brush,
        formats.button,
        layout.buttonRect(PracticeLayout::ControlId::DifficultyDropdown),
        L"Diff: " + utf8ToWide(practice::difficultyLabel(cfg.difficulty)),
        openDrop == PracticeLayout::DropdownKind::Difficulty ? rgbHex(0x172554) : btnFill,
        openDrop == PracticeLayout::DropdownKind::Difficulty ? activeDropBorder : btnBorder,
        btnText,
        true);

    // Time signature dropdown
    drawButtonStyled(
        target,
        brush,
        formats.button,
        layout.buttonRect(PracticeLayout::ControlId::TimeSigDropdown),
        L"Time: " + utf8ToWide(practice::timeSignatureLabel(cfg.timeSignature)),
        openDrop == PracticeLayout::DropdownKind::TimeSignature ? rgbHex(0x172554) : btnFill,
        openDrop == PracticeLayout::DropdownKind::TimeSignature ? activeDropBorder : btnBorder,
        btnText,
        true);

    // Key dropdown
    drawButtonStyled(
        target,
        brush,
        formats.button,
        layout.buttonRect(PracticeLayout::ControlId::KeyDropdown),
        L"Key: " + utf8ToWide(practice::keySelectionLabel(cfg.keySelection)),
        openDrop == PracticeLayout::DropdownKind::Key ? rgbHex(0x172554) : btnFill,
        openDrop == PracticeLayout::DropdownKind::Key ? activeDropBorder : btnBorder,
        btnText,
        true);

    // Progression dropdown
    drawButtonStyled(
        target,
        brush,
        formats.button,
        layout.buttonRect(PracticeLayout::ControlId::ProgressionDropdown),
        L"Prog: " + utf8ToWide(practice::progressionLabel(cfg.progression)),
        openDrop == PracticeLayout::DropdownKind::Progression ? rgbHex(0x172554) : btnFill,
        openDrop == PracticeLayout::DropdownKind::Progression ? activeDropBorder : btnBorder,
        btnText,
        true);

    // Play/Pause & Restart
    const bool running = session.isRunning();
    drawButtonStyled(
        target,
        brush,
        formats.button,
        layout.buttonRect(PracticeLayout::ControlId::PlayPause),
        running ? L"Pause" : L"Play",
        running ? rgbHex(0x0284C7) : rgbHex(0x065F46),
        running ? rgbHex(0x38BDF8) : rgbHex(0x10B981),
        rgbHex(0xFFFFFF));

    drawButtonStyled(
        target,
        brush,
        formats.button,
        layout.buttonRect(PracticeLayout::ControlId::Restart),
        L"Restart",
        btnFill,
        btnBorder,
        btnText);

    // Master Volume - [value] +
    drawText(target, brush, L"Vol", layout.volumeLabelRect(), formats.small, rgbHex(0x94A3B8));
    drawButtonStyled(target, brush, formats.button, layout.buttonRect(PracticeLayout::ControlId::VolumeDown), L"-", btnFill, btnBorder, btnText);
    wchar_t volBuf[24]{};
    const int volPct = static_cast<int>(std::lround(std::clamp(pianoParams.masterGain, 0.0f, 1.0f) * 100.0f));
    std::swprintf(volBuf, 24, L"%d%%", volPct);
    drawCard(target, brush, layout.volumeValueRect(), rgbHex(0x0F141D), rgbHex(0x263144), 5.0f);
    drawText(target, brush, volBuf, layout.volumeValueRect(), formats.center, rgbHex(0x6EE7B7));
    drawButtonStyled(target, brush, formats.button, layout.buttonRect(PracticeLayout::ControlId::VolumeUp), L"+", btnFill, btnBorder, btnText);
}

void drawStaffCard(ID2D1HwndRenderTarget* target,
                   ID2D1SolidColorBrush* brush,
                   const GrandStaffTextFormats& formats,
                   const PracticeLayout& layout,
                   const practice::PracticeSession& session) {
    const RectF card = layout.grandStaffRect();
    const auto& cfg = session.config();
    const auto& ex = session.exercise();
    const auto& stats = session.stats();
    const auto& fb = session.feedback();

    drawCard(target, brush, card, rgbHex(0x161C27), rgbHex(0x263144), 10.0f);

    // Top accent bar tinted by session/feedback state
    D2D1_COLOR_F accent = session.isRunning() ? rgbHex(0x38BDF8, 0.8f) : rgbHex(0x475569, 0.7f);
    if (fb.kind == practice::FeedbackKind::Hit && fb.remainingSeconds > 0.0) {
        accent = rgbHex(0x10B981, 0.95f);
    } else if (fb.kind == practice::FeedbackKind::Miss && fb.remainingSeconds > 0.0) {
        accent = rgbHex(0xEF4444, 0.95f);
    } else if (session.isWaitingAtTarget()) {
        accent = rgbHex(0xF59E0B, 0.90f);
    }
    brush->SetColor(accent);
    target->FillRectangle(
        D2D1::RectF(card.left + 12.0f, card.top + 1.0f, card.right - 12.0f, card.top + 3.0f),
        brush);

    // Header strip
    const RectF hdr = layout.staffHeaderStripRect();
    brush->SetColor(rgbHex(0x263144));
    target->DrawLine(D2D1::Point2F(hdr.left + 10.0f, hdr.bottom), D2D1::Point2F(hdr.right - 10.0f, hdr.bottom), brush, 1.0f);

    std::wstring keyDesc;
    if (cfg.keySelection == practice::KeySelection::Random) {
        keyDesc = L"Key: Random -> " + utf8ToWide(practice::resolvedKeyLabel(ex.resolvedKey));
    } else {
        keyDesc = L"Key: " + utf8ToWide(practice::resolvedKeyLabel(ex.resolvedKey));
    }

    const std::wstring leftInfo =
        utf8ToWide(practice::progressionLabel(ex.progression)) +
        L"   |   " + keyDesc +
        L"   |   " + utf8ToWide(practice::timeSignatureLabel(ex.timeSignature.kind));

    const float statsW = 240.0f;
    const float badgeW = 68.0f;
    const RectF statsRect{hdr.right - 12.0f - statsW, hdr.top + 2.0f, hdr.right - 12.0f, hdr.bottom - 1.0f};
    const RectF badgeRect{statsRect.left - 10.0f - badgeW, hdr.top + 4.0f, statsRect.left - 10.0f, hdr.bottom - 3.0f};
    const RectF leftRect{hdr.left + 14.0f, hdr.top + 2.0f, badgeRect.left - 10.0f, hdr.bottom - 1.0f};

    drawText(target, brush, leftInfo, leftRect, formats.small, rgbHex(0xCBD5E1));

    // Mode / Status badge
    std::wstring statusText = L"PAUSED";
    D2D1_COLOR_F badgeBg = rgbHex(0x1E293B);
    D2D1_COLOR_F badgeBd = rgbHex(0x475569);
    D2D1_COLOR_F badgeFg = rgbHex(0x94A3B8);
    if (session.isFinished()) {
        statusText = L"DONE";
        badgeBg = rgbHex(0x0F2922);
        badgeBd = rgbHex(0x10B981);
        badgeFg = rgbHex(0x6EE7B7);
    } else if (session.isRunning()) {
        if (cfg.mode == practice::PracticeModeKind::Wait) {
            statusText = L"WAIT";
            badgeBg = session.isWaitingAtTarget() ? rgbHex(0x422006) : rgbHex(0x0C4A6E);
            badgeBd = session.isWaitingAtTarget() ? rgbHex(0xF59E0B) : rgbHex(0x38BDF8);
            badgeFg = session.isWaitingAtTarget() ? rgbHex(0xFCD34D) : rgbHex(0xBAE6FD);
        } else {
            statusText = L"FLOW";
            badgeBg = rgbHex(0x422006);
            badgeBd = rgbHex(0xF59E0B);
            badgeFg = rgbHex(0xFCD34D);
        }
    }
    drawCard(target, brush, badgeRect, badgeBg, badgeBd, 5.0f);
    drawText(target, brush, statusText, badgeRect, formats.center, badgeFg);

    // Hit / Miss / Streak readout
    wchar_t statsBuf[96]{};
    std::swprintf(
        statsBuf,
        96,
        L"Hits: %d   |   Misses: %d   |   Streak: %d",
        stats.hitCount,
        stats.missCount,
        stats.streak);
    drawTextAligned(
        target,
        brush,
        statsBuf,
        statsRect,
        formats.small,
        rgbHex(0xE2E8F0),
        DWRITE_TEXT_ALIGNMENT_TRAILING);

    // Staff recessed background well
    const RectF staffWell{card.left + 8.0f, hdr.bottom + 3.0f, card.right - 8.0f, card.bottom - 5.0f};
    drawCard(target, brush, staffWell, rgbHex(0x101520), rgbHex(0x1E293B), 6.0f);

    const RectF clefHdr = layout.clefHeaderRect();
    const RectF clipRect = layout.timelineClipRect();
    const float s = layout.staffLineSpacing();
    const float staffLeftX = clefHdr.left + 16.0f;
    const float staffRightX = clipRect.right;

    // Brace & initial vertical system barline
    drawBrace(target, brush, staffLeftX - 4.0f, layout.trebleTopY(), layout.bassBottomY(), rgbHex(0x94A3B8));
    brush->SetColor(rgbHex(0x64748B));
    target->DrawLine(
        D2D1::Point2F(staffLeftX, layout.trebleTopY()),
        D2D1::Point2F(staffLeftX, layout.bassBottomY()),
        brush,
        1.6f);

    // 5 Treble lines + 5 Bass lines
    brush->SetColor(rgbHex(0x475569));
    for (int i = 0; i < 5; ++i) {
        const float ty = layout.trebleTopY() + static_cast<float>(i) * s;
        target->DrawLine(D2D1::Point2F(staffLeftX, ty), D2D1::Point2F(staffRightX, ty), brush, 1.0f);
        const float by = layout.bassTopY() + static_cast<float>(i) * s;
        target->DrawLine(D2D1::Point2F(staffLeftX, by), D2D1::Point2F(staffRightX, by), brush, 1.0f);
    }

    // Vector Treble & Bass clefs
    const float clefX = staffLeftX + 18.0f;
    drawTrebleClef(target, brush, layout, clefX, rgbHex(0xCBD5E1));
    drawBassClef(target, brush, layout, clefX, rgbHex(0xCBD5E1));

    // Key signature accidentals on both staves
    const auto& keySig = ex.keySignature;
    const practice::Accidental ksAcc =
        (keySig.accidentalsCount > 0) ? practice::Accidental::Sharp
        : (keySig.accidentalsCount < 0) ? practice::Accidental::Flat
        : practice::Accidental::None;
    if (ksAcc != practice::Accidental::None) {
        const float ksStartX = staffLeftX + 38.0f;
        const float ksStepX = 8.0f;
        for (size_t i = 0; i < keySig.staffSteps.size(); ++i) {
            const float ax = ksStartX + static_cast<float>(i) * ksStepX;
            const float ty = layout.diatonicStepToY(practice::Clef::Treble, keySig.staffSteps[i]);
            drawAccidentalGlyph(target, brush, ksAcc, ax, ty, s * 0.92f, rgbHex(0xCBD5E1));
        }
        for (size_t i = 0; i < keySig.bassStaffSteps.size(); ++i) {
            const float ax = ksStartX + static_cast<float>(i) * ksStepX;
            const float by = layout.diatonicStepToY(practice::Clef::Bass, keySig.bassStaffSteps[i]);
            drawAccidentalGlyph(target, brush, ksAcc, ax, by, s * 0.92f, rgbHex(0xCBD5E1));
        }
    }

    // Stacked Time Signature in both staves
    wchar_t numBuf[8]{};
    wchar_t denBuf[8]{};
    std::swprintf(numBuf, 8, L"%d", ex.timeSignature.numerator);
    std::swprintf(denBuf, 8, L"%d", ex.timeSignature.denominator);
    const float tsX0 = clefHdr.left + 106.0f;
    const float tsX1 = clefHdr.right - 4.0f;
    IDWriteTextFormat* tsFmt = formats.center ? formats.center : formats.button;
    drawText(target, brush, numBuf, RectF{tsX0, layout.trebleTopY() - 2.0f, tsX1, layout.trebleTopY() + 2.2f * s}, tsFmt, rgbHex(0xE2E8F0));
    drawText(target, brush, denBuf, RectF{tsX0, layout.trebleTopY() + 1.8f * s, tsX1, layout.trebleBottomY() + 2.0f}, tsFmt, rgbHex(0xE2E8F0));
    drawText(target, brush, numBuf, RectF{tsX0, layout.bassTopY() - 2.0f, tsX1, layout.bassTopY() + 2.2f * s}, tsFmt, rgbHex(0xE2E8F0));
    drawText(target, brush, denBuf, RectF{tsX0, layout.bassTopY() + 1.8f * s, tsX1, layout.bassBottomY() + 2.0f}, tsFmt, rgbHex(0xE2E8F0));

    // Clipped scrolling timeline
    target->PushAxisAlignedClip(toD2D(clipRect), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    const double playheadBeat = session.playheadBeat();

    // Target hit-zone column & vertical line
    const RectF hzRect = layout.hitZoneRect();
    D2D1_COLOR_F hzFill = rgbHex(0x38BDF8, 0.11f);
    D2D1_COLOR_F hzLine = rgbHex(0x38BDF8, 0.85f);
    if (fb.kind == practice::FeedbackKind::Hit && fb.remainingSeconds > 0.0) {
        hzFill = rgbHex(0x10B981, 0.22f);
        hzLine = rgbHex(0x34D399, 0.95f);
    } else if (fb.kind == practice::FeedbackKind::Miss && fb.remainingSeconds > 0.0) {
        hzFill = rgbHex(0xEF4444, 0.22f);
        hzLine = rgbHex(0xF87171, 0.95f);
    } else if (session.isWaitingAtTarget() || fb.kind == practice::FeedbackKind::Waiting) {
        hzFill = rgbHex(0xF59E0B, 0.20f);
        hzLine = rgbHex(0xFBBF24, 0.95f);
    }

    brush->SetColor(hzFill);
    target->FillRectangle(toD2D(hzRect), brush);
    brush->SetColor(hzLine);
    target->DrawLine(
        D2D1::Point2F(layout.hitZoneX(), layout.trebleTopY() - 6.0f),
        D2D1::Point2F(layout.hitZoneX(), layout.bassBottomY() + 6.0f),
        brush,
        2.2f);

    // Barlines & measure numbers
    const float measureNumY = 0.5f * (layout.trebleBottomY() + layout.bassTopY()) - 8.0f;
    for (const auto& bar : ex.barlines) {
        const float bx = layout.beatToX(bar.beat, playheadBeat);
        if (bx < clipRect.left - 36.0f || bx > clipRect.right + 36.0f) {
            continue;
        }
        brush->SetColor(rgbHex(0x475569));
        target->DrawLine(
            D2D1::Point2F(bx, layout.trebleTopY()),
            D2D1::Point2F(bx, layout.bassBottomY()),
            brush,
            1.2f);

        wchar_t mBuf[16]{};
        std::swprintf(mBuf, 16, L"M%d", bar.measureNumber);
        drawText(
            target,
            brush,
            mBuf,
            RectF{bx + 4.0f, measureNumY, bx + 42.0f, measureNumY + 16.0f},
            formats.small,
            rgbHex(0x64748B));
    }

    // Identify earliest Pending event so it can receive subtle target highlight
    size_t earliestPending = ex.events.size();
    for (size_t i = 0; i < ex.events.size(); ++i) {
        if (ex.events[i].status == practice::EventStatus::Pending) {
            earliestPending = i;
            break;
        }
    }

    // Scrolling musical events
    for (size_t evIdx = 0; evIdx < ex.events.size(); ++evIdx) {
        const auto& ev = ex.events[evIdx];
        const float exX = layout.beatToX(ev.beatStart, playheadBeat);
        if (exX < clipRect.left - 64.0f || exX > clipRect.right + 64.0f) {
            continue;
        }

        // Chord symbol above treble staff
        if (!ev.chordLabel.empty()) {
            D2D1_COLOR_F chordColor = rgbHex(0x93C5FD);
            if (ev.status == practice::EventStatus::Hit) {
                chordColor = rgbHex(0x34D399);
            } else if (ev.status == practice::EventStatus::Missed) {
                chordColor = rgbHex(0xFCA5A5);
            }
            drawText(
                target,
                brush,
                utf8ToWide(ev.chordLabel),
                RectF{exX - 24.0f, clipRect.top + 1.0f, exX + 64.0f, clipRect.top + 16.0f},
                formats.small,
                chordColor);
        }

        std::vector<size_t> trebleIndices;
        std::vector<size_t> bassIndices;
        for (size_t ni = 0; ni < ev.notes.size(); ++ni) {
            if (ev.notes[ni].clef == practice::Clef::Treble) {
                trebleIndices.push_back(ni);
            } else {
                bassIndices.push_back(ni);
            }
        }

        const bool isActiveTarget = (evIdx == earliestPending);
        drawClefNotesGroup(target, brush, layout, ev, trebleIndices, practice::Clef::Treble, exX, isActiveTarget);
        drawClefNotesGroup(target, brush, layout, ev, bassIndices, practice::Clef::Bass, exX, isActiveTarget);
    }

    // Floating feedback pill near hit zone
    const bool showFeedback =
        (fb.kind == practice::FeedbackKind::Waiting) ||
        (fb.kind != practice::FeedbackKind::None && fb.remainingSeconds > 0.0);
    if (showFeedback) {
        std::wstring fbText;
        D2D1_COLOR_F pillBg = rgbHex(0x0F2922);
        D2D1_COLOR_F pillBd = rgbHex(0x10B981);
        D2D1_COLOR_F pillFg = rgbHex(0x6EE7B7);

        if (fb.kind == practice::FeedbackKind::Hit) {
            fbText = L"HIT!";
            pillBg = rgbHex(0x064E3B);
            pillBd = rgbHex(0x10B981);
            pillFg = rgbHex(0xA7F3D0);
        } else if (fb.kind == practice::FeedbackKind::Miss) {
            fbText = L"MISS";
            pillBg = rgbHex(0x450A0A);
            pillBd = rgbHex(0xEF4444);
            pillFg = rgbHex(0xFECACA);
        } else {
            fbText = L"PLAY";
            pillBg = rgbHex(0x451A03);
            pillBd = rgbHex(0xF59E0B);
            pillFg = rgbHex(0xFDE68A);
        }

        const float pillY = 0.5f * (layout.trebleBottomY() + layout.bassTopY()) - 10.0f;
        const RectF pill{layout.hitZoneX() + 18.0f, pillY, layout.hitZoneX() + 72.0f, pillY + 20.0f};
        drawCard(target, brush, pill, pillBg, pillBd, 8.0f);
        drawText(target, brush, fbText, pill, formats.center, pillFg);
    }

    target->PopAxisAlignedClip();
}

void drawDropdownOverlay(ID2D1HwndRenderTarget* target,
                         ID2D1SolidColorBrush* brush,
                         const GrandStaffTextFormats& formats,
                         const PracticeLayout& layout,
                         const practice::PracticeSession& session) {
    const auto openKind = layout.openDropdown();
    if (openKind == PracticeLayout::DropdownKind::None) {
        return;
    }

    const RectF panel = layout.dropdownPanelRect();
    if (panel.width() <= 0.0f || panel.height() <= 0.0f) {
        return;
    }

    // Subtle elevation shadow
    const RectF shadow{panel.left + 3.0f, panel.top + 4.0f, panel.right + 3.0f, panel.bottom + 4.0f};
    brush->SetColor(rgbHex(0x05080D, 0.72f));
    target->FillRoundedRectangle(D2D1::RoundedRect(toD2D(shadow), 8.0f, 8.0f), brush);

    drawCard(target, brush, panel, rgbHex(0x1B2434), rgbHex(0x38BDF8), 8.0f);

    const auto itemRects = layout.dropdownItemRects();
    const int selectedIdx = activeDropdownIndex(openKind, session.config());
    IDWriteTextFormat* itemFmt = formats.small ? formats.small : formats.body;

    for (size_t i = 0; i < itemRects.size(); ++i) {
        const RectF& ir = itemRects[i];
        const bool isSelected = (static_cast<int>(i) == selectedIdx);
        if (isSelected) {
            drawCard(target, brush, ir, rgbHex(0x0284C7), rgbHex(0x38BDF8), 5.0f);
        }
        const std::wstring label = utf8ToWide(layout.dropdownItemLabel(static_cast<int>(i)));
        drawText(
            target,
            brush,
            label,
            RectF{ir.left + 8.0f, ir.top, ir.right - 8.0f, ir.bottom},
            itemFmt,
            isSelected ? rgbHex(0xFFFFFF) : rgbHex(0xE2E8F0));
    }
}

} // namespace

void GrandStaffRenderer::draw(ID2D1HwndRenderTarget* target,
                              ID2D1SolidColorBrush* brush,
                              const GrandStaffTextFormats& formats,
                              const PracticeLayout& layout,
                              const practice::PracticeSession& session,
                              const dsp::PianoParams& pianoParams) {
    if (!target || !brush) {
        return;
    }
    if (layout.practiceControlsRect().width() <= 0.0f || layout.grandStaffRect().width() <= 0.0f) {
        return;
    }

    drawControlsCard(target, brush, formats, layout, session, pianoParams);
    drawStaffCard(target, brush, formats, layout, session);
    drawDropdownOverlay(target, brush, formats, layout, session);
}

} // namespace isynth::gui
