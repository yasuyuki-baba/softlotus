#pragma once

#include "../Parameters.h"
#include "IGraphicsStructs.h"

namespace softlotus::ui
{
// Advanced controls use their primary parameter ID as the control tag.
enum ControlTag
{
    motionTag = 100, echoTag, verbTag, toneTag, shimmerTag, mixTag,
    panelTag = 200, headingTag = 210, parallelMarkerTag = 220,
    diagramTag = 300, presetTag, flowTag, tabTag, comparisonTag, copyTag, routingTag, routeMenuTag, logoTag, aboutTag
};

inline constexpr int offset = parameterCount;
inline constexpr auto order = [] {
    using namespace effects;
    return std::array {
        offset + compOn, offset + compThreshold, offset + compRatio,
        offset + compAttack, offset + compLevel,
        offset + eqOn, offset + eqLow, offset + eqMid, offset + eqFrequency, offset + eqHigh, offset + eqLevel,
        offset + delayOn, offset + delaySync, offset + delayLeftNote, offset + delayRightNote,
        offset + delayLeft, offset + delayRight, static_cast<int> (softlotus::feedback),
        offset + delayMix, offset + delayLevel, offset + delayPan,
        offset + reverbOn, offset + reverbDelay, static_cast<int> (softlotus::decay),
        offset + reverbHigh, offset + shimmer, offset + reverbMix, offset + reverbLevel,
        offset + symOn, offset + symSpeed,
        offset + symDepth, offset + symMix, offset + symLevel,
        static_cast<int> (softlotus::preDelay),
        offset + reverbShare, offset + parallelMix, offset + parallelLevel, offset + outputMix
    };
}();
// Threshold and Ratio each combine two parameters. The shared routing menu owns three.
static_assert (order.size() + 5 == offset + effects::fxParameterCount);
inline constexpr std::array starts { 0, 5, 11, 21, 28, 33, 38 };
inline constexpr std::array titles { "COMPRESSOR", "EQUALIZER", "STEREO DELAY", "REVERB", "SYMPHONIC", "OUTPUT" };

static_assert (starts.size() == titles.size() + 1 && starts.back() == order.size());
static_assert ([] {
    std::array<bool, offset + effects::fxParameterCount> seen {};
    for (int id : order)
    {
        if (seen[id]) return false;
        seen[id] = true;
    }
    return !seen[offset + effects::thresholdTrim] && !seen[offset + effects::compInfiniteRatio]
        && !seen[offset + effects::reverbFirst] && !seen[offset + effects::parallelOn] && !seen[offset + effects::modPre];
}());

struct EditorLayout
{
    using Rect = iplug::igraphics::IRECT;
    Rect parallelMarker, routingBounds, flowBounds, diagramBounds;
    Rect tabBounds, copyBounds, comparisonBounds, presetBounds, logoBounds;
    std::array<Rect, mixTag - motionTag + 1> basic;
    std::array<Rect, titles.size()> panels, headings;
    std::array<Rect, offset + effects::fxParameterCount> advanced;

    explicit EditorLayout (const Rect& bounds)
    {
        const auto body = bounds.GetPadded (-24.f).GetReducedFromTop (32.f);
        flowBounds = body.GetFromTop (72.f).GetReducedFromRight (96.f);
        routingBounds = body.GetFromRight (88.f).GetReducedFromTop (30.f).GetFromTop (28.f);
        const auto content = body.GetReducedFromTop (82.f);
        const auto basicContent = content.GetFromTop (content.H() * .52f);
        diagramBounds = content.GetReducedFromTop (basicContent.H() + 8.f);
        tabBounds = Rect (bounds.R - 206, 14, bounds.R - 24, 46);
        copyBounds = Rect (tabBounds.L - 80, 12, tabBounds.L - 14, 46);
        comparisonBounds = Rect (copyBounds.L - 90, 14, copyBounds.L - 4, 46);
        presetBounds = Rect (180, 12, comparisonBounds.L - 12, 46);
        logoBounds = Rect (body.L, presetBounds.T, presetBounds.L - 14, presetBounds.B);
#ifdef SOFTLOTUS_IPAD
        for (auto* target : { &tabBounds, &copyBounds, &comparisonBounds, &presetBounds })
        {
            target->T = 7;
            target->B = 53;
        }
        routingBounds = routingBounds.GetVPadded (8.f);
        constexpr float header = 44.f, toggle = 38.f;
#else
        constexpr float header = 30.f, toggle = 24.f;
#endif
        for (int i = 0; i < static_cast<int> (basic.size()); ++i)
            basic[i] = basicContent.GetGridCell (i, 1, static_cast<int> (basic.size())).GetPadded (-8.f);

        // Share one row pitch across both tiers. The densest panels are Stereo Delay and Reverb.
        constexpr int upperRows = 6, lowerRows = 7;
        constexpr float gutter = 5.f, padding = 7.f;
        constexpr float overhead = 2 * (gutter + padding) + header;
        const float rowHeight = std::floor ((content.H() - 2 * overhead) / (upperRows + lowerRows));
        const float split = content.T + overhead + upperRows * rowHeight;
        for (int group = 0; group < static_cast<int> (titles.size()); ++group)
        {
            auto column = content.GetGridCell (group % 3, 1, 3);
            if (group < 3) column.B = split;
            else column.T = split;
            panels[group] = column.GetPadded (-gutter);
            const auto& panel = panels[group];
            headings[group] = panel.GetPadded (-10.f).GetFromTop (toggle - 2.f);
            headings[group].R -= 62.f;
            int first = starts[group];
            if (group < 5)
                advanced[order[first++]] = panel.GetPadded (-8.f).GetFromTop (toggle).GetFromRight (54.f);
            if (group == 2)
            {
                headings[group].R -= 60.f;
                advanced[offset + effects::delaySync] = advanced[offset + effects::delayOn].GetHShifted (-60.f);
                first += 3; // Sync shares the header and note menus reuse the two time rows.
            }
            for (int i = first; i < starts[group + 1]; ++i)
                advanced[order[i]] = panel.GetPadded (-padding).GetReducedFromTop (header + (i - first) * rowHeight)
                    .GetFromTop (rowHeight).GetPadded (-2.f);
        }
        advanced[offset + effects::delayLeftNote] = advanced[offset + effects::delayLeft];
        advanced[offset + effects::delayRightNote] = advanced[offset + effects::delayRight];
        // Leave a gap before the parallel returns and anchor Output Mix at the bottom.
        for (int id : { effects::reverbShare, effects::parallelMix, effects::parallelLevel })
            advanced[offset + id] = advanced[offset + id].GetVShifted (rowHeight);
        auto& mix = advanced[offset + effects::outputMix];
        mix = mix.GetVShifted (2 * rowHeight);
        const auto& first = advanced[offset + effects::reverbShare];
        const auto& last = advanced[offset + effects::parallelLevel];
        parallelMarker = Rect (first.L - 6.f, first.T, first.L - 4.f, last.B);
    }
};
}
