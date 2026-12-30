#pragma once

#include "../ui/Palette.h"
#include "SignalFlow.h"
#include "IControl.h"

class SignalFlowControl final : public iplug::igraphics::IControl
{
public:
    SignalFlowControl (const iplug::igraphics::IRECT& bounds, SoftLotus& plugin)
        : IControl (bounds), plugin (plugin) {}

    void sync (const std::array<bool, softlotus::effects::fxParameterCount>& switches)
    {
        active = switches;
        route = softlotus::Routing::from (switches);
        SetDirty (false);
    }

    void Draw (iplug::igraphics::IGraphics& g) override
    {
        using namespace iplug::igraphics;
        const IColor mint = softlotus::ui::palette::accent, muted { 255, 157, 170, 170 }, dry { 255, 194, 180, 225 };
        const float y = mRECT.T + 44, start = mRECT.L + 42, end = mRECT.R - 88;
        const auto link = [&] (float a, float b, float h) { g.DrawLine (muted, a, h, b, h); };
        g.DrawText (IText (14, muted), "IN", IRECT (mRECT.L, y-12, start-8, y+12));
        g.DrawText (IText (14, mint), "MIX", IRECT (end+6, y-12, end+42, y+12));
        link (end+42, end+56, y);
        g.FillTriangle (mint, end+51, y-3, end+51, y+3, end+57, y);
        g.DrawText (IText (14, muted), "OUT", IRECT (end+56, y-12, mRECT.R, y+12));
        const float top = mRECT.T + 7;
        g.DrawLine (dry, start, y, start, top);
        g.DrawLine (dry, start, top, mRECT.MW()-22, top);
        g.DrawText (IText (13, dry), "DRY", mRECT.GetFromTop (14));
        g.DrawLine (dry, mRECT.MW()+22, top, end+24, top);
        g.DrawLine (dry, end+24, top, end+24, y-12);
        link (start-8, end+6, y);
        if (route.parallel())
        {
            const float x = start + (route.preReverb ? 3 : 2) * pitch();
            const float right = x + pitch();
            g.DrawLine (muted, x, y-14, x, y+14);
            g.DrawLine (muted, right, y-14, right, y+14);
            for (float h : { y-14, y+14 }) link (x, right, h);
        }
        for (auto stage : softlotus::visualization::signalFlow (route))
        {
            const auto box = rect (stage);
            const bool on = active[stage.toggle];
            g.FillRoundRect (on ? IColor { 255, 65, 158, 148 } : softlotus::ui::palette::panel, box, 5);
            g.DrawRoundRect (on ? mint : muted, box, 5);
            if (on)
            {
                g.FillCircle ({ 34, 255, 88, 103 }, box.L+11, box.MH(), 6);
                g.FillCircle ({ 255, 23, 19, 30 }, box.L+11, box.MH(), 4);
                g.FillCircle ({ 255, 255, 88, 103 }, box.L+11, box.MH(), 3);
                g.FillCircle ({ 210, 255, 242, 246 }, box.L+10.5f, box.MH()-.5f, 1.4f);
            }
            else g.DrawCircle (muted, box.L+11, box.MH(), 3);
            g.DrawText (IText (14, on ? IColor { 255, 9, 28, 32 } : muted), label (stage.toggle), box.GetReducedFromLeft (8));
        }
    }

    void OnMouseDown (float x, float y, const iplug::igraphics::IMouseMod& mod) override
    {
        if (!mod.L) return;
        for (auto stage : softlotus::visualization::signalFlow (route))
        {
            if (!rect (stage).Contains (x, y)) continue;
            const int id = offset + stage.toggle;
            plugin.BeginInformHostOfParamChangeFromUI (id);
            plugin.GetUI()->GetControlWithTag (id)->SetValueFromUserInput (plugin.GetParam (id)->Value() >= .5 ? 0. : 1.);
            plugin.EndInformHostOfParamChangeFromUI (id);
            return;
        }
    }

private:
    static constexpr int offset = softlotus::parameterCount;
    SoftLotus& plugin;
    std::array<bool, softlotus::effects::fxParameterCount> active {};
    softlotus::Routing route;

    float pitch() const { return (mRECT.W()-130) / (route.parallel() ? 4 : 5); }

    iplug::igraphics::IRECT rect (softlotus::visualization::FlowStage stage) const
    {
        const float x = mRECT.L + 42 + (stage.column + .5f) * pitch();
        const float y = mRECT.T + 44 + stage.lane * 14;
        const float w = pitch() * .5f - 12, h = stage.lane ? 12 : 14;
        return { x-w, y-h, x+w, y+h };
    }

    const char* label (softlotus::effects::FXParameter id) const
    {
        using namespace softlotus::effects;
        switch (id)
        {
            case compOn: return "COMP";
            case eqOn: return "EQ";
            case delayOn: return "DELAY";
            case reverbOn: return "REVERB";
            case symOn: return "SYMPHONIC";
            default: return "";
        }
    }
};
