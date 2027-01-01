#include "../ui/IPadLayout.h"
#include <iostream>

int main()
{
    using softlotus::ui::ipad::layout;
    for (int width : { 320, 540, 744, 768, 820, 960, 1024, 1194, 1366 })
    {
        for (int height : { 200, 320, 480, 552, 760, 900, 1024, 1366 })
        {
            const auto basic = layout (width, height, false);
            const auto advanced = layout (width, height, true);
            // Switching to Advanced must not move the header horizontally.
            if (basic.width != advanced.width || basic.scale != advanced.scale
                || basic.width < 860 || basic.width > 1280 || basic.height < 552
                || advanced.height < 888 || advanced.height > 900 || basic.height > advanced.height
                || basic.scale < .84f || basic.scale > 1.3f)
            {
                std::cerr << "Invalid iPad canvas at " << width << " x " << height << '\n';
                return 1;
            }
            if ((width >= 744 && int (basic.width * basic.scale) > width)
                || (height >= 480 && int (basic.height * basic.scale) > height))
            {
                std::cerr << "Basic should fit at " << width << " x " << height << '\n';
                return 1;
            }
        }
    }
    // A split view needs a scrollable canvas even when its height is adequate.
    const auto split = layout (420, 768, false);
    const auto strip = layout (1024, 300, true);
    return int (split.width * split.scale) <= 420 || int (strip.height * strip.scale) <= 300;
}
