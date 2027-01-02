#include "../PresetPaths.h"
#include "../SoftLotus.h"

#if IPLUG_EDITOR
#ifdef IGRAPHICS_NANOVG
#include "nanovg.h"
#endif
#include "SoftLotusLogo.h"
#include "Palette.h"
#include "about/AboutPanel.h"
#include "PresetControl.h"
#include "AdvancedControls.h"
#include "ParameterControl.h"
#include "EditorLayout.h"
#ifdef SOFTLOTUS_IPAD
#include "IPadEditor.h"
#endif
#include "RoutingMenu.h"
#include "../visualization/DiffusionControl.h"
#include "../visualization/SignalFlowControl.h"

using namespace iplug::igraphics;
using namespace softlotus::effects;
using namespace softlotus::ui;

namespace
{
// Keep the light accent for active controls and use dark ink on it.
const auto& selectedInk = palette::background;

#ifdef OS_LINUX
// The Linux display timer in the pinned iPlug2 fork collects dirty regions
// without clearing them. Acknowledge them on the first draw of each frame.
class EditorBackground final : public IPanelControl
{
public:
    using IPanelControl::IPanelControl;
    void Draw (IGraphics& graphics) override
    {
        graphics.SetAllControlsClean();
        IPanelControl::Draw (graphics);
    }
};
#endif

class LogoButton final : public IControl
{
public:
    LogoButton (const IRECT& bounds, const ISVG& image) : IControl (bounds), logo (image)
    {
        mDblAsSingleClick = true;
        SetTooltip ("About Soft Lotus");
    }

    void Draw (IGraphics& g) override
    {
        if (logo.IsValid()) g.DrawSVG (logo, mRECT);
        else g.DrawText (IText (19.f, palette::label), PLUG_NAME, mRECT);
    }

    void OnMouseDown (float, float, const IMouseMod& mod) override
    {
        if (mod.L) GetUI()->GetControlWithTag (aboutTag)->As<babab::AboutPanel>()->Open();
    }

    void OnMouseOver (float x, float y, const IMouseMod& mod) override
    {
        if (!GetMouseIsOver()) GetUI()->SetMouseCursor (ECursor::HAND);
        IControl::OnMouseOver (x, y, mod);
    }

    void OnMouseOut() override
    {
        if (GetMouseIsOver()) GetUI()->SetMouseCursor();
        IControl::OnMouseOut();
    }

private:
    ISVG logo;
};

// Match the ten Advanced menu choices without changing host automation resolution.
class ToneKnob final : public BasicKnob
{
public:
    using BasicKnob::BasicKnob;

    void SetDirty (bool push, int index = iplug::kNoValIdx) override
    {
        if (push) SetValue (std::round (GetValue() * 9.) / 9.);
        BasicKnob::SetDirty (push, index);
    }

