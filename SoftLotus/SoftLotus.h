#pragma once

#include "IPlug_include_in_plug_hdr.h"
#if defined VST3_API
#include "VST3Notifications.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#endif
#include "dsp/EffectChain.h"
#include "state/Session.h"
#include "ParameterBatch.h"
#include <filesystem>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>
#include "visualization/AudioVisualLevels.h"

class SoftLotus final : public iplug::Plugin
{
public:
    explicit SoftLotus (const iplug::InstanceInfo& info);
    bool SerializeState (iplug::IByteChunk& chunk) const override;
    int UnserializeState (const iplug::IByteChunk& chunk, int startPos) override;
#if defined VST3_API || defined CLAP_API || defined AUv3_API
    void SendParameterValueFromUI (int id, double normalized) override;
#endif
#if defined VST3_API
    Steinberg::Vst::ParamValue PLUGIN_API getParamNormalized (Steinberg::Vst::ParamID id) override;
    Steinberg::tresult PLUGIN_API setParamNormalized (Steinberg::Vst::ParamID id, Steinberg::Vst::ParamValue value) override;
    Steinberg::tresult PLUGIN_API getParamStringByValue (Steinberg::Vst::ParamID id,
        Steinberg::Vst::ParamValue normalized, Steinberg::Vst::String128 text) override;
    Steinberg::tresult PLUGIN_API getParamValueByString (Steinberg::Vst::ParamID id,
        Steinberg::Vst::TChar* text, Steinberg::Vst::ParamValue& normalized) override;
#elif defined CLAP_API
    bool stateLoad (const clap_istream* stream) noexcept override;
    bool paramsTextToValue (clap_id id, const char* text, double* value) noexcept override;
    void BeginInformHostOfParamChange (int id) override;
    void InformHostOfParamChange (int id, double normalized) override;
    void EndInformHostOfParamChange (int id) override;
#if IPLUG_EDITOR
    void OnIdle() override;
#endif
#endif
#if IPLUG_EDITOR && (defined CLAP_API || defined AUv3_API)
    void SendParameterValueFromAPI (int id, double value, bool normalized) override;
    void SendParameterValueFromDelegate (int id, double value, bool normalized) override;
#endif

#if IPLUG_DSP
    void OnReset() override;
#if defined VST3_API
    Steinberg::tresult PLUGIN_API setBusArrangements (Steinberg::Vst::SpeakerArrangement* inputs,
        Steinberg::int32 numInputs, Steinberg::Vst::SpeakerArrangement* outputs, Steinberg::int32 numOutputs) override;
    Steinberg::tresult PLUGIN_API setProcessing (Steinberg::TBool state) override;
    Steinberg::tresult PLUGIN_API process (Steinberg::Vst::ProcessData& data) override;
    Steinberg::tresult PLUGIN_API getState (Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API setState (Steinberg::IBStream* state) override;
    Steinberg::uint32 PLUGIN_API getTailSamples() override;
#elif defined CLAP_API
    clap_process_status process (const clap_process* block) noexcept override;
    void paramsFlush (const clap_input_events_t* in, const clap_output_events_t* out) noexcept override;
    void stopProcessing() noexcept override { clapStopped = true; }
    uint32_t tailGet() const noexcept override;
#elif defined AUv3_API
    double GetAUTailTime() const override;
    AUPreset GetAUPreset() const override;
    OSStatus SetAUCustomPreset (CFStringRef name) override;
    void OnIdle() override;
    void OnPresetsModified() override;
    OSStatus SetState (CFPropertyListRef state) override;
#endif
    void ProcessBlock (iplug::sample** inputs, iplug::sample** outputs, int frames) override;
#endif

    [[nodiscard]] softlotus::ParameterBatch::Edit editParameters() { return softlotus::ParameterBatch::Edit (batch); }

private:
    friend class HeaderPresetControl;
    std::vector<softlotus::PresetIssue> factoryIssues;
    std::array<softlotus::FactoryPreset, softlotus::factoryPresets.size()> factoryBank;
    using Sound = softlotus::state::Sound;
    using Session = softlotus::state::Session;
    using Selection = softlotus::state::Selection;
    std::pair<Session, Sound> captureComparison (bool* bypass = nullptr) const;
    enum class Recall { factory, project };
    void applyState (const softlotus::SoundValues& values, const Session& next, Recall source,
                     std::optional<bool> bypass = std::nullopt);
    bool restoreSession (std::span<const uint8_t> bytes, std::optional<bool> bypass = std::nullopt);

    // Editor and host state callbacks only. Never hold across host calls, file I/O
    // or drawing. Audio processing uses ParameterBatch exclusively.
    mutable std::mutex sessionMutex;
    Session session;
    Session sessionSnapshot() const
    {
        std::lock_guard lock (sessionMutex);
        return sessionLocked();
    }
    Session sessionLocked() const
    {
#if defined VST3_API
        // Saving a session may precede the controller's next idle callback.
        if (const int slot = pendingProgram.load(); slot >= 0)
            return { slot, {}, session.other, session.playingB };
#endif
        return session;
    }

    void registerFactoryPresets();
    void selectSlot (int slot);
#if defined AUv3_API
    double notifiedTailSeconds = -1.; // Main thread only.
#endif
#if defined VST3_API
    std::atomic<bool> vstProcessing { false };
    std::atomic<int> pendingProgram { -1 }; // Published, awaiting controller refresh.
    std::atomic<uint64_t> pendingVstControls { 0 };
    static constexpr uint64_t bypassFlag = uint64_t { 1 } << 63;
    static_assert (std::tuple_size_v<softlotus::SoundValues> < 64);

    struct VstBlock;
    softlotus::VST3Notifications vstNotifications;
    std::atomic<bool> vstBypass { false };
    Steinberg::Vst::IParameterChanges* vstChanges = nullptr; // Borrowed during process() only.
    void processVstBlock (iplug::sample** inputs, iplug::sample** outputs, int frames, double bpm);
    void OnIdle() override;
    void OnHostIdentified() override;
    void syncControllerValues();
    void OnPresetsModified() override;
#endif

    softlotus::visualization::AudioVisualLevels visualLevels;
    softlotus::ParameterBatch batch;

#if IPLUG_EDITOR
#if defined CLAP_API || defined AUv3_API
    void refreshChangedControls();
    static_assert (std::tuple_size_v<softlotus::SoundValues> <= 64);
    static_assert (std::atomic<uint64_t>::is_always_lock_free);
    std::atomic<uint64_t> pendingControls { 0 };
    uint64_t afterCapture = 0;
#endif
    // View preferences belong to this instance, outside the audio session state.
    bool advancedView = false;
    int editorWidth = PLUG_WIDTH;
    int basicHeight = PLUG_HEIGHT;
    static constexpr int advancedEditorHeight = 860;
    int advancedHeight = advancedEditorHeight;
    // One temporary edit per A/B side, protected by sessionMutex. Never serialized.
    std::array<Sound, 2> presetUndo;
    bool hasPresetUndo (bool playingB) const;
    void rememberPresetEdit (const Session& current, const Sound& active);
    void undoPresetChange();
    softlotus::FactoryPreset referencePreset (const Session& current) const;
    void recallFactoryFromUI (int slot);
    void recallUserFromUI (const std::filesystem::path& directory, const softlotus::UserPreset& preset);
    enum class UserEdit { saveAs, save, rename, erase };
    void editUserPreset (const std::filesystem::path& directory, const Selection& target, UserEdit action,
                         std::string_view name = {});
    void notifySessionEdit();
    void switchComparisonSide (bool nextB);
    void copyComparisonSide();
    Sound referenceSound (const Session& current) const;
    void applySound (const Sound& sound, const Sound* alternate = nullptr);
    void configureEditor();
    bool OnHostRequestingAboutBox() override;
#ifdef SOFTLOTUS_IPAD
    void OnParentWindowResize (int width, int height) override;
    bool OnHostRequestingSupportedViewConfiguration (int width, int height) override;
#elif defined AUv3_API
    int hostWidth = PLUG_WIDTH, hostHeight = PLUG_HEIGHT;
    void requestMacEditorSize();
    void OnParentWindowResize (int width, int height) override;
#endif
    void OnUIClose() override;
#endif

#if IPLUG_DSP
#if defined CLAP_API
    const clap_input_events_t* clapChanges = nullptr; // Borrowed during process() only.
    int64_t nextSteadyTime = -1;
    bool clapStopped = false;
    double tempoIncrement = 0.;
    struct ClapValues;
    void processClapBlock (iplug::sample** inputs, iplug::sample** outputs, int frames, double& bpm);
#endif
#if defined VST3_API || defined CLAP_API || defined AUv3_API
    struct AutomationBuffer;
#if defined VST3_API || defined AUv3_API
    void renderHostSpan (iplug::sample** inputs, iplug::sample** outputs, int start, int length, bool bypass);
#endif
#if defined AUv3_API
    void processAUBlock (iplug::sample** inputs, iplug::sample** outputs, int frames, double bpm);
#endif
    void renderSpan (iplug::sample** inputs, iplug::sample** outputs, int start, int length,
                     const softlotus::EffectChain::Automation* targets = nullptr);
    void updateAudioParameter (int id, double plain);
#endif
    bool readParameters (softlotus::ParameterSnapshot& target, uint64_t* generation = nullptr) const;
    int currentTail() const;
    static_assert (std::atomic<double>::is_always_lock_free); // iPlug parameter values
    static_assert (std::atomic<int>::is_always_lock_free);
    std::atomic<double> hostTempo { 120. };
    mutable std::atomic<int> lastTail { 0 };
    softlotus::ParameterSnapshot audioParameters;
    uint64_t audioGeneration = 0;
    softlotus::EffectChain dsp;
#endif
};
