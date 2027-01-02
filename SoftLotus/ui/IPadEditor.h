#pragma once

#include "IGraphics.h"
#include <functional>

namespace softlotus::ui::ipad
{
void fit (iplug::igraphics::IGraphics& graphics, bool advanced);
void reveal (iplug::igraphics::IGraphics& graphics, const iplug::igraphics::IRECT& panel);
void copyAddress (const char* url);
void prompt (iplug::igraphics::IGraphics& graphics, const char* title, const char* value, bool numeric,
             std::function<void (const char*)> commit);
void message (iplug::igraphics::IGraphics& graphics, const char* title, const char* body,
              std::function<void()> confirmDelete = {});
}