    void OnMouseWheel (float, float, const IMouseMod&, float delta) override
    {
        if (delta == 0) return;
        const double next = std::clamp (GetValue() + std::copysign (1. / 9., delta), 0., 1.);
        SetValueFromUserInput (next);
    }
};

class EditorTabs final : public IVTabSwitchControl
{
public:
    using IVTabSwitchControl::IVTabSwitchControl;
    void DrawButtonText (IGraphics& g, const IRECT& bounds, bool selected, bool,
                         ETabSegment, bool, const char* text) override
    {
        g.DrawText (selected ? mStyle.valueText.WithFGColor (selectedInk) : mStyle.valueText,
                    text, bounds, &mBlend);
    }
};

class StageSwitch final : public IVToggleControl
{
public:
    using IVToggleControl::IVToggleControl;
#ifdef SOFTLOTUS_IPAD
    void OnTouchCancelled (float x, float y, const IMouseMod& mod) override
    {
        OnMouseUp (x, y, mod);
        GetDelegate()->EndInformHostOfParamChangeFromUI (GetParamIdx());
    }
#endif
    void DrawValue (IGraphics& g, bool hover) override
    {
        if (GetValue() <= .5) return IVToggleControl::DrawValue (g, hover);
        if (hover) g.FillRect (GetColor (kHL), mValueBounds, &mBlend);
        g.DrawText (mStyle.valueText.WithFGColor (selectedInk), mOnText.Get(), mValueBounds, &mBlend);
    }
};

void resizeEditor (IGraphics* graphics, const EditorLayout& layout, const IRECT& bounds)
{
    graphics->GetBackgroundControl()->SetTargetAndDrawRECTs (bounds);
    // A menu opened in Basic may have cached the shorter editor bounds.
    if (auto* menu = graphics->GetPopupMenuControl()) menu->SetMaxBounds (bounds);
    graphics->GetControlWithTag (diagramTag)->SetTargetAndDrawRECTs (layout.diagramBounds);
    graphics->GetControlWithTag (logoTag)->SetTargetAndDrawRECTs (layout.logoBounds);
    graphics->GetControlWithTag (presetTag)->SetTargetAndDrawRECTs (layout.presetBounds);
    graphics->GetControlWithTag (routingTag)->SetTargetAndDrawRECTs (layout.routingBounds);
    graphics->GetControlWithTag (routeMenuTag)->SetTargetAndDrawRECTs (bounds);
    graphics->GetControlWithTag (flowTag)->SetTargetAndDrawRECTs (layout.flowBounds);
    graphics->GetControlWithTag (tabTag)->SetTargetAndDrawRECTs (layout.tabBounds);
    graphics->GetControlWithTag (comparisonTag)->SetTargetAndDrawRECTs (layout.comparisonBounds);
    graphics->GetControlWithTag (copyTag)->SetTargetAndDrawRECTs (layout.copyBounds);
    graphics->GetControlWithTag (parallelMarkerTag)->SetTargetAndDrawRECTs (layout.parallelMarker);
    for (int i : order)
        graphics->GetControlWithTag (i)->SetTargetAndDrawRECTs (layout.advanced[i]);
    for (int i = 0; i <= mixTag - motionTag; ++i)
    {
        graphics->GetControlWithTag (motionTag + i)->SetTargetAndDrawRECTs (layout.basic[i]);
    }
    for (int i = 0; i < static_cast<int> (titles.size()); ++i)
    {
        graphics->GetControlWithTag (panelTag + i)->SetTargetAndDrawRECTs (layout.panels[i]);
        graphics->GetControlWithTag (headingTag + i)->SetTargetAndDrawRECTs (layout.headings[i]);
    }
}

// Keep editor labels independent of the parameter names exposed to hosts.
const char* sliderLabel (int id)
{
    switch (id)
    {
        case softlotus::preDelay: return "Chain PreDelay";
        case offset + reverbDelay: return "PreDelay";
        case offset + reverbMix: return "Mix";
        case offset + parallelMix: return "Parallel Mix";
        case offset + parallelLevel: return "Parallel Level";
        case offset + outputMix: return "Output Mix";
        default: return id < offset ? softlotus::parameterSpecs[id].name : fxSpecs[id - offset].name;
    }
}

void attachAdvancedControls (IGraphics* graphics, const EditorLayout& layout, const IVStyle& style)
{
    for (int i : order)
    {
        if (i == offset + compRatio)
            graphics->AttachControl (new AdvancedMenu (layout.advanced[i], i, offset + compInfiniteRatio), i);
        else if (i == offset + delaySync)
            graphics->AttachControl (new StageSwitch (layout.advanced[i], i, "",
                style.WithShowLabel(false), "Sync", "Sync"), i);
        else if (i == offset + delayLeftNote || i == offset + delayRightNote)
            graphics->AttachControl (new AdvancedMenu (layout.advanced[i], i, sliderLabel (i)), i);
        else if (i == offset + reverbHigh)
            graphics->AttachControl (new AdvancedMenu (layout.advanced[i], i), i);
        else if (i >= softlotus::parameterCount
            && std::string_view (softlotus::effects::fxSpecs[i - softlotus::parameterCount].name) == "ON")
            graphics->AttachControl (new StageSwitch (layout.advanced[i], i, "",
                style.WithShowLabel(false), "OFF", "ON"), i);
        else
        {
            const auto sliderStyle = style.WithLabelText (DEFAULT_LABEL_TEXT.WithSize (14.f)
                .WithFGColor (palette::label).WithAlign (EAlign::Near).WithVAlign (EVAlign::Middle))
                .WithValueText (DEFAULT_VALUE_TEXT.WithSize (14.f).WithFGColor ({ 255, 255, 255, 255 })
                    .WithVAlign (EVAlign::Middle));
            if (i == offset + compThreshold)
                graphics->AttachControl (new ThresholdSlider (layout.advanced[i], i, offset + thresholdTrim, sliderStyle), i);
            else
                graphics->AttachControl (new AdvancedSlider (layout.advanced[i], i, sliderLabel (i), sliderStyle), i);
        }
    }
}

void showDelayTimes (IGraphics* graphics, bool advanced, bool sync)
{
    for (int id : { delayLeft, delayRight }) graphics->GetControlWithTag (offset + id)->Hide (!advanced || sync);
    for (int id : { delayLeftNote, delayRightNote }) graphics->GetControlWithTag (offset + id)->Hide (!advanced || !sync);
}

void showParallelControls (IGraphics* graphics, bool show)
{
    graphics->GetControlWithTag (parallelMarkerTag)->Hide (!show);
    for (int id : { reverbShare, parallelMix, parallelLevel })
        graphics->GetControlWithTag (offset + id)->Hide (!show);
}

void syncStageControls (IGraphics* graphics, const std::array<bool, fxParameterCount>& active)
{
    const auto enabled = [graphics] (int tag, bool on) {
        auto* control = graphics->GetControlWithTag (tag);
        if (control->IsDisabled() == on) control->SetDisabled (!on);
    };
    enabled (motionTag, active[symOn]);
    enabled (verbTag, active[reverbOn]);
    enabled (echoTag, active[delayOn]);
    enabled (toneTag, active[reverbOn]);
    enabled (shimmerTag, active[reverbOn]);
    for (int group = 0; group < 5; ++group)
    {
        const bool on = active[order[starts[group]] - offset];
        for (int i = starts[group] + 1; i < starts[group + 1]; ++i)
        {
            const int id = order[i];
            enabled (id, on);
        }
    }
    showDelayTimes (graphics, !graphics->GetControlWithTag (panelTag)->IsHidden(), active[delaySync]);
    showParallelControls (graphics, active[parallelOn] && !graphics->GetControlWithTag (panelTag)->IsHidden());
    const bool parallel = active[parallelOn] && (active[delayOn] || active[reverbOn]);
    for (int id : { reverbShare, parallelMix, parallelLevel }) enabled (offset + id, parallel);
}
}

