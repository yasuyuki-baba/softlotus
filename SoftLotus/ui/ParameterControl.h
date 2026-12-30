#pragma once

#include "IControls.h"

namespace softlotus::ui
{
// IGraphics brackets drags, but wheels, text commits and double-click
// resets reach SetDirty outside the mouse-down gesture.
template <class Control, class MouseBase>
class ParameterControl : public Control
{
public:
    using Control::Control;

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
