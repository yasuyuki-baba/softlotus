#pragma once

#include "IControls.h"
#ifdef SOFTLOTUS_IPAD
#include "IPadEditor.h"
#endif

namespace softlotus::ui
{
// IGraphics brackets drags, but wheels, text commits and double-click
// resets reach SetDirty outside the mouse-down gesture.
template <class Control, class MouseBase>
class ParameterControl : public Control
{
public:
    using Control::Control;

#ifdef SOFTLOTUS_IPAD
    bool GetWantsGestures() const override { return true; }
    bool OnGesture (const iplug::igraphics::IGestureInfo& gesture) override
    {
        if (gesture.type != iplug::igraphics::EGestureType::DoubleTap) return false;
        this->OnMouseDblClick (gesture.x, gesture.y, {});
        return true;
    }

    void OnMouseDown (float x, float y, const iplug::igraphics::IMouseMod& mod) override
    {
        if (!this->mValueBounds.Contains (x, y)) return Control::OnMouseDown (x, y, mod);
        WDL_String text;
        this->GetParam()->GetDisplay (text, false);
        ipad::prompt (*this->GetUI(), this->GetParam()->GetName(), text.Get(), true, [this] (const char* input) {
            const auto* param = this->GetParam();
            this->SetValueFromUserInput (param->ToNormalized (param->StringToValue (input)));
        });
    }

    void OnMouseDrag (float x, float y, float dx, float dy, const iplug::igraphics::IMouseMod& mod) override
    {
        if (this->mMouseDown) Control::OnMouseDrag (x, y, dx, dy, mod);
    }

    void OnTouchCancelled (float x, float y, const iplug::igraphics::IMouseMod& mod) override
    {
        this->OnMouseUp (x, y, mod);
        for (int i = 0; i < this->NVals(); ++i)
            this->GetDelegate()->EndInformHostOfParamChangeFromUI (this->GetParamIdx (i));
    }
#endif

    void OnMouseWheel (float x, float y, const iplug::igraphics::IMouseMod& mod, float delta) override
    {
        if ((delta > 0 && this->GetValue() < 1.) || (delta < 0 && this->GetValue() > 0.))
            Control::OnMouseWheel (x, y, mod, delta);
    }

    void SetDirty (bool push = true, int index = iplug::kNoValIdx) override
    {
        const bool singleEdit = push && !this->mMouseDown;
        if (singleEdit) this->GetDelegate()->BeginInformHostOfParamChangeFromUI (this->GetParamIdx());
        Control::SetDirty (push, index);
        if (singleEdit) this->GetDelegate()->EndInformHostOfParamChangeFromUI (this->GetParamIdx());
    }

    void OnMouseUp (float x, float y, const iplug::igraphics::IMouseMod& mod) override
    {
        // The vector controls resend the old value even when a click only
        // opened text entry. The base handles the cursor and redraw alone.
        MouseBase::OnMouseUp (x, y, mod);
    }
};

using BasicKnob = ParameterControl<iplug::igraphics::IVKnobControl, iplug::igraphics::IKnobControlBase>;
using ParameterSlider = ParameterControl<iplug::igraphics::IVSliderControl, iplug::igraphics::ISliderControlBase>;
}
