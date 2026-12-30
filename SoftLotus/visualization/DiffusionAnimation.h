#pragma once

#include "AudioVisualLevels.h"
#include "DiffusionPalette.h"
#include "PetalEchoes.h"
#include <vector>

namespace softlotus::visualization
{
// Only the display thread owns animation state. The controller supplies wall
// time and the latest pair of levels, the renderer reads the resulting frame.
class DiffusionAnimation
{
public:
    using Values = PetalEchoes::Values;
    struct Particle { float x, y, age, life, speed, drift, seed, size, echo = 0; };

    void reset (const Values& settings)
    {
        values = settings;
        palette = diffusionPalette (settings);
        particles.clear();
        clearEchoes();
        input = output = phase = budget = 0;
        latest = {};
        age = expiry;
        serial = 0;
    }

    bool active() const { return input > .001f || output > .001f; }

    bool advance (const Values& settings, float elapsed, std::optional<AudioVisualLevels::Frame> frame)
    {
        const bool repaint = values != settings || active() || !particles.empty() || !echoPetals.empty();
        values = settings;
        const auto target = diffusionPalette (values);
        const bool changingColor = palette != target;
        // Limit integration steps after a UI stall, but expire stale audio in real time.
        const float dt = std::clamp (elapsed, 0.f, .1f);
        if (changingColor) palette.approach (target, dt);
        if (frame)
        {
            // A short attack may occupy just one paint interval.
            if (latest.input <= .005f && frame->input > .005f) budget = std::max (budget, 1.f);
            latest = *frame;
            age = 0;
        }
        else if (age < expiry)
        {
            age += elapsed;
            if (age >= expiry)
            {
                latest = {};
                clearEchoes();
            }
        }
        const auto smooth = [dt] (float current, float goal) {
            return current + (goal - current) * (1 - std::exp (-dt / (goal > current ? .025f : .22f)));
        };
        input = smooth (input, latest.input);
        output = smooth (output, latest.output);
        advancePetals (dt, latest.input);
        if (age < expiry) advanceEchoes (dt, latest.input);
        return repaint || changingColor || active() || !particles.empty() || !echoPetals.empty();
    }

    Values values {};
    DiffusionPalette palette {};
    float input = 0, output = 0, phase = 0;
    std::vector<Particle> particles, echoPetals;

private:
    float fx (int index) const { return values[parameterCount + index]; }

    void advancePetals (float dt, float in)
    {
        const float amount = fx (softlotus::effects::symOn) >= .5f
            ? fx (softlotus::effects::symDepth) * fx (softlotus::effects::symMix) / 10000.f : 0;
        phase = std::fmod (phase + dt * 6.2831853f * (.12f + .65f * std::sqrt (fx (softlotus::effects::symSpeed))), 6.2831853f);
        budget = in > .005f ? std::min (12.f, budget + dt * in * 40) : 0;
        while (budget >= 1 && particles.size() < 80)
        {
            --budget;
            const float seed = static_cast<float> (++serial);
            const float jitter = std::sin (seed * 127.1f) * .5f + .5f;
            particles.push_back ({ 0, (jitter - .5f) * .08f, 0,
                std::clamp (values[softlotus::decay] * .65f, .4f, 8.f),
                (serial % 2 ? -1.f : 1.f) * (.14f + .22f * jitter),
                std::sin (seed * 78.233f) * .28f, seed, 4 + 5 * jitter });
        }
        for (auto& p : particles)
        {
            p.age += dt; p.x += p.speed * dt;
            p.y += (p.drift + std::sin (phase + p.seed * .7f) * amount * .14f) * dt;
        }
        std::erase_if (particles, [&] (const Particle& p) {
            return p.age >= p.life || std::abs (p.x) > .62f || std::abs (p.y) > .65f || (input < .001f && output < .001f);
        });
    }

    void clearEchoes()
    {
        echoes = {};
        echoPetals.clear();
        cooldown = {};
    }

    void advanceEchoes (float dt, float in)
    {
        const auto peaks = echoes.advance (values, dt, in);
        for (auto& p : echoPetals)
        {
            p.age += dt;
            p.x += p.speed * dt;
            p.y += p.drift * dt;
        }
        std::erase_if (echoPetals, [&] (const Particle& p) {
            return fx (softlotus::effects::delayOn) < .5f || p.age >= p.life;
        });
        for (int side = 0; side < 2; ++side)
        {
            cooldown[side] = std::max (0.f, cooldown[side] - dt);
            if (peaks[side] <= .005f || cooldown[side] > 0) continue;
            cooldown[side] = .08f;
            const float direction = side ? 1.f : -1.f;
            for (int i = -1; i <= 1; ++i)
                echoPetals.push_back ({ direction * .045f, .045f * i, 0, .46f,
                    direction * (i ? .57f : .8f), i * .86f, 3.f + i, i ? 7.f : 10.f, peaks[side] });
        }
    }

    static constexpr float expiry = .15f;
    AudioVisualLevels::Frame latest {};
    float age = expiry, budget = 0;
    unsigned serial = 0;
    PetalEchoes echoes;
    std::array<float, 2> cooldown {};
};
}
