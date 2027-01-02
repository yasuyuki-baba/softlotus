#pragma once

#include "Palette.h"
#include "../ParameterText.h"
#include "../SoftLotus.h"
#include "ParameterControl.h"

// Wide hit targets and fixed label/value columns for precise Advanced editing.
class AdvancedSlider : public softlotus::ui::ParameterSlider
{
public:
    AdvancedSlider (const iplug::igraphics::IRECT& bounds, int parameter, const char* label,
                    const iplug::igraphics::IVStyle& style)
        : softlotus::ui::ParameterSlider (bounds, parameter, label, style, true,
            iplug::igraphics::EDirection::Horizontal, iplug::igraphics::DEFAULT_GEARING, 6.f, 3.f) {}

    void Draw (iplug::igraphics::IGraphics& g) override
    {
        using namespace softlotus::effects;
        const int id = GetParamIdx() - softlotus::parameterCount;
        const double value = GetParam()->FromNormalized (GetValue());
        if (id == delayPan)
        {
            const int pan = std::lround (value);
            if (pan) mValueStr.SetFormatted (16, "%c%d", pan < 0 ? 'L' : 'R', std::abs (pan));
            else mValueStr.Set ("L=R");
        }
        else if (id == eqHigh || id == eqLow || id == compAttack || id == delayLeft || id == delayRight || id == reverbDelay || id == symSpeed)
            mValueStr.SetFormatted (24, "%.1f %s", value, fxSpecs[id].unit);
        IVSliderControl::Draw (g);
    }

    void OnResize() override
    {
        IVSliderControl::OnResize();
        mLabelBounds = mRECT.GetFromLeft (104.f);
        mValueBounds = mRECT.GetFromRight (76.f);
        mWidgetBounds = mRECT;
        mWidgetBounds.L += 106.f;
        mWidgetBounds.R -= 78.f;
        mTrackBounds = mWidgetBounds.GetPadded (-6.f).GetMidVPadded (1.5f);
        SetTargetRECT (mRECT);
    }
};

// Keep both DAW bindings. Editing the sum only needs trim outside the original range.
class ThresholdSlider final : public AdvancedSlider
{
public:
    ThresholdSlider (const iplug::igraphics::IRECT& bounds, int base, int trim, const iplug::igraphics::IVStyle& style)
        : AdvancedSlider (bounds, base, "Threshold", style)
    {
        SetNVals (2);
        SetParamIdx (trim, 1);
    }
    // IVSliderControl refreshes a single parameter display. We draw the sum instead.
    void SetDirty (bool push = true, int index = iplug::kNoValIdx) override { IControl::SetDirty (push, index); }

    void Draw (iplug::igraphics::IGraphics& g) override
    {
        mValueStr.SetFormatted (16, "%.0f dB", total());
        IVSliderControl::Draw (g);
    }

    void DrawWidget (iplug::igraphics::IGraphics& g) override
    {
        const auto filled = mTrackBounds.FracRect (mDirection, static_cast<float> ((total() + 60.) / 60.));
        DrawTrack (g, filled);
        DrawHandle (g, { filled.R - 6, filled.MH() - 6, filled.R + 6, filled.MH() + 6 });
    }

    void OnMouseDown (float x, float y, const iplug::igraphics::IMouseMod&) override
    {
        dragging = !mValueBounds.Contains (x, y) && mWidgetBounds.Contains (x, y);
        if (mValueBounds.Contains (x, y))
        {
            WDL_String text;
            text.SetFormatted (16, "%.0f", total());
#ifdef SOFTLOTUS_IPAD
            softlotus::ui::ipad::prompt (*GetUI(), "Threshold (dB)", text.Get(), true,
                [this] (const char* input) { OnTextEntryCompletion (input, iplug::kNoValIdx); });
#else
            GetUI()->CreateTextEntry (*this, mStyle.valueText, mValueBounds, text.Get(), iplug::kNoValIdx);
#endif
        }
        else if (dragging) drag (x);
    }
    void OnMouseDrag (float x, float, float, float, const iplug::igraphics::IMouseMod&) override { if (dragging) drag (x); }
    void OnMouseUp (float, float, const iplug::igraphics::IMouseMod&) override { dragging = false; }
    bool IsHit (float x, float y) const override
    {
        return mWidgetBounds.Contains (x, y) || mValueBounds.Contains (x, y);
    }
    void OnMouseWheel (float, float, const iplug::igraphics::IMouseMod&, float d) override { if (d != 0) apply (total() + (d > 0 ? 1 : -1)); }
    void OnMouseDblClick (float, float, const iplug::igraphics::IMouseMod&) override { apply (-40); }
    void OnTextEntryCompletion (const char* text, int) override
    {
        if (const auto db = softlotus::parseParameterText (text, "dB")) apply (*db);
    }

private:
    bool dragging = false;
    double total() const { return GetParam()->FromNormalized (GetValue()) + GetParam (1)->FromNormalized (GetValue (1)); }
    void drag (float x) { apply (60. * (x - mTrackBounds.R) / mTrackBounds.W(), true); }
    void apply (double db, bool inDrag = false)
    {
        db = std::clamp (std::round (db), -60., 0.);
        const double base = std::clamp (db, -48., -6.);
        // IGraphics already brackets the entire mouse drag for both parameters.
        const std::array targets { GetParam()->ToNormalized (base), GetParam (1)->ToNormalized (db - base) };
        const auto edit = static_cast<SoftLotus*> (GetDelegate())->editParameters();
        for (int i = 0; i < 2; ++i)
        {
            if (targets[i] == GetValue (i)) continue;
            if (!inDrag) GetDelegate()->BeginInformHostOfParamChangeFromUI (GetParamIdx (i));
            SetValueFromUserInput (targets[i], i);
            if (!inDrag) GetDelegate()->EndInformHostOfParamChangeFromUI (GetParamIdx (i));
        }
    }
};

