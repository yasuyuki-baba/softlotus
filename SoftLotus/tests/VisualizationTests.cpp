#include "TestSupport.h"
#include "../visualization/SignalFlow.h"
#include "../visualization/DiffusionShape.h"
#include "../visualization/DiffusionPalette.h"
#include "../visualization/PetalEchoes.h"
#include "../visualization/DiffusionAnimation.h"

namespace
{
void testAnimationReset()
{
    using namespace softlotus;
    using namespace softlotus::visualization;
    DiffusionAnimation animation;
    DiffusionAnimation::Values values {};
    const auto params = defaultParameters();
    std::copy (params.begin(), params.end(), values.begin());
    const auto fx = effects::defaultFXParameters();
    std::copy (fx.begin(), fx.end(), values.begin() + parameterCount);
    animation.reset (values);
    expect (!animation.advance (values, .1f, {}), "Silent display requested an unnecessary repaint");
    for (int i = 0; i < 20; ++i)
        animation.advance (values, .05f, AudioVisualLevels::Frame { .75f, 1.f });
    expect (animation.active() && !animation.particles.empty(), "Loud input produced no petals");
    values[static_cast<int> (parameterCount) + effects::symOn] = 0;
    animation.reset (values);
    expect (!animation.active() && animation.input == 0 && animation.output == 0 && animation.phase == 0
            && animation.palette == diffusionPalette (values) && animation.particles.empty()
            && animation.echoPetals.empty(), "Reopening Basic restored a stale animation");
    for (int i = 0; i < 30; ++i)
        expect (!animation.advance (values, .05f, {}), "A stale audio frame survived the tab switch");
    animation.advance (values, 1.f / 60.f, AudioVisualLevels::Frame { 1.f, 1.f });
    expect (!animation.particles.empty(), "Single-frame attack produced no petals");
    const float level = animation.output;
    animation.advance (values, 2.f, {});
    expect (animation.output < level, "Audio must expire when the display thread pauses");
}

void testSignalFlow()
{
    using namespace softlotus;
    using namespace softlotus::visualization;
    using namespace softlotus::effects;
    const auto check = [] (int row, bool parallel, bool reverse, bool pre, int delay, int reverb, int mod) {
        const auto route = routingChoices[row];
        std::array<bool, fxParameterCount> switches {};
        switches[parallelOn] = parallel;
        switches[reverbFirst] = reverse;
        switches[modPre] = pre;
        expect (Routing::from (switches) == route, "Signal flow and menu selected different routes");

        auto fx = defaultFXParameters();
        fx[parallelOn] = !parallel;
        fx[reverbFirst] = parallel ? reverse : !reverse;
        fx[modPre] = !pre;
        route.apply ([&] (FXParameter id, bool target) {
            expect (!parallel || id != reverbFirst, "Parallel selection edited the inactive serial order");
            fx[id] = target;
        });
        expect (Routing::from (fx) == route && fx[reverbFirst] == reverse,
                "Routing did not round-trip through the host switches");
        expect (route.symphonicAfterDelay() == (mod > delay)
                && route.symphonicDirectlyAfterReverb (true) == (!parallel && mod == reverb + 1)
                && route.symphonicDirectlyAfterReverb (false) == (!parallel && mod > reverb),
                "Return gain or tail estimate disagrees with the signal path");

        const auto stages = signalFlow (route);
        expect (stages[0] == FlowStage { compOn, 0 } && stages[1] == FlowStage { eqOn, 1 }
                && stages[2] == FlowStage { delayOn, delay, parallel ? -1 : 0 }
                && stages[3] == FlowStage { reverbOn, reverb, parallel ? 1 : 0 }
                && stages[4] == FlowStage { symOn, mod }, "Signal flow stage position incorrect");
    };
    check (0, false, false, false, 2, 3, 4);
    check (1, false, false, true, 2, 4, 3);
    check (2, false, true, false, 3, 2, 4);
    check (3, false, true, true, 4, 3, 2);
    for (bool reverse : { false, true })
    {
        check (4, true, reverse, false, 2, 2, 3);
        check (5, true, reverse, true, 3, 3, 2);
    }
}

void testAudioVisualLevels()
{
    using softlotus::visualization::AudioVisualLevels;
    float left[] { .1f, -.1f }, right[] { .1f, -.1f };
    float* channels[] { left, right };
    expect (std::abs (AudioVisualLevels::rms (channels, 2, 2) - .4f) < .00001f, "Visual stereo RMS incorrect");
    expect (AudioVisualLevels::rms (channels, 0, 2) == 0, "Disconnected visual input not silent");
    expect (AudioVisualLevels::rms (channels, 2, 0) == 0, "Empty visual block not silent");
    AudioVisualLevels meter;
    auto block = meter.captureInput (channels, 2, 2);
    expect (!block, "Closed editor requested an audio scan");
    meter.captureOutput (block, channels, 2, 2);
    expect (!meter.takeFrame(), "Closed editor published a frame");
    meter.setVisible (true);
    block = meter.captureInput (channels, 2, 2);
    left[0] = .2f; // In-place processing can overwrite the original input.
    meter.captureOutput (block, channels, 2, 2);
    const auto frame = meter.takeFrame();
    expect (frame && std::abs (frame->input - .4f) < .00001f && frame->output > frame->input,
            "Displayed levels must capture both sides of in-place processing");
    expect (!meter.takeFrame(), "Meter repeated a consumed frame");
    // A short attack can begin and end entirely between two display frames.
    float hit[] { .25f }, quiet[] { 0 };
    float* pulse[] { hit };
    float* zero[] { quiet };
    for (int i = 0; i < 15; ++i)
    {
        const auto input = meter.captureInput (i == 4 ? pulse : zero, 1, 1);
        meter.captureOutput (input, i == 10 ? pulse : zero, 1, 1);
    }
    const auto peaks = meter.takeFrame();
    expect (peaks && peaks->input == 1 && peaks->output == 1, "Display missed a short attack or return");
    meter.captureOutput (meter.captureInput (pulse, 1, 1), pulse, 1, 1);
    const auto inFlight = meter.captureInput (zero, 1, 1);
    meter.takeFrame();
    meter.captureOutput (inFlight, zero, 1, 1);
    const auto silentBlock = meter.takeFrame();
    expect (silentBlock && silentBlock->input == 0 && silentBlock->output == 0,
            "An in-flight block replayed already displayed peaks");
    meter.captureOutput (meter.captureInput (pulse, 1, 1), pulse, 1, 1);
    meter.reset();
    const auto silence = meter.takeFrame();
    expect (silence && silence->input == 0 && silence->output == 0, "Meter reset lost silence");
    const auto stale = meter.captureInput (pulse, 1, 1);
    meter.setVisible (false);
    expect (!meter.captureInput (channels, 2, 2), "Hidden display kept scanning");
    meter.setVisible (true);
    meter.captureOutput (stale, pulse, 1, 1);
    expect (!meter.takeFrame(), "Reopened display received a capture from the previous view");
    expect (meter.captureInput (channels, 2, 2).has_value(), "Reopened display did not resume");

    left[0] = std::numeric_limits<float>::infinity();
    right[0] = std::numeric_limits<float>::quiet_NaN();
    expect (std::isfinite (AudioVisualLevels::rms (channels, 2, 2)), "Non-finite visual RMS");
    double loud[] { 4, -4 }; double* doubles[] { loud };
    expect (AudioVisualLevels::rms (doubles, 1, 2) == 1, "Visual double precision clamp failed");
}

void testPetalEchoes()
{
    using namespace softlotus::effects;
    using softlotus::visualization::PetalEchoes;
    PetalEchoes echoes;
    PetalEchoes::Values values {};
    auto set = [&] (FXParameter id, float v) { values[static_cast<int> (softlotus::parameterCount) + id] = v; };
    set (delayOn, 1);
    set (delayMix, 50);
    set (outputMix, 100);
    set (delayLeft, 125);
    set (delayRight, 250);
    values[softlotus::feedback] = 50;
    const auto tick = [&] (float in = 0) { return echoes.advance (values, .0625f, in); };
    const std::array<float, 2> silent {};
    expect (tick (1) == silent && tick() == silent, "Petals appeared before the first delay");
    expect (tick() == std::array { .5f, 0.f } && tick() == silent, "Incorrect left petal timing or mix");
    expect (tick() == std::array { 0.f, .5f } && tick() == silent, "Incorrect right petal timing or mix");
    expect (tick() == std::array { .25f, .25f }, "Feedback should cross sides and attenuate");
    set (delayOn, 0);
    expect (tick (1) == silent, "Bypassed delay emitted petals");
    set (delayOn, 1);
    for (int i = 0; i < 12; ++i) expect (tick() == silent, "Bypass retained a pending echo");

    values[softlotus::feedback] = 0;
    set (delayMix, 100);
    set (delayRight, 125);
    tick (1);
    tick();
    expect (tick() == std::array { 1.f, 1.f }, "Zero feedback should keep the first returns");
    for (int i = 0; i < 8; ++i) expect (tick() == silent, "Zero feedback repeated");
    set (parallelOn, 1);
    set (parallelMix, 100);
    set (reverbShare, 100);
    tick (1);
    tick();
    expect (tick() == silent, "Muted parallel delay emitted petals");

    // Six attacks per second must not overwrite the earliest pending returns.
    set (parallelOn, 0);
    for (int bpm : { 50, 30 })
    {
        echoes = {};
        const float ms = static_cast<float> (noteMilliseconds (1, bpm));
        set (delayLeft, ms);
        set (delayRight, ms);
        const int first = static_cast<int> (std::lround (ms * .06));
        int returns = 0;
        for (int frame = 0; frame < 30 * 60; ++frame)
        {
            const auto peaks = echoes.advance (values, 1.f / 60, frame % 10 == 0 ? 1.f : 0.f);
            if (peaks == std::array { 1.f, 1.f }) ++returns;
        }
        expect (returns == (30 * 60 - first + 9) / 10, "Long synced delays lost petal echoes");
    }

    // Track the first strong attack through six returns amid weaker attacks.
    echoes = {};
    values[softlotus::feedback] = 92;
    int strong = 0;
    for (int frame = 0; frame < 73 * 60; ++frame)
    {
        const float attack = frame == 0 ? 1.f : .01f;
        const auto peaks = echoes.advance (values, 1.f / 60, frame % 10 == 0 ? attack : 0.f);
        if (peaks[0] > .5f && peaks[1] > .5f) ++strong;
    }
    expect (strong == 6, "Dense attacks erased long feedback repeats");
}

void testDiffusionPalette()
{
    using namespace softlotus::effects;
    using softlotus::visualization::diffusionPalette;
    const auto& patch = softlotus::factoryPresets.front();
    std::array<float, static_cast<int> (softlotus::parameterCount) + fxParameterCount> values {};
    for (int i = 0; i < static_cast<int> (values.size()); ++i) values[i] = patch.value (i);
    auto set = [&] (FXParameter id, float v) { values[static_cast<int> (softlotus::parameterCount) + id] = v; };
    const auto original = diffusionPalette (values);
    expect (original.wings == 190 && original.haze == 252 && original.center == 305
            && original.saturation == 1, "Default visualizer colors changed");
    std::array<softlotus::visualization::DiffusionPalette, 4> palettes {};
    int count = 0;
    for (int reverb = 0; reverb < 2; ++reverb)
        for (int mod = 0; mod < 2; ++mod)
        {
            set (reverbOn, reverb != 0);
            set (symOn, mod != 0);
            const auto target = diffusionPalette (values);
            expect ((target.saturation == 0) == (!reverb && !mod), "Incorrect bypass color");
            for (int i = 0; i < count; ++i)
                expect (palettes[i].center != target.center, "Indistinguishable palette centers");
            palettes[count++] = target;
        }
    auto fade = original;
    const auto warm = palettes[2];
    fade.approach (warm, .016f);
    expect (fade.center < original.center && fade.center > warm.center, "Abrupt color switch");
    for (int i = 0; i < 120; ++i) fade.approach (warm, .016f);
    expect (fade == warm, "Palette kept redrawing after the fade");
    set (symDepth, 0);
    expect (diffusionPalette (values).saturation < warm.saturation, "Depth lost color response");
    set (outputMix, 0);
    expect (diffusionPalette (values).saturation == 0, "Dry signal should be neutral");
}

void testDiffusion()
{
    std::array<float, static_cast<int> (softlotus::parameterCount) + softlotus::effects::fxParameterCount> values {};
    const auto base = softlotus::defaultParameters();
    const auto fx = softlotus::effects::defaultFXParameters();
    std::copy (base.begin(), base.end(), values.begin());
    std::copy (fx.begin(), fx.end(), values.begin() + softlotus::parameterCount);
    for (int off : { 0, 1 })
    {
        for (int index : { 3, 8, 14, 19, 23 }) values[index] = static_cast<float> (off);
        for (int i = 0; i < 28; ++i)
        {
            const float lo = i < softlotus::parameterCount ? softlotus::parameterSpecs[i].minimum : softlotus::effects::fxSpecs[i - softlotus::parameterCount].minimum;
            const float hi = i < softlotus::parameterCount ? softlotus::parameterSpecs[i].maximum : softlotus::effects::fxSpecs[i - softlotus::parameterCount].maximum;
            auto low = values, high = values;
            low[i] = lo; high[i] = hi;
            const auto a = softlotus::visualization::diffusionShape (low);
            const auto b = softlotus::visualization::diffusionShape (high);
            expect (a != b, "Diffusion must track active controls only");
            for (const auto& shape : { a, b })
                for (float value : shape)
                    expect (std::isfinite (value) && value >= 0 && value <= 1, "Unsafe diffusion shape");
        }
    }
    values.fill (std::numeric_limits<float>::quiet_NaN());
    for (float value : softlotus::visualization::diffusionShape (values))
        expect (std::isfinite (value), "Non-finite diffusion fallback");
}
}

void runVisualizationTests()
{
    testAnimationReset();
    testSignalFlow();
    testAudioVisualLevels();
    testPetalEchoes();
    testDiffusionPalette();
    testDiffusion();
}
