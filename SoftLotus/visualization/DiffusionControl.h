#pragma once

#include "DiffusionAnimation.h"
#include "DiffusionShape.h"
#include "IControl.h"
#include <chrono>
#include <functional>

class DiffusionControl final : public iplug::igraphics::IControl
{
public:
    using Values = softlotus::visualization::DiffusionAnimation::Values;
    DiffusionControl (const iplug::igraphics::IRECT& bounds, std::function<Values()> read, softlotus::visualization::AudioVisualLevels& levels)
        : IControl (bounds), levels (levels), read (std::move (read))
    {
        animation.reset (this->read());
        levels.setVisible (true);
        SetIgnoreMouse (true);
    }

    bool IsDirty() override { return !IsHidden() && IControl::IsDirty(); }

    void Hide (bool hide) override
    {
        if (hide != IsHidden())
        {
            levels.setVisible (!hide);
            if (!hide)
            {
                animation.reset (read());
                lastFrame = Clock::now();
            }
        }
        IControl::Hide (hide);
    }

    void advance()
    {
        if (IsHidden()) return;
        const auto now = Clock::now();
        const float elapsed = std::chrono::duration<float> (now - lastFrame).count();
        lastFrame = now;
        if (animation.advance (read(), elapsed, levels.takeFrame())) SetDirty (false);
    }

