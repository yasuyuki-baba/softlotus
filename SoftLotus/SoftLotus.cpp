#include "ParameterText.h"
#include "PresetPaths.h"
#include "SoftLotus.h"
#include "dsp/Tail.h"
#include "IPlug_include_in_plug_src.h"
#include <cstring>

#if defined CLAP_API
#include "host-proxy.hxx"
#endif

using namespace iplug;

#if defined CLAP_API || defined VST3_API || defined AUv3_API
void SoftLotus::SendParameterValueFromUI (int id, double normalized)
{
    const auto send = [&] { iplug::Plugin::SendParameterValueFromUI (id, normalized); };
    if (id >= 0 && id < NParams()) batch.editOne (id, send);
    else send();
}

// Match registered ASCII labels in CLAP UTF-8 or VST3 UTF-16 text.
template<class Char>
static bool matchesHostLabel (std::basic_string_view<Char> text, std::string_view label)
{
    const auto space = [] (auto c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    while (!text.empty() && space (text.front())) text.remove_prefix (1);
    while (!text.empty() && space (text.back())) text.remove_suffix (1);
    const auto lower = [] (auto c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    return !text.empty() && std::equal (text.begin(), text.end(), label.begin(), label.end(),
                                        [&] (auto a, auto b) { return lower (a) == lower (b); });
}

// Host conversions must report invalid text. The editor's StringToValue
// fallback intentionally keeps the current value instead.
template<class Char>
static std::optional<double> parseHostValue (const IParam& parameter, const Char* input)
{
    if (!input) return std::nullopt;
    std::basic_string_view<Char> text (input);
    if (!parameter.NDisplayTexts()) return softlotus::parseParameterText (text, parameter.GetLabel());

    for (int i = 0; i < parameter.NDisplayTexts(); ++i)
    {
        double plain;
        if (matchesHostLabel (text, parameter.GetDisplayTextAtIdx (i, &plain))) return plain;
    }
    return std::nullopt;
}
#endif

#if IPLUG_EDITOR && (defined CLAP_API || defined AUv3_API)
void SoftLotus::SendParameterValueFromAPI (int id, double, bool)
{
    // The adapter already updated IParam. Queue only IDs so automation cannot
    // starve another lane or replay old values over a subsequent preset recall.
    pendingControls.fetch_or (uint64_t { 1 } << id, std::memory_order_release);
}

void SoftLotus::SendParameterValueFromDelegate (int id, double value, bool normalized)
{
    // iPlug ignores updates to captured controls. Keep other bindings live
    // and read the latest value again after the mouse or touch is released.
    if (auto* ui = GetUI(); ui && ui->ControlIsCaptured())
        afterCapture |= uint64_t { 1 } << id;
    iplug::Plugin::SendParameterValueFromDelegate (id, value, normalized);
}

void SoftLotus::refreshChangedControls()
{
    auto changed = pendingControls.exchange (0, std::memory_order_acquire);
    auto* ui = GetUI();
    if (!ui) return;
    if (afterCapture && !ui->ControlIsCaptured())
    {
        changed |= afterCapture;
        afterCapture = 0;
    }
    for (int id = 0; changed; ++id, changed >>= 1)
        if (changed & 1) SendParameterValueFromDelegate (id, GetParam (id)->GetNormalized(), true);
}
#endif

#if defined CLAP_API
// The pinned adapter requests a flush for each part of a UI gesture while
// stopped. A host with a GUI but no parameter extension cannot receive it.
void SoftLotus::BeginInformHostOfParamChange (int id)
{
    if (_host.canUseParams()) iplug::Plugin::BeginInformHostOfParamChange (id);
}

void SoftLotus::InformHostOfParamChange (int id, double normalized)
{
    if (_host.canUseParams()) iplug::Plugin::InformHostOfParamChange (id, normalized);
}

void SoftLotus::EndInformHostOfParamChange (int id)
{
    if (_host.canUseParams()) iplug::Plugin::EndInformHostOfParamChange (id);
}

bool SoftLotus::paramsTextToValue (clap_id id, const char* text, double* value) noexcept
{
    if (id >= static_cast<clap_id> (NParams()) || !value) return false;
    const auto& parameter = *GetParam (id);
    const auto plain = parseHostValue (parameter, text);
    if (!plain) return false;
    // CLAP exposes stepped controls in plain units.
    *value = parameter.Type() == IParam::kTypeDouble ? parameter.ToNormalized (*plain) : *plain;
    return true;
}

#if IPLUG_EDITOR
void SoftLotus::OnIdle()
{
    if (TakeFlushRetry() && _host.canUseParams()) _host.paramsRequestFlush();
    refreshChangedControls();
}
#endif
#elif defined VST3_API
Steinberg::tresult PLUGIN_API SoftLotus::getParamStringByValue (Steinberg::Vst::ParamID id,
    Steinberg::Vst::ParamValue normalized, Steinberg::Vst::String128 text)
{
    if (id != kPresetParam) return iplug::Plugin::getParamStringByValue (id, normalized, text);
    if (!text || !(normalized >= 0. && normalized <= 1.)) return Steinberg::kResultFalse;
    const int slot = static_cast<int> (std::round (normalized * (NPresets() - 1)));
    return getProgramName (kPresetParam, slot, text);
}

Steinberg::tresult PLUGIN_API SoftLotus::getParamValueByString (Steinberg::Vst::ParamID id,
    Steinberg::Vst::TChar* text, Steinberg::Vst::ParamValue& normalized)
{
    if (id == kPresetParam)
    {
        if (!text) return Steinberg::kResultFalse;
        const std::u16string_view input (text);
        for (int slot = 0; slot < NPresets(); ++slot)
        {
            if (!matchesHostLabel (input, GetPresetName (slot))) continue;
            normalized = double (slot) / (NPresets() - 1);
            return Steinberg::kResultOk;
        }
        // Some hosts send the normalized number instead of the program name.
        const auto value = softlotus::parseParameterText (input, {});
        if (!value || *value < 0. || *value > 1.) return Steinberg::kResultFalse;
        normalized = *value;
        return Steinberg::kResultOk;
    }
    if (id >= static_cast<Steinberg::Vst::ParamID> (NParams()))
        return iplug::Plugin::getParamValueByString (id, text, normalized);
    const auto& parameter = *GetParam (id);
    const auto plain = parseHostValue (parameter, text);
    if (!plain) return Steinberg::kResultFalse;
    normalized = parameter.ToNormalized (*plain);
    return Steinberg::kResultOk;
}
#endif

SoftLotus::SoftLotus (const InstanceInfo& info)
    : iplug::Plugin (info, MakeConfig (static_cast<int> (softlotus::parameterCount) + softlotus::effects::fxParameterCount, static_cast<int> (softlotus::factoryPresets.size()))),
      factoryBank (softlotus::presets::loadFactory (softlotus::presets::root(), &factoryIssues))
{
#if defined VST3_API
    processContextRequirements.needTempo();
#endif
    for (int index = 0; index < softlotus::parameterCount; ++index)
    {
        const auto& spec = softlotus::parameterSpecs[index];
        GetParam (index)->InitDouble (spec.name, spec.defaultValue, spec.minimum, spec.maximum,
            0.01, spec.unit, 0, "",
            IParam::ShapePowCurve (1.0 / spec.skew));
    }
    for (int index = 0; index < softlotus::effects::fxParameterCount; ++index)
    {
        const auto& spec = softlotus::effects::fxSpecs[index];
        const auto name = index == softlotus::effects::reverbMix ? std::string (spec.name)
            : std::string (spec.group) + " " + spec.name;
        if (index == softlotus::effects::delayLeftNote || index == softlotus::effects::delayRightNote)
        {
            const auto& notes = softlotus::effects::delayNotes;
            auto* param = GetParam (softlotus::parameterCount + index);
            param->InitEnum (name.c_str(), static_cast<int> (spec.defaultValue), static_cast<int> (notes.size()));
            for (int i = 0; i < static_cast<int> (notes.size()); ++i) param->SetDisplayText (i, notes[i]);
        }
        else if (spec.isToggle())
            GetParam (softlotus::parameterCount + index)->InitBool (name.c_str(), spec.defaultValue == 1.0f);
        else
        {
            auto* param = GetParam (softlotus::parameterCount + index);
            param->InitDouble (name.c_str(), spec.defaultValue, spec.minimum, spec.maximum, spec.step, spec.unit);
            // Promoting 0.1f to double makes iPlug infer six decimal places.
            if (spec.step == .1f) param->SetDisplayPrecision (1);
        }
    }
    // Keep DAW parameter defaults stable while starting with the installed first program.
    for (int id = 0; id < NParams(); ++id) GetParam (id)->Set (factoryBank.front().value (id));
#if IPLUG_DSP
    readParameters (audioParameters, &audioGeneration);
#endif
    registerFactoryPresets();
#if defined AUv3_API
    notifiedTailSeconds = GetAUTailTime();
#endif

#if IPLUG_EDITOR
    mMakeGraphicsFunc = [this] {
        using namespace iplug::igraphics;
        auto* graphics = MakeGraphics (*this, editorWidth, advancedView ? advancedHeight : basicHeight, PLUG_FPS);
#ifdef SOFTLOTUS_IPAD
        static_cast<IGraphicsIOS*> (graphics)->SetBundleID (SOFTLOTUS_UNIT_ID);
#elif defined AUv3_API
        static_cast<IGraphicsMac*> (graphics)->SetBundleID (SOFTLOTUS_UNIT_ID);
#endif
        return graphics;
    };
    configureEditor();
#endif
}

void SoftLotus::selectSlot (int slot)
{
    SetCurrentPresetIdx (slot);
#if defined VST3_API
    pendingProgram.store (-1);
    pendingVstControls.fetch_and (bypassFlag);
    vstNotifications.clear();
    SetVST3ParamNormalized (kPresetParam, double (slot) / (NPresets() - 1));
#endif
}

#if defined VST3_API
Steinberg::Vst::ParamValue PLUGIN_API SoftLotus::getParamNormalized (Steinberg::Vst::ParamID id)
{
    // Hosts without an idle timer can query a processor-only program immediately.
    const int slot = pendingProgram.load();
    if (id == kBypassParam && (pendingVstControls.load() & bypassFlag)) return vstBypass.load();
    if (id == kPresetParam && slot >= 0) return double (slot) / (NPresets() - 1);
    if (id < static_cast<Steinberg::Vst::ParamID> (NParams())
        && (slot >= 0 || (pendingVstControls.load() & (uint64_t { 1 } << id))))
        return GetParam (id)->GetNormalized();
    return iplug::Plugin::getParamNormalized (id);
}

Steinberg::tresult PLUGIN_API SoftLotus::setParamNormalized (Steinberg::Vst::ParamID id,
    Steinberg::Vst::ParamValue value)
{
    // While processing, VST3 sends the same change to the controller and
    // the processor in either order. Updating iPlug's shared IParam here
    // would advance an upcoming point or overwrite a later processor edit.
    using Action = softlotus::VST3Notifications::Action;
    const bool running = vstProcessing.load();
    const auto display = [this] (int index, double normalized) {
        SetVST3ParamNormalized (index, normalized);
        SendParameterValueFromDelegate (index, normalized, true);
    };
    if (id == kPresetParam && value >= 0. && value <= 1.)
    {
        const int slot = static_cast<int> (std::round (value * (NPresets() - 1)));
        const auto action = vstNotifications.controllerProgram (slot, running);
        if (action == Action::acknowledge)
        {
            // A notification can refer to an older program. Refresh from
            // the latest sound even when the controller missed idle ticks.
            OnIdle();
            SetVST3ParamNormalized (kPresetParam, double (GetCurrentPresetIdx()) / (NPresets() - 1));
            syncControllerValues();
            SendCurrentParamValuesFromDelegate();
            return Steinberg::kResultOk;
        }
        if (action == Action::preview)
        {
            OnIdle();
            SetVST3ParamNormalized (id, double (slot) / (NPresets() - 1));
            for (int i = 0; i < NParams(); ++i)
                display (i, GetParam (i)->ToNormalized (factoryBank[slot].value (i)));
            return Steinberg::kResultOk;
        }
    }
    if (id < static_cast<Steinberg::Vst::ParamID> (NParams()))
    {
        const auto action = vstNotifications.controllerPoint (id, value, running);
        if (action == Action::acknowledge)
        {
            display (id, GetParam (id)->GetNormalized());
            return Steinberg::kResultOk;
        }
        if (action == Action::preview)
        {
            display (id, value);
            return Steinberg::kResultOk;
        }
        // A new stopped edit ends the notification sequence. Hosts can
        // also refresh unchanged controls between two acknowledgements.
        if (!softlotus::VST3Notifications::sameValue (value, GetParam (id)->GetNormalized()))
            vstNotifications.clear();
    }
    else if (id == kBypassParam)
    {
        const bool bypass = value > .5;
        const auto action = vstNotifications.controllerPoint (softlotus::VST3Notifications::bypassLane, bypass, running);
        if (action == Action::acknowledge)
        {
            SetVST3ParamNormalized (id, vstBypass.load());
            return Steinberg::kResultOk;
        }
        if (action == Action::apply && vstBypass.exchange (bypass) != bypass) vstNotifications.clear();
    }
    return iplug::Plugin::setParamNormalized (id, value);
}

void SoftLotus::OnIdle()
{
    // Automation can follow its program in a later block, after the
    // controller has already refreshed the factory values.
    auto changed = pendingVstControls.exchange (0);
    if (changed & bypassFlag)
    {
        SetVST3ParamNormalized (kBypassParam, vstBypass.load());
        changed &= ~bypassFlag;
    }
    if (pendingProgram.load() < 0)
    {
        for (int id = 0; changed; ++id, changed >>= 1)
            if (changed & 1)
            {
                const double value = GetParam (id)->GetNormalized();
                SetVST3ParamNormalized (id, value);
                SendParameterValueFromDelegate (id, value, true);
            }
        return;
    }
    int slot;
    {
        std::lock_guard lock (sessionMutex);
        slot = pendingProgram.exchange (-1);
        if (slot < 0) return;
        session.slot = slot;
        session.user = {};
    }
    SetCurrentPresetIdx (slot);
    SetVST3ParamNormalized (kPresetParam, double (slot) / (NPresets() - 1));
    OnPresetsModified();
    OnRestoreState();
}

void SoftLotus::syncControllerValues()
{
    // Program and bypass have their own IDs. Leave both and the reset defaults alone.
    for (int id = 0; id < NParams(); ++id)
        SetVST3ParamNormalized (id, GetParam (id)->GetNormalized());
}

void SoftLotus::OnHostIdentified()
{
    // iPlug creates the VST3 controller from the defaults after our constructor.
    syncControllerValues();
}

// Both the editor and the host can select a VST3 program. Refresh the
// controller before asking the host to read back the new values.
void SoftLotus::OnPresetsModified()
{
    syncControllerValues();
    if (auto* handler = GetComponentHandler())
        handler->restartComponent (Steinberg::Vst::kParamValuesChanged);
}
#endif

#if IPLUG_DSP
bool SoftLotus::readParameters (softlotus::ParameterSnapshot& target, uint64_t* generation) const
{
    const auto value = [this] (int id) { return GetParam (id)->Value(); };
#if defined VST3_API
    return batch.read (target, value, &vstBypass, generation);
#else
    return batch.read (target, value, nullptr, generation);
#endif
}

// The host can query the tail on another thread, even before processing starts.
int SoftLotus::currentTail() const
{
    softlotus::ParameterSnapshot snapshot;
    if (!readParameters (snapshot)) return lastTail.load (std::memory_order_relaxed);
    const int tail = softlotus::tailSamples (GetSampleRate(), snapshot.core, snapshot.fx, hostTempo.load (std::memory_order_relaxed));
    lastTail.store (tail, std::memory_order_relaxed);
    return tail;
}

#if defined VST3_API || defined CLAP_API || defined AUv3_API
// Keep the host event stream single-pass. Short spans with compatible
// controls can share a DSP call without changing any sample offsets.
struct SoftLotus::AutomationBuffer
{
    SoftLotus& plugin;
    sample** inputs;
    sample** outputs;
    static constexpr int capacity = 128;
    softlotus::EffectChain::Automation targets[capacity];
    int first = 0, size = 0;

    AutomationBuffer (SoftLotus& owner, sample** src, sample** dst) : plugin (owner), inputs (src), outputs (dst) {}

    static bool supports (int id)
    {
        using namespace softlotus;
        constexpr int fx = parameterCount;
        return id == decay || id == fx + effects::eqFrequency || id == fx + effects::outputMix;
    }

    void append (int frame, double bpm)
    {
        const auto& state = plugin.audioParameters;
        if (!size)
        {
            first = frame;
            plugin.dsp.setFXParameters (state.fx, bpm);
        }
        targets[size++] = { state.fx[softlotus::effects::outputMix], state.fx[softlotus::effects::eqFrequency],
                            state.core[softlotus::decay], bpm };
        if (size == capacity) flush();
    }

    void flush()
    {
        if (size) plugin.renderSpan (inputs, outputs, first, size, targets);
        size = 0;
    }
};

void SoftLotus::renderSpan (sample** inputs, sample** outputs, int start, int length,
                            const softlotus::EffectChain::Automation* targets)
{
    const int in = NInChansConnected(), out = NOutChansConnected();
    sample* src[2] {}, *dst[2] {};
    for (int c = 0; c < in; ++c) src[c] = inputs[c] + start;
    for (int c = 0; c < out; ++c) dst[c] = outputs[c] + start;
    dsp.process (src, in, dst, out, length, audioParameters.core, targets);
}

void SoftLotus::updateAudioParameter (int id, double plain)
{
    // Keep this block's coherent snapshot. Re-reading all host parameters
    // here could also pick up a concurrent editor edit mid-block.
    if (id < softlotus::parameterCount) audioParameters.core[id] = static_cast<float> (plain);
    else audioParameters.fx[id - softlotus::parameterCount] = static_cast<float> (plain);
}
#endif

#if defined VST3_API || defined AUv3_API
void SoftLotus::renderHostSpan (sample** inputs, sample** outputs, int start, int length, bool bypass)
{
    const int in = NInChansConnected(), out = NOutChansConnected();
    if (bypass)
    {
        // Age the existing tail without feeding the dry signal into it.
        dsp.process<sample> (nullptr, 0, nullptr, 0, length, audioParameters.core);
        for (int c = 0; c < out; ++c)
        {
            auto* dst = outputs[c] + start;
            if (!in) std::fill_n (dst, length, sample {});
            else
            {
                const auto* src = inputs[std::min (c, in - 1)] + start;
                std::transform (src, src + length, dst, [] (sample x) { return std::isfinite (x) ? x : sample {}; });
            }
        }
    }
    else renderSpan (inputs, outputs, start, length);
}
#endif

#if defined AUv3_API
#include "apple/Automation.h"
#endif

#if defined VST3_API
namespace
{
// VST3 supplies one sorted queue per automated parameter. Keep only its next
// point, so dense automation never needs an allocation or an event-count cap.
struct VstLane
{
    Steinberg::Vst::IParamValueQueue* queue = nullptr;
    Steinberg::Vst::ParamID id = 0;
    Steinberg::int32 index = 0, count = 0, offset = -1;
    double value = 0;
    bool continuous = false;
    int previousOffset = -1;
    double previousValue = 0;

    void advance (int frames)
    {
        while (index < count)
        {
            if (queue->getPoint (index++, offset, value) == Steinberg::kResultOk
                && value >= 0. && value <= 1.)
            {
                offset = std::clamp<int> (offset, 0, frames);
                return;
            }
        }
        offset = -1;
    }
};
}

// Queue cursors and final targets belong to one audio block. Walking a lane
// changes only the audio snapshot. No host callback runs inside publish().
struct SoftLotus::VstBlock
{
    SoftLotus& plugin;
    const int frames;
    std::array<VstLane, std::tuple_size_v<softlotus::SoundValues> + 2> lanes;
    size_t used = 1;
    softlotus::VST3Notifications::Block notifications;
    softlotus::SoundValues values {};
    uint64_t changed = 0;
    bool bypass, hasBypass = false;

    VstBlock (SoftLotus& owner, int length)
        : plugin (owner), frames (length), notifications (owner.vstNotifications), bypass (owner.audioParameters.bypass)
    {
        const auto controls = static_cast<Steinberg::Vst::ParamID> (plugin.NParams());
        const int count = plugin.vstChanges ? plugin.vstChanges->getParameterCount() : 0;
        for (int i = 0; i < count; ++i)
        {
            auto* queue = plugin.vstChanges->getParameterData (i);
            if (!queue) continue;
            const auto id = queue->getParameterId();
            if (id != kPresetParam && id != kBypassParam && id >= controls) continue;
            if (id != kPresetParam && used >= lanes.size()) continue;
            // Lane zero goes first so explicit points override a same-sample recall.
            auto& lane = lanes[id == kPresetParam ? 0 : used++];
            lane = { queue, id, 0, queue->getPointCount() };
            if (id < controls && plugin.GetParam (id)->Type() == IParam::kTypeDouble)
            {
                lane.continuous = true;
                const auto plain = id < softlotus::parameterCount ? plugin.audioParameters.core[id]
                    : plugin.audioParameters.fx[id - softlotus::parameterCount];
                lane.previousValue = plugin.GetParam (id)->ToNormalized (plain);
            }
            lane.advance (frames);
        }
    }

    bool canBatchRamps() const
    {
        return !bypass && lanes[0].offset < 0 && used > 1
            && std::all_of (lanes.begin() + 1, lanes.begin() + used, [] (const VstLane& lane) {
                return lane.offset < 0 || (lane.continuous && AutomationBuffer::supports (lane.id));
            });
    }

    void apply (int id, double plain)
    {
        plugin.updateAudioParameter (id, plain);
        values[id] = plain;
        changed |= uint64_t { 1 } << id;
    }

    // Apply all points at start and return the next render boundary.
    int advance (int start)
    {
        int end = frames;
        bool recalled = false;
        for (size_t i = 0; i < used; ++i)
        {
            auto& lane = lanes[i];
            while (lane.offset >= 0 && lane.offset <= start)
            {
                if (lane.id == kPresetParam)
                {
                    recalled = true;
                    const int program = static_cast<int> (std::round (lane.value * (plugin.NPresets() - 1)));
                    notifications.recall (program);
                    for (int id = 0; id < plugin.NParams(); ++id) apply (id, plugin.factoryBank[program].value (id));
                }
                else if (lane.id == kBypassParam)
                {
                    bypass = lane.value > .5;
                    hasBypass = true;
                    notifications.recordPoint (softlotus::VST3Notifications::bypassLane, bypass);
                }
                else
                {
                    notifications.recordPoint (lane.id, lane.value);
                    apply (lane.id, plugin.GetParam (lane.id)->FromNormalized (lane.value));
                }
                lane.previousOffset = lane.offset;
                lane.previousValue = lane.value;
                lane.advance (frames);
            }
            if (lane.offset < 0) continue;
            // VST3 permits a straight segment to be encoded by its endpoint
            // alone. Sample -1 holds the previous block's final value. Only
            // varying, continuous lanes need a new target at every sample.
            if (lane.continuous && lane.previousValue != lane.value)
            {
                if (start > lane.previousOffset)
                {
                    const double t = double (start - lane.previousOffset) / (lane.offset - lane.previousOffset);
                    const double normalized = std::lerp (lane.previousValue, lane.value, t);
                    apply (lane.id, plugin.GetParam (lane.id)->FromNormalized (normalized));
                }
                end = std::min (end, start + 1);
            }
            else
            {
                // A flat segment still owns its target across a program
                // recall, even without a redundant point at this sample.
                if (recalled && lane.continuous && start > lane.previousOffset)
                    apply (lane.id, plugin.GetParam (lane.id)->FromNormalized (lane.value));
                end = std::min<int> (end, lane.offset);
            }
        }
        return end;
    }

    void publish()
    {
        // A restore or grouped edit that overtook this block wins as a
        // whole, including the program and bypass bit.
        if (!changed && !hasBypass)
        {
            plugin.vstNotifications.endBlockSequence();
            return;
        }
        plugin.batch.publishAudio (plugin.audioGeneration, [&] () noexcept {
            changed &= ~plugin.batch.manualEdits();
            auto mask = changed;
            for (int id = 0; mask; ++id, mask >>= 1)
                if (mask & 1) plugin.GetParam (id)->Set (values[id]);
            if (changed || hasBypass) plugin.vstNotifications.publish (notifications);
            if (notifications.last >= 0) plugin.pendingProgram.store (notifications.last);
            else if (changed) plugin.pendingVstControls.fetch_or (changed);
            if (hasBypass)
            {
                plugin.vstBypass.store (bypass);
                plugin.pendingVstControls.fetch_or (bypassFlag);
            }
        });
    }
};

void SoftLotus::processVstBlock (sample** inputs, sample** outputs, int frames, double bpm)
{
    VstBlock block (*this, frames);
    AutomationBuffer automation (*this, inputs, outputs);
    const bool batchRamps = block.canBatchRamps();
    int start = 0;
    do
    {
        const int end = block.advance (start);
        if (batchRamps && end == start + 1)
            automation.append (start, bpm);
        else if (frames)
        {
            automation.flush();
            dsp.setFXParameters (audioParameters.fx, bpm);
            renderHostSpan (inputs, outputs, start, end - start, block.bypass);
        }
        start = end;
    } while (start < frames);
    automation.flush();
    block.publish();
    audioParameters.bypass = block.bypass;
}

Steinberg::tresult PLUGIN_API SoftLotus::setBusArrangements (Steinberg::Vst::SpeakerArrangement* inputs,
    Steinberg::int32 numInputs, Steinberg::Vst::SpeakerArrangement* outputs, Steinberg::int32 numOutputs)
{
    // iPlug rebuilds the buses. VST3 keeps their activation across layout changes.
    const auto inputActive = !audioInputs.empty() && audioInputs.front()->isActive();
    const auto outputActive = !audioOutputs.empty() && audioOutputs.front()->isActive();
    const auto result = iplug::Plugin::setBusArrangements (inputs, numInputs, outputs, numOutputs);
    if (result == Steinberg::kResultOk)
    {
        if (!audioInputs.empty()) audioInputs.front()->setActive (inputActive);
        if (!audioOutputs.empty()) audioOutputs.front()->setActive (outputActive);
    }
    return result;
}

Steinberg::tresult PLUGIN_API SoftLotus::setProcessing (Steinberg::TBool state)
{
    const auto result = iplug::Plugin::setProcessing (state);
    if (result == Steinberg::kResultOk)
    {
        if (state && !vstProcessing.load()) vstNotifications.clear();
        vstProcessing.store (state != 0);
    }
    return result;
}

Steinberg::tresult PLUGIN_API SoftLotus::process (Steinberg::Vst::ProcessData& data)
{
    using namespace Steinberg::Vst;
    // iPlug reads tempo unconditionally. Keep the last valid BPM across missing
    // or partial contexts without changing any host-owned transport fields.
    auto context = data.processContext ? *data.processContext : ProcessContext {};
    if (!(context.state & ProcessContext::kTempoValid) || !std::isfinite (context.tempo) || context.tempo <= 0)
        context.tempo = hostTempo.load (std::memory_order_relaxed);
    auto block = data;
    block.processContext = &context;
    // Keep the adapter's bus and precision conversion, but consume the
    // original queues inside ProcessBlock at the requested sample offsets.
    vstChanges = data.inputParameterChanges;
    block.inputParameterChanges = nullptr;
    if (data.numSamples <= 0)
    {
        // A parameter-only flush has no audio buses.
        hostTempo.store (context.tempo, std::memory_order_relaxed);
        batch.beginAutomation();
        readParameters (audioParameters, &audioGeneration);
        processVstBlock (nullptr, nullptr, 0, context.tempo);
        vstChanges = nullptr;
        return Steinberg::kResultOk;
    }
    // An inactive bus can be omitted or carry unrelated channel pointers.
    // iPlug otherwise reconnects every input described by ProcessData.
    if (!block.numInputs || audioInputs.empty() || !audioInputs.front()->isActive())
    {
        block.numInputs = 0;
        SetChannelConnections (ERoute::kInput, 0, MaxNChannels (ERoute::kInput), false);
    }
    if (!block.numOutputs || audioOutputs.empty() || !audioOutputs.front()->isActive())
    {
        block.numOutputs = 0;
        SetChannelConnections (ERoute::kOutput, 0, MaxNChannels (ERoute::kOutput), false);
    }
    const auto result = iplug::Plugin::process (block);
    vstChanges = nullptr;
    if (block.numOutputs) data.outputs[0].silenceFlags = 0;
    return result;
}

Steinberg::uint32 PLUGIN_API SoftLotus::getTailSamples()
{
    return currentTail();
}
#elif defined CLAP_API
static bool hasTempo (const clap_event_transport_t& transport)
{
    return (transport.flags & CLAP_TRANSPORT_HAS_TEMPO)
        && std::isfinite (transport.tempo) && transport.tempo > 0.;
}

// Both entry points collect final values locally. A state load can run while
// the host supplies events, so publish only once, after the last host call.
struct SoftLotus::ClapValues
{
    softlotus::SoundValues values {};
    uint64_t changed = 0;

    int collect (SoftLotus& plugin, const clap_event_header_t& event)
    {
        if (event.space_id != CLAP_CORE_EVENT_SPACE_ID || event.type != CLAP_EVENT_PARAM_VALUE
            || event.size < sizeof (clap_event_param_value_t)) return -1;
        const auto& change = reinterpret_cast<const clap_event_param_value_t&> (event);
        if (change.param_id >= static_cast<clap_id> (plugin.NParams()) || !std::isfinite (change.value)) return -1;
        const int id = static_cast<int> (change.param_id);
        const auto* parameter = plugin.GetParam (id);
        // CLAP_PARAM_IS_STEPPED specifies truncation. Constrain alone rounds.
        values[id] = parameter->Type() == IParam::kTypeDouble ? parameter->FromNormalized (change.value)
                                                             : parameter->Constrain (std::trunc (change.value));
        changed |= uint64_t { 1 } << id;
        return id;
    }

    void publish (SoftLotus& plugin, uint64_t stamp)
    {
        if (!changed) return;
        const auto write = [&] () noexcept {
            changed &= ~plugin.batch.manualEdits();
            plugin.SupersedePendingValues (changed);
            auto mask = changed;
            for (int id = 0; mask; ++id, mask >>= 1)
                if (mask & 1) plugin.GetParam (id)->Set (values[id]);
        };
        if (!plugin.batch.publishAudio (stamp, write)) return;
#if IPLUG_EDITOR
        plugin.pendingControls.fetch_or (changed, std::memory_order_release);
#endif
    }
};

void SoftLotus::paramsFlush (const clap_input_events_t* in, const clap_output_events_t* out) noexcept
{
    const auto stamp = batch.beginAutomation();
    ClapValues changes;
    const auto count = in ? in->size (in) : 0;
    for (uint32_t i = 0; i < count; ++i)
        if (const auto* event = in->get (in, i)) changes.collect (*this, *event);
    changes.publish (*this, stamp);
    FlushClapOutput (out);
    // Active flushes run on the audio thread. A sleeping host may never
    // call process() to deliver an updated tail after a parameter change.
    // Leave iPlug's local countdown alone for hosts without this extension.
    if (isActive() && _host.canUseTail()) FlushClapTail (currentTail());
}

clap_process_status SoftLotus::process (const clap_process* input) noexcept
{
    // A sleeping host can skip silent blocks even while the dry mix hides
    // an active delay. Age short gaps, but bound catch-up to one buffer.
    const bool timed = nextSteadyTime >= 0 && input->steady_time >= 0;
    const auto gap = timed ? input->steady_time - nextSteadyTime : 0;
    if (gap > input->frames_count || (!timed && clapStopped))
        dsp.reset (GetSampleRate(), audioParameters.core, true, audioParameters.fx, hostTempo.load (std::memory_order_relaxed));
    else if (gap > 0)
        dsp.process<sample> (nullptr, 0, nullptr, 0, static_cast<int> (gap), audioParameters.core);
    clapStopped = false;
    nextSteadyTime = input->steady_time >= 0 && input->steady_time <= INT64_MAX - input->frames_count
                   ? input->steady_time + input->frames_count : -1;

    // This effect has no note ports. Keep iPlug's audio conversion, transport,
    // output events and sleep handling.
    auto block = *input;
    tempoIncrement = block.transport && hasTempo (*block.transport) && std::isfinite (block.transport->tempo_inc)
                   ? block.transport->tempo_inc : 0.;
    clapChanges = block.in_events;
    block.in_events = nullptr;
    const int previousTail = GetTailSize();
    const bool wasTransitioning = dsp.tailTransitioning();
    const auto status = ProcessClapAudio (&block);
    clapChanges = nullptr;
    if (status == CLAP_PROCESS_ERROR) return status;
    // The last fading tap can still excite downstream stages. Count their
    // tail from the handoff, even if the whole fade fit inside this block.
    if (dsp.tailTransitioning() || (GetTailSize() && (wasTransitioning || GetTailSize() < previousTail)))
    {
        RestartClapTail();
        return CLAP_PROCESS_CONTINUE;
    }
    return status;
}

void SoftLotus::processClapBlock (sample** inputs, sample** outputs, int frames, double& bpm)
{
    int start = 0;
    ClapValues changes;
    AutomationBuffer automation (*this, inputs, outputs);
    const auto count = clapChanges ? clapChanges->size (clapChanges) : 0;
    const auto renderTo = [&] (int end) {
        if (end <= start) return;
        const bool retime = tempoIncrement != 0. && audioParameters.fx[softlotus::effects::delaySync] >= .5f;
        if (retime || (count >= 16 && end - start == 1))
        {
            // Repeated addition preserves the tempo at tap rounding boundaries.
            for (; start < end; ++start)
            {
                automation.append (start, bpm);
                const double next = bpm + tempoIncrement;
                if (std::isfinite (next) && next > 0.) bpm = next;
                else tempoIncrement = 0.;
            }
            return;
        }
        automation.flush();
        dsp.setFXParameters (audioParameters.fx, bpm);
        renderSpan (inputs, outputs, start, end - start);
        const double next = bpm + (end - start) * tempoIncrement;
        if (std::isfinite (next) && next > 0.) bpm = next;
        else tempoIncrement = 0.;
        start = end;
    };
    // CLAP events are time-ordered. Apply every value at one offset before
    // starting the next span, using the same plain/normalized mapping as flush.
    for (uint32_t i = 0; i < count; ++i)
    {
        const auto* event = clapChanges->get (clapChanges, i);
        if (!event || event->space_id != CLAP_CORE_EVENT_SPACE_ID || event->time >= static_cast<uint32_t> (frames))
            continue;
        if (event->type == CLAP_EVENT_TRANSPORT && event->size >= sizeof (clap_event_transport_t))
        {
            const auto& transport = *reinterpret_cast<const clap_event_transport_t*> (event);
            renderTo (static_cast<int> (event->time));
            automation.flush();
            if (hasTempo (transport)) bpm = transport.tempo;
            tempoIncrement = hasTempo (transport) && std::isfinite (transport.tempo_inc) ? transport.tempo_inc : 0.;
            continue;
        }
        const int id = changes.collect (*this, *event);
        if (id < 0) continue;
        renderTo (static_cast<int> (event->time));
        if (!AutomationBuffer::supports (id)) automation.flush();
        updateAudioParameter (id, changes.values[id]);
    }
    renderTo (frames);
    automation.flush();
    // The adapter keeps this tempo if the next transport omits it.
    mTimeInfo.mTempo = bpm;
    changes.publish (*this, audioGeneration);
}

uint32_t SoftLotus::tailGet() const noexcept
{
    return currentTail();
}
#elif defined AUv3_API
double SoftLotus::GetAUTailTime() const
{
    const auto rate = GetSampleRate();
    return rate > 0. ? currentTail() / rate : 0.;
}

void SoftLotus::OnIdle()
{
#if IPLUG_EDITOR
    refreshChangedControls();
#endif
    // Property queries are synchronous. Only listener callbacks need to wait
    // for the main thread, including changes caused by transport tempo.
    const double seconds = GetAUTailTime();
    if (seconds == notifiedTailSeconds) return;
    notifiedTailSeconds = seconds;
    InformHostOfTailChange();
}

void SoftLotus::OnPresetsModified()
{
    // RestorePreset updates the editor itself. Refresh the host's cached
    // program and parameter values after the complete recall is visible.
    InformHostOfPresetChange();
    DirtyParametersFromUI();
}
#endif

void SoftLotus::OnReset()
{
#if defined CLAP_API
    clapStopped = false;
    nextSteadyTime = -1;
#endif
    visualLevels.reset();
    readParameters (audioParameters, &audioGeneration);
    const auto& parameters = audioParameters.core;
    const auto& fx = audioParameters.fx;
    const double bpm = hostTempo.load (std::memory_order_relaxed);
    dsp.reset (GetSampleRate(), parameters, true, fx, bpm);
    // PLUG_LATENCY already declares zero. A reset can run on the audio thread,
    // where issuing a host restart for an unchanged latency is unsafe.
    static_assert (PLUG_LATENCY == 0);
    const int tail = softlotus::tailSamples (GetSampleRate(), parameters, fx, bpm);
    lastTail.store (tail, std::memory_order_relaxed);
    SetTailSize (tail);
}

void SoftLotus::ProcessBlock (sample** inputs, sample** outputs, int frames)
{
#if defined VST3_API || defined CLAP_API || defined AUv3_API
    batch.beginAutomation();
#endif
    double bpm = softlotus::effects::validTempo (GetTempo());
    const auto capturedInput = visualLevels.captureInput (inputs, NInChansConnected(), frames);
    readParameters (audioParameters, &audioGeneration);
    const auto& parameters = audioParameters.core;
    const auto& fx = audioParameters.fx;
#if defined CLAP_API
    processClapBlock (inputs, outputs, frames, bpm);
#endif
    hostTempo.store (bpm, std::memory_order_relaxed);
#if defined CLAP_API
    // iPlug notifies the host after processing and handles sleep for older hosts.
    const int tail = softlotus::tailSamples (GetSampleRate(), parameters, fx, bpm);
    if (tail != GetTailSize())
    {
        lastTail.store (tail, std::memory_order_relaxed);
        SetTailSize (tail);
    }
#else
#if defined AUv3_API
    if (auEvents || GetBypassed())
        processAUBlock (inputs, outputs, frames, bpm);
    else
#elif defined VST3_API
    if (audioParameters.bypass || vstChanges)
        processVstBlock (inputs, outputs, frames, bpm);
    else
#endif
    {
#if defined VST3_API
        vstNotifications.endBlockSequence();
#endif
        dsp.setFXParameters (fx, bpm);
        dsp.process (inputs, NInChansConnected(), outputs, NOutChansConnected(), frames, parameters);
    }
#endif
    visualLevels.captureOutput (capturedInput, outputs, NOutChansConnected(), frames);
}
#endif
