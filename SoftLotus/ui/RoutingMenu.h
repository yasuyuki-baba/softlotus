#pragma once

#include "EditorLayout.h"
#ifdef SOFTLOTUS_IPAD
#include "IPadEditor.h"
#endif
#include "Palette.h"
#include "../visualization/SignalFlow.h"
#include "IControl.h"

namespace softlotus::ui
{
class RoutingMenu final : public iplug::igraphics::IControl
{
    using Rect = iplug::igraphics::IRECT;

public:
    RoutingMenu (const Rect& bounds, SoftLotus& plugin) : IControl (bounds), plugin (plugin) {}

    void open()
    {
        hover = -1;
        Hide (false);
#ifdef SOFTLOTUS_IPAD
        ipad::reveal (*GetUI(), menu().GetPadded (8.f));
#endif
    }

    void Draw (iplug::igraphics::IGraphics& g) override
    {
        using namespace iplug::igraphics;
        using namespace effects;
        const auto box = menu();
        g.FillRect ({ 96, 0, 0, 0 }, mRECT);
        g.FillRoundRect (palette::panel, box, 8);
        g.DrawRoundRect (palette::border, box, 8);
        g.DrawText (IText (16, palette::label).WithAlign (EAlign::Near), "Signal routing",
                    box.GetFromTop (40).GetReducedFromLeft (18));
        const float x = box.R - 21, y = box.T + 20;
        g.DrawLine (palette::muted, x-5, y-5, x+5, y+5);
        g.DrawLine (palette::muted, x-5, y+5, x+5, y-5);
        const auto current = Routing::fromSwitches (on (parallelOn), on (reverbFirst), on (modPre));
        for (int i = 0; i < int (routingChoices.size()); ++i)
        {
            const auto r = row (i);
            const auto route = routingChoices[i];
            const bool selected = current == route;
            const auto color = selected ? palette::accent : palette::muted;
            g.FillRoundRect (hover == i ? IColor { 255, 51, 66, 72 } : palette::background, r, 4);
            if (selected) g.DrawRoundRect (color, r, 4);
            g.DrawCircle (color, r.L + 17, r.MH(), 5);
            if (selected) g.FillCircle (color, r.L + 17, r.MH(), 3);
            const bool parallel = route.parallel(), pre = route.preReverb;
            const auto path = r.GetReducedFromLeft (33).GetReducedFromRight (10);
            const float step = path.W() / (parallel ? 2 : 3);
            const float mid = path.MH();
            const float split = path.L + step;
            if (parallel)
            {
                g.DrawLine (color, split, mid-11, split, mid+11);
                for (float h : { mid-11, mid+11 })
                    g.DrawLine (color, split, h, split + (pre ? 15 : -15), h);
            }
            for (int j = 1; j < (parallel ? 2 : 3); ++j)
            {
                const float cx = path.L + j * step + (parallel ? (pre ? -6 : 6) : 0);
                g.DrawLine (color, cx-5, mid, cx+4, mid);
                g.FillTriangle (color, cx+4, mid, cx, mid-3, cx, mid+3);
            }
            for (auto stage : visualization::signalFlow (route))
            {
                if (stage.column < 2) continue;
                const float cx = path.L + (stage.column - 1.5f) * step;
                const float cy = mid + stage.lane * 11;
                const float w = step * .5f - 12, h = stage.lane ? 10 : 13;
                Rect node { cx-w, cy-h, cx+w, cy+h };
                g.FillRoundRect (selected ? palette::accent : palette::panel, node, 3);
                const char* name = stage.toggle == delayOn ? "Delay" : stage.toggle == reverbOn ? "Reverb" : "Symphonic";
                g.DrawText (IText (14, selected ? palette::background : palette::label), name, node);
            }
        }
    }

    void OnMouseOver (float x, float y, const iplug::igraphics::IMouseMod&) override
    {
        const int index = hit (x, y);
        if (index != hover) { hover = index; SetDirty (false); }
    }

    bool OnKeyDown (float, float, const iplug::IKeyPress& key) override
    {
        if (key.VK != iplug::kVK_ESCAPE) return false;
        Hide (true);
        return true;
    }

    void OnMouseDown (float x, float y, const iplug::igraphics::IMouseMod& mod) override
    {
        using namespace effects;
        const int index = hit (x, y);
        Hide (true);
        if (!mod.L || index < 0) return;
        const auto edit = plugin.editParameters();
        routingChoices[index].apply ([&] (FXParameter param, bool target) {
            if (target == on (param)) return;
            const int id = offset + param;
            plugin.BeginInformHostOfParamChangeFromUI (id);
            plugin.SendParameterValueFromUI (id, target ? 1. : 0.);
            plugin.EndInformHostOfParamChangeFromUI (id);
        });
    }

private:
    bool on (effects::FXParameter id) const { return plugin.GetParam (offset + id)->Value() >= .5; }
    Rect menu() const
    {
        const float top = std::min (124.f, mRECT.B - 368.f);
        return { mRECT.R - 454, top, mRECT.R - 24, top + 360 };
    }
    Rect row (int index) const
    {
        return menu().GetReducedFromTop (40 + 52 * index).GetFromTop (52).GetHPadded (-10).GetVPadded (-2);
    }
    int hit (float x, float y) const
    {
        for (int i = 0; i < int (routingChoices.size()); ++i)
            if (row (i).Contains (x, y)) return i;
        return -1;
    }
    SoftLotus& plugin;
    int hover = -1;
};

class RoutingButton final : public iplug::igraphics::IControl
{
public:
    RoutingButton (const iplug::igraphics::IRECT& bounds, RoutingMenu& menu)
        : IControl (bounds), menu (menu) {}

    void Draw (iplug::igraphics::IGraphics& g) override
    {
        using namespace iplug::igraphics;
        g.FillRoundRect (palette::panel, mRECT, 4);
        g.DrawRoundRect (GetMouseIsOver() ? palette::accent : palette::border, mRECT, 4);
        g.DrawText (IText (15, palette::label), "Routing", mRECT.GetReducedFromRight (14));
        const float x = mRECT.R - 13, y = mRECT.MH();
        g.FillTriangle (palette::accent, x-4, y-2, x+4, y-2, x, y+3);
    }

    void OnMouseDown (float, float, const iplug::igraphics::IMouseMod& mod) override
    {
        if (mod.L) menu.open();
    }
private:
    RoutingMenu& menu;
};
}
