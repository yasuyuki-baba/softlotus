#pragma once

// AU events carry plain values and absolute sample times. Keep this render's
// snapshot separate from editor writes, just as in the desktop formats.
void SoftLotus::processAUBlock (iplug::sample** inputs, iplug::sample** outputs, int frames, double bpm)
{
    softlotus::SoundValues values {};
    uint64_t changed = 0;
    int start = 0;
    const auto renderTo = [&] (int end) {
        if (end <= start) return;
        dsp.setFXParameters (audioParameters.fx, bpm);
        renderHostSpan (inputs, outputs, start, end - start, GetBypassed());
        start = end;
    };

    int frame, id;
    double value;
    while (NextAUParameter (frames, frame, id, value))
    {
        renderTo (frame);
        values[id] = value;
        changed |= uint64_t { 1 } << id;
        updateAudioParameter (id, value);
    }
    renderTo (frames);
    if (!changed) return;

    const auto publish = [&] () noexcept {
        changed &= ~batch.manualEdits();
        auto mask = changed;
        for (int index = 0; mask; ++index, mask >>= 1)
            if (mask & 1) GetParam (index)->Set (values[index]);
    };
    if (batch.publishAudio (audioGeneration, publish))
        pendingControls.fetch_or (changed, std::memory_order_release);
}