// Preserve custom ratios when recalling a session or applying automation.
class AdvancedMenu final : public iplug::igraphics::IControl
{
public:
    AdvancedMenu (const iplug::igraphics::IRECT& bounds, int highDecay)
        : IControl (bounds, highDecay), label ("High Decay")
    {
        for (const char* item : { "1", "2", "3", "4", "5", "6", "7", "8", "9", "10" })
            menu.AddItem (item);
    }

    AdvancedMenu (const iplug::igraphics::IRECT& bounds, int parameter, const char* name)
        : IControl (bounds, parameter), label (name)
    {
        for (const char* item : softlotus::effects::delayNotes) menu.AddItem (item);
    }

    AdvancedMenu (const iplug::igraphics::IRECT& bounds, int ratio, int infinity)
        : IControl (bounds, { ratio, infinity }), label ("Ratio")
    {
        menu.AddItem ("2:1");
        menu.AddItem ("4:1");
        menu.AddItem ("8:1");
        menu.AddItem ("\xE2\x88\x9E:1");
    }

    void Draw (iplug::igraphics::IGraphics& g) override
    {
        using namespace iplug::igraphics;
        const auto box = mRECT.GetReducedFromLeft (106.f);
        const auto text = IText (14.f, softlotus::ui::palette::label).WithAlign (EAlign::Near);
        g.DrawText (text, label, mRECT.GetFromLeft (104.f), &mBlend);
        g.FillRoundRect (softlotus::ui::palette::background, box, 4.f, &mBlend);
        g.DrawRoundRect (softlotus::ui::palette::border, box, 4.f, &mBlend);
        const int index = selected();
        WDL_String custom;
        if (index < 0)
            custom.SetFormatted (24, "%.1f:1", GetParam()->FromNormalized (GetValue()));
        g.DrawText (text, index < 0 ? custom.Get() : menu.GetItem (index)->GetText(),
                    box.GetReducedFromLeft (8.f).GetReducedFromRight (20.f), &mBlend);
        const float x = box.R - 12.f, y = box.MH();
        g.FillTriangle (softlotus::ui::palette::accent, x - 4, y - 2, x + 4, y - 2, x, y + 3, &mBlend);
    }

    void OnMouseDown (float, float, const iplug::igraphics::IMouseMod&) override
    {
        menu.CheckItemAlone (selected());
        GetUI()->CreatePopupMenu (*this, menu, mRECT.GetReducedFromLeft (106.f));
    }

    void OnPopupMenuSelection (iplug::igraphics::IPopupMenu* selection, int) override
    {
        if (!selection) return;
        const int index = selection->GetChosenItemIdx();
        if (index < 0 || index >= menu.NItems()) return;
        const auto edit = static_cast<SoftLotus*> (GetDelegate())->editParameters();
        if (NVals() == 1)
            SetValueFromUserInput (double (index) / (menu.NItems() - 1));
        else
        {
            if (index < 3)
                SetValueFromUserInput (GetParam()->ToNormalized (ratios[index]), 0);
            SetValueFromUserInput (index == 3 ? 1. : 0., 1);
        }
    }

private:
    int selected() const
    {
        if (NVals() == 1) return std::lround (GetValue() * (menu.NItems() - 1));
        if (GetValue (1) >= 0.5) return 3;
        const double ratio = GetParam()->FromNormalized (GetValue());
        for (int i = 0; i < 3; ++i)
            if (std::abs (ratio - ratios[i]) < 0.0001) return i;
        return -1;
    }

    static constexpr std::array ratios { 2, 4, 8 };
    const char* label;
    iplug::igraphics::IPopupMenu menu;
};