bool SoftLotus::OnHostRequestingAboutBox()
{
    auto* panel = GetUI() ? GetUI()->GetControlWithTag (aboutTag) : nullptr;
    if (!panel) return false;
    panel->As<babab::AboutPanel>()->Open();
    return true;
}

void SoftLotus::OnUIClose()
{
    visualLevels.setVisible (false);
}

void SoftLotus::configureEditor()
{
    mLayoutFunc = [this] (IGraphics* graphics)
    {
        const auto bounds = graphics->GetBounds();
        const EditorLayout layout (bounds);
        // A host can restore the view size before the first control is attached.
        editorWidth = graphics->Width();
        (advancedView ? advancedHeight : basicHeight) = graphics->Height();
        if (graphics->NControls())
        {
            resizeEditor (graphics, layout, bounds);
            return;
        }
        graphics->SetLayoutOnResize (true);
        graphics->EnableMouseOver (true);
#ifdef SOFTLOTUS_IPAD
        graphics->EnableMultiTouch (true);
        graphics->AttachGestureRecognizer (EGestureType::DoubleTap);
#else
        graphics->EnableTooltips (true);
#ifndef AUv3_API
        graphics->AttachCornerResizer (EUIResizerMode::Size, true);
#endif
#endif
        graphics->LoadFont (DEFAULT_FONT, ROBOTO_FN);
#ifdef IGRAPHICS_NANOVG
        // The menu, text entry and preset display share this context. Keep
        // Roboto's metrics for Latin text and fall back for Japanese glyphs.
        constexpr auto japanese = "SoftLotusJapanese";
        if (graphics->LoadFont (japanese, MPLUS_FN))
            nvgAddFallbackFont (static_cast<NVGcontext*> (graphics->GetDrawContext()), DEFAULT_FONT, japanese);
#endif
#ifndef SOFTLOTUS_IPAD
        graphics->AttachTextEntryControl();
        graphics->AttachPopupMenuControl (IText (14.f));
#endif
        const auto& background = palette::background;
#ifdef OS_LINUX
        graphics->SetStrictDrawing (true);
        graphics->AttachControl (new EditorBackground (bounds, background));
#else
        graphics->AttachPanelBackground (background);
#endif
        auto* flow = new SignalFlowControl (layout.flowBounds, *this);
        graphics->AttachControl (flow, flowTag);
        auto* diagram = new DiffusionControl (layout.diagramBounds, [this] {
            DiffusionControl::Values values {};
            for (int i = 0; i < static_cast<int> (values.size()); ++i)
                values[i] = static_cast<float> (GetParam (i)->Value());
            if (values[offset + delaySync] >= .5f)
            {
                const auto bpm = hostTempo.load (std::memory_order_relaxed);
                values[offset + delayLeft] = static_cast<float> (noteMilliseconds (values[offset + delayLeftNote], bpm));
                values[offset + delayRight] = static_cast<float> (noteMilliseconds (values[offset + delayRightNote], bpm));
            }
            return values;
        }, visualLevels);
        graphics->AttachControl (diagram, diagramTag);
        const auto logo = graphics->LoadSVG ("SoftLotus.svg", logoSVG, sizeof (logoSVG) - 1);
        graphics->AttachControl (new LogoButton (layout.logoBounds, logo), logoTag);
        const auto style = DEFAULT_STYLE.WithColor (kBG, palette::background)
            .WithColor (kFG, { 255, 45, 51, 58 })
            .WithColor (kPR, palette::accent)
            .WithColor (kFR, palette::muted)
            .WithColor (kX1, palette::accent)
            .WithColor (kX2, { 255, 245, 248, 247 })
            .WithLabelText (DEFAULT_LABEL_TEXT.WithFGColor (palette::label).WithSize (13.f))
            .WithValueText (DEFAULT_VALUE_TEXT.WithFGColor ({ 255, 255, 255, 255 }).WithSize (14.f));
        const auto basicStyle = style.WithWidgetFrac (.72f)
            .WithLabelText (DEFAULT_LABEL_TEXT.WithFGColor (palette::label).WithSize (15.f))
            .WithValueText (DEFAULT_VALUE_TEXT.WithFGColor ({ 255, 255, 255, 255 }).WithSize (17.f));
        const auto headerStyle = style.WithShowLabel (true).WithDrawShadows (false)
            .WithLabelText (DEFAULT_LABEL_TEXT.WithSize (15.f)
                .WithFGColor (palette::label).WithVAlign (EVAlign::Middle));
        auto* presetHeader = new HeaderPresetControl (layout.presetBounds, "", headerStyle);
        graphics->AttachControl (presetHeader, presetTag);
        auto* comparison = new EditorTabs (layout.comparisonBounds, [this] (IControl* control) {
            switchComparisonSide (control->GetValue() > .5);
        }, { "A", "B" }, "", style);
        graphics->AttachControl (comparison, comparisonTag);
        auto* copy = new IVButtonControl (layout.copyBounds, [this] (IControl* button) {
            copyComparisonSide();
            button->SetValue (0.);
            button->SetDirty (false);
        }, "A > B", headerStyle);
        graphics->AttachControl (copy, copyTag);
        for (int group = 0; group < static_cast<int> (titles.size()); ++group)
        {
            graphics->AttachControl (new IPanelControl (layout.panels[group], palette::panel), panelTag + group);
            graphics->AttachControl (new ITextControl (layout.headings[group], titles[group],
                IText (14.f, palette::accent).WithAlign (EAlign::Near)), headingTag + group);
        }
        graphics->AttachControl (new IPanelControl (layout.parallelMarker, palette::border), parallelMarkerTag);
        auto show = [this, graphics] (bool edit) {
            advancedView = edit;
            graphics->GetControlWithTag (diagramTag)->Hide (edit);
#ifdef SOFTLOTUS_IPAD
            ipad::fit (*graphics, edit);
#elif defined AUv3_API
            requestMacEditorSize();
            OnParentWindowResize (hostWidth, hostHeight);
#else
            const int height = edit ? advancedHeight : basicHeight;
            if (graphics->Height() != height)
                graphics->Resize (graphics->Width(), height, graphics->GetDrawScale());
#endif
            for (int i : order) graphics->GetControlWithTag (i)->Hide (!edit);
            showDelayTimes (graphics, edit, GetParam (offset + delaySync)->Value() >= .5);
            showParallelControls (graphics, edit && GetParam (offset + parallelOn)->Value() >= .5);
            for (int i = 0; i <= mixTag - motionTag; ++i)
            {
                graphics->GetControlWithTag (motionTag + i)->Hide (edit);
            }
            for (int i = 0; i < static_cast<int> (titles.size()); ++i)
            {
                graphics->GetControlWithTag (panelTag + i)->Hide (!edit);
                graphics->GetControlWithTag (headingTag + i)->Hide (!edit);
            }
        };
        attachAdvancedControls (graphics, layout, style);
        graphics->AttachControl (new BasicKnob (layout.basic[0], offset + symMix, "Symphonic", basicStyle, true), motionTag);
        graphics->AttachControl (new BasicKnob (layout.basic[1], offset + delayMix, "Echo", basicStyle, true), echoTag);
        graphics->AttachControl (new BasicKnob (layout.basic[2], softlotus::decay, "Decay", basicStyle, true), verbTag);
        graphics->AttachControl (new ToneKnob (layout.basic[3], offset + reverbHigh, "Tone", basicStyle, true), toneTag);
        graphics->AttachControl (new BasicKnob (layout.basic[4], offset + shimmer, "Shimmer", basicStyle, true), shimmerTag);
        graphics->AttachControl (new BasicKnob (layout.basic[5], offset + outputMix, "Mix", basicStyle, true), mixTag);
        graphics->AttachControl (new EditorTabs (layout.tabBounds,
            [show] (IControl* control) { show (control->GetValue() > 0.5); }, { "Basic", "Advanced" }, "", style), tabTag);
        auto* menu = new RoutingMenu (bounds, *this);
        graphics->AttachControl (new RoutingButton (layout.routingBounds, *menu), routingTag);
        graphics->AttachControl (menu, routeMenuTag);
        menu->Hide (true);
        graphics->AttachControl (new babab::AboutPanel (bounds,
            { PLUG_NAME, "softlotus", DEFAULT_FONT, palette::accent },
            [logo] (IGraphics& g, const IRECT& r) {
                if (logo.IsValid()) g.DrawSVG (logo, r);
                else g.DrawText (IText (24, palette::label), PLUG_NAME, r);
            }), aboutTag);
        // The host can forward keys even when the pointer has left the editor.
        graphics->SetKeyHandlerFunc ([graphics] (const iplug::IKeyPress& key, bool up) {
            auto* panel = graphics->GetControlWithTag (aboutTag);
            return panel && !panel->IsHidden() && (up || panel->OnKeyDown (0, 0, key));
        });
        // Host automation, preset changes and either view share the same switches.
        graphics->SetDisplayTickFunc ([this, graphics, flow, diagram, presetHeader, comparison, copy,
                                       previous = std::array<bool, fxParameterCount> {}, initial = true] () mutable {
            const auto current = sessionSnapshot();
            const auto preset = referencePreset (current);
            presetHeader->sync (*this, preset, hasPresetUndo (current.playingB));
            diagram->advance();
            comparison->SetValueFromDelegate (current.playingB ? 1. : 0.);
            const char* direction = current.playingB ? "B > A" : "A > B";
            if (std::string_view (copy->GetLabelStr()) != direction) copy->SetLabelStr (direction);
            std::array<bool, fxParameterCount> active {};
            for (auto id : { compOn, eqOn, delayOn, reverbOn, symOn, parallelOn, reverbFirst, modPre, delaySync })
                active[id] = GetParam (offset + id)->Value() >= .5;
            if (!initial && active == previous) return;
            initial = false;
            previous = active;
            flow->sync (active);
            graphics->GetControlWithTag (routeMenuTag)->SetDirty (false);
            syncStageControls (graphics, active);
        });
        graphics->GetControlWithTag (tabTag)->SetValueFromDelegate (advancedView ? 1. : 0.);
        show (advancedView);
    };
}
#endif