    void Draw (iplug::igraphics::IGraphics& g) override
    {
        using namespace iplug::igraphics;
        using namespace softlotus::visualization;
        g.FillRect (IColor { 255, 20, 25, 33 }, mRECT);
        const auto plot = mRECT;
        using Particle = DiffusionAnimation::Particle;
        const auto& values = animation.values;
        const auto& tint = animation.palette;
        const float input = animation.input, output = animation.output, phase = animation.phase;
        const auto shape = diffusionShape (values);
        const float spread = .48f + .38f * shape[0] + .08f * output;
        const float lift = shape[3];
        const float saturation = std::min (1.f, tint.saturation * (.68f + .30f * std::sqrt (std::max (input, output))));
        const auto color = [saturation] (float hue, float alpha, float light = .68f) {
            hue = std::fmod (hue, 360.f) / 60.f;
            const float chroma = (1 - std::abs (2 * light - 1)) * saturation;
            const float x = chroma * (1 - std::abs (std::fmod (hue, 2.f) - 1));
            const float m = light - chroma / 2;
            const int sector = static_cast<int> (hue);
            const float r = sector == 0 || sector == 5 ? chroma : sector == 1 || sector == 4 ? x : 0;
            const float green = sector == 1 || sector == 2 ? chroma : sector == 0 || sector == 3 ? x : 0;
            const float blue = sector == 3 || sector == 4 ? chroma : sector == 2 || sector == 5 ? x : 0;
            return IColor { static_cast<int> (255 * std::clamp (alpha, 0.f, 1.f)),
                static_cast<int> (255 * (r + m)), static_cast<int> (255 * (green + m)), static_cast<int> (255 * (blue + m)) };
        };
        const auto glow = [&] (float x, float y, float rx, float ry, float hue, float alpha) {
            g.PathTransformSave();
            g.PathTransformTranslate (x, y); g.PathTransformScale (rx, ry);
            g.PathCircle (0, 0, 1);
            g.PathFill (IPattern::CreateRadialGradient (0, 0, 1,
                { { color (hue, alpha), 0.f }, { color (hue, alpha * .6f), .35f }, { color (hue, 0), 1.f } }));
            g.PathTransformRestore();
        };
        const auto fx = [&] (int index) { return values[softlotus::parameterCount + index]; };
        const float sway = fx (softlotus::effects::symOn) >= .5f
            ? fx (softlotus::effects::symDepth) * fx (softlotus::effects::symMix) / 10000.f * output : 0;
        const float strength = shape[2] * (.8f + .2f * input) * (1 + 2 * output);
        const float cx = plot.MW(), cy = plot.MH(), h = plot.H();
        const float bloom = std::sqrt (input), tail = std::sqrt (output);
        glow (cx, cy, plot.W() * spread, h * (.42f + shape[1]), tint.haze + 35 * lift * tint.variation, .17f * strength + .15f * tail);
        glow (cx, cy, plot.W() * (.19f + .16f * bloom), h * (.18f + .28f * tail), tint.center, .15f + .22f * bloom);

        // Overlapping waves suggest petals only as the input opens the centre.
        const float amplitude = h * (.09f + .08f * shape[1] + .18f * tail);
        for (int layer = 0; layer <= 18; ++layer)
        {
            const float t = layer / 18.f;
            const float angle = t * (4.8f + shape[5]) + sway * std::sin (phase + t * 3);
            const float alpha = (.16f + .25f * tail) * (layer % 6 == 0 ? 1.f : .45f);
            // NanoVG interpolates only the first and last stops of each gradient.
            const auto edge = color (tint.wings - 12 * tint.variation, 0);
            const IColor stops[] = { edge, color (tint.wings + (48 * t - 24) * tint.variation, alpha),
                color (tint.center + (55 * t - 28) * tint.variation, alpha * 1.5f, .8f),
                color (tint.wings + (20 - 42 * t) * tint.variation, alpha), edge };
            float start = cx - plot.W() * .49f;
            for (int i = -80; i <= 80; ++i)
            {
                const float u = i / 80.f;
                const float envelope = 1 - u * u;
                const float drift = tail * std::sin (phase - 4 * u) + u * shape[6];
                const float wave = std::sin (u * (10 + 5 * shape[4]) + angle + drift);
                const float centre = std::exp (-u * u * 13);
                const float arc = std::cos (u * (17 - 5 * bloom)) * (2 * t - 1);
                const float x = cx + u * plot.W() * .49f;
                const float y = cy + envelope * (amplitude * wave * (1 - .85f * centre)
                    + h * centre * (.04f + .34f * input) * arc);
                if (i == -80) g.PathMoveTo (x, y);
                else g.PathLineTo (x, y);
                if (i > -80 && i % 40 == 0)
                {
                    const int stop = (i + 80) / 40;
                    g.PathStroke (IPattern::CreateLinearGradient (start, cy, x, cy,
                        { { stops[stop - 1], 0.f }, { stops[stop], 1.f } }), 1.f);
                    start = x;
                    if (i < 80) g.PathMoveTo (x, y);
                }
            }
        }
        glow (cx, cy, h * (.58f + bloom), h * (.06f + .06f * bloom), tint.wings, .32f + .4f * bloom);
        const auto drawPetal = [&] (const Particle& p) {
            const bool echo = p.echo > 0;
            const float fade = echo ? p.echo * (1 - p.age / p.life) : std::sin (3.14159265f * p.age / p.life);
            const float edge = std::clamp (std::min ((.62f - std::abs (p.x)) / .14f, (.65f - std::abs (p.y)) / .18f), 0.f, 1.f);
            const float alpha = fade * (echo ? 1.f + tail : tail) * edge;
            if (alpha < .01f) return;
            const float flutter = p.seed * 2.4f + p.age * (2 + .2f * p.size);
            const float x = cx + p.x * plot.W(), y = cy + h * (p.y + .055f * std::sin (flutter));
            const float hue = echo ? tint.wings : tint.center + (1 + 27 * std::cos (p.seed) + 12 * lift) * tint.variation;
            const float radius = p.size * (1.4f + shape[7]);
            glow (x, y, radius, radius, hue, .38f * alpha);
            g.PathTransformSave();
            g.PathTransformTranslate (x, y);
            g.PathTransformRotate ((p.x < 0 ? 180.f : 0.f) + 55 * std::sin (flutter * .73f));
            g.PathTransformScale (p.size, p.size * (.62f + .33f * std::cos (flutter)));
            g.PathMoveTo (-1, 0);
            g.PathCubicBezierTo (-.55f, -1, .42f, -.77f, 1, -.15f);
            g.PathCubicBezierTo (.36f, -.12f, -.35f, 1.05f, -1, 0);
            g.PathClose();
            g.PathFill (IPattern::CreateLinearGradient (-1, 0, 1, 0,
                { { color (hue - 35 * tint.variation, alpha * .48f, .62f), 0.f }, { color (hue, alpha * 1.6f, .92f), 1.f } }));
            g.PathTransformRestore();
        };
        for (const auto& p : animation.particles) drawPetal (p);
        for (const auto& p : animation.echoPetals) drawPetal (p);
    }
private:
    using Clock = std::chrono::steady_clock;
    softlotus::visualization::AudioVisualLevels& levels;
    std::function<Values()> read;
    softlotus::visualization::DiffusionAnimation animation;
    Clock::time_point lastFrame = Clock::now();
};
