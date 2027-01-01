// Included in the adapted IPlugAUv3.mm. The AU and the DSP share the same
// 0-based parameter IDs. Avoid map insertion and mutexes on the render thread.
void IPlugAUv3::ProcessWithEvents (const AudioTimeStamp* timestamp, uint32_t frames,
                                  const AURenderEvent* events, ITimeInfo& timeInfo)
{
    SetTimeInfo (timeInfo);
    mLastTimeStamp = *timestamp;
    auEvents = events;
    ProcessBuffers (0.f, frames);
    auEvents = nullptr;
}

bool IPlugAUv3::NextAUParameter (int frames, int& offset, int& id, double& value)
{
    while (auEvents)
    {
        const auto* event = auEvents;
        auEvents = event->head.next;
        // No parameter advertises CanRamp. Apply a ramp sent anyway as a
        // single target at the event offset, using the effect's own smoothing.
        if (event->head.eventType != AURenderEventParameter &&
            event->head.eventType != AURenderEventParameterRamp) continue;

        const auto& change = event->parameter;
        if (change.parameterAddress >= static_cast<AUParameterAddress> (NParams()) ||
            !std::isfinite (change.value)) continue;
        const double delta = static_cast<double> (change.eventSampleTime) - mLastTimeStamp.mSampleTime;
        if (delta >= frames) continue;
        offset = delta > 0. ? static_cast<int> (delta) : 0;
        id = static_cast<int> (change.parameterAddress);
        value = GetParam (id)->Constrain (change.value);
        return true;
    }
    return false;
}

void IPlugAUv3::SetParameterFromValueObserver (uint64_t address, float value)
{
    if (address >= static_cast<uint64_t> (NParams()) || !std::isfinite (value)) return;
    const int id = static_cast<int> (address);
    auto* param = GetParam (id);
    // AUValue is float. Do not round-trip an editor-originated double on
    // touch and release, which can otherwise mark a preset as edited.
    if (static_cast<float> (param->Value()) == value) return;
    param->Set (value);
    OnParamChange (id, kHost);
    SendParameterValueFromAPI (id, value, false);
}

float IPlugAUv3::GetParameter (uint64_t address)
{
    return address < static_cast<uint64_t> (NParams()) ? GetParam (int (address))->Value() : 0.f;
}

void IPlugAUv3::OnRestoreState()
{
    // Host callbacks may run on a secondary thread. Soft Lotus queues only
    // dirty IDs and reads back the current values on the UI timer.
    for (int id = 0; id < NParams(); ++id)
        SendParameterValueFromAPI (id, GetParam (id)->Value(), false);
}

static void notifyAU (void* instance, NSString* property)
{
    auto* unit = (__bridge IPLUG_AUAUDIOUNIT*) instance;
    [unit willChangeValueForKey:property];
    [unit didChangeValueForKey:property];
}

void IPlugAUv3::InformHostOfPresetChange() { notifyAU (mAUAudioUnit, @"currentPreset"); }
void IPlugAUv3::InformHostOfTailChange() { notifyAU (mAUAudioUnit, @"tailTime"); }
void IPlugAUv3::InformHostOfSessionChange() { notifyAU (mAUAudioUnit, @"fullState"); }
void IPlugAUv3::DirtyParametersFromUI() { notifyAU (mAUAudioUnit, @"allParameterValues"); }
