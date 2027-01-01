#include "../../ParameterBatch.h"
#include "../../UserPresets.h"
#include <iostream>

namespace iplug { using sample = double; }

// Provide the AU's decoded event stream and record each span instead of
// rendering audio. Exercise the production block code without an Apple SDK.
struct SoftLotus
{
    struct Parameter
    {
        double value = 0.;
        void Set (double v) { value = v; }
    } params[2];
    Parameter* GetParam (int id) { return &params[id]; }

    struct Point { int frame, id; double value; };
    static constexpr Point points[] { { 0, 0, 3. }, { 3, 1, 6. }, { 3, 0, 5. }, { 6, 0, 9. } };
    size_t next = 0;
    bool NextAUParameter (int frames, int& frame, int& id, double& value)
    {
        if (next == std::size (points) || points[next].frame >= frames) return false;
        const auto event = points[next++];
        frame = event.frame;
        id = event.id;
        value = event.value;
        return true;
    }

    softlotus::ParameterBatch batch;
    uint64_t audioGeneration = batch.beginAutomation();
    std::atomic<uint64_t> pendingControls { 0 };
    softlotus::ParameterSnapshot audioParameters;
    struct { void setFXParameters (const softlotus::effects::FXParameters&, double) {} } dsp;
    void updateAudioParameter (int id, double value) { audioParameters.core[id] = static_cast<float> (value); }

    enum class Edit { none, knob, restore } edit = Edit::none;
    std::array<float, 8> samples {};
    bool bypassed = false;
    bool GetBypassed() const { return bypassed; }
    void renderHostSpan (double**, double**, int start, int length, bool bypass)
    {
        const auto& values = audioParameters.core;
        std::fill_n (samples.begin() + start, length, bypass ? 0.f : values[0] + values[1]);
        if (start != 0) return;
        if (edit == Edit::knob)
            batch.editOne (0, [&] { params[0].Set (8.); });
        if (edit == Edit::restore)
        {
            const softlotus::ParameterBatch::Edit group (batch);
            params[0].Set (4.);
            params[1].Set (7.);
        }
    }

    void processAUBlock (double**, double**, int, double);
};

#include "../../apple/Automation.h"

int main()
{
    using Edit = SoftLotus::Edit;
    const auto check = [] (Edit edit, double first, double second, uint64_t dirty, bool bypass = false) {
        SoftLotus plugin;
        plugin.edit = edit;
        plugin.bypassed = bypass;
        plugin.processAUBlock (nullptr, nullptr, 8, 120.);
        // Both points at frame 3 take effect before that sample. An editor
        // change affects publication, never the snapshot being rendered.
        const std::array<float, 8> wet { 3, 3, 3, 11, 11, 11, 15, 15 };
        return plugin.samples == (bypass ? std::array<float, 8> {} : wet)
            && plugin.params[0].value == first && plugin.params[1].value == second
            && plugin.pendingControls.load() == dirty;
    };
    if (!check (Edit::none, 9, 6, 3) || !check (Edit::knob, 8, 6, 2) || !check (Edit::restore, 4, 7, 0)
        || !check (Edit::none, 9, 6, 3, true))
    {
        std::cerr << "AUv3 event offset or editor publication mismatch\n";
        return 1;
    }
}
