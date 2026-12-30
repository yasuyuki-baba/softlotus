#include "../PresetPaths.h"
#include "../SoftLotus.h"

#if IPLUG_EDITOR
#if defined CLAP_API
#include "host-proxy.hxx"
#endif

softlotus::FactoryPreset SoftLotus::referencePreset (const Session& current) const
{
    const auto& user = current.user;
    if (!user) return factoryBank[current.slot];
    softlotus::FactoryPreset preset;
    preset.name = user.name.data();
    std::copy_n (user.values.begin(), preset.settings.size(), preset.settings.begin());
    std::copy_n (user.values.begin() + preset.settings.size(), preset.fx.size(), preset.fx.begin());
    return preset;
}

bool SoftLotus::hasPresetUndo (bool playingB) const
{
    std::lock_guard lock (sessionMutex);
    return presetUndo[playingB].slot >= 0;
}

void SoftLotus::rememberPresetEdit (const Session& current, const Sound& active)
{
    // Browsing unedited sounds must not displace the last unsaved edit.
    if (!referencePreset (current).modified ([&] (int id) { return active.values[id]; })) return;
    std::lock_guard lock (sessionMutex);
    presetUndo[current.playingB] = active;
}

void SoftLotus::undoPresetChange()
{
    const auto [current, active] = captureComparison();
    Sound target;
    {
        std::lock_guard lock (sessionMutex);
        if (sessionLocked().selection() != current.selection()) return;
        target = std::exchange (presetUndo[current.playingB], Sound {});
    }
    if (target.slot < 0) return;
    // If the new sound was edited too, keep it available on the same button.
    rememberPresetEdit (current, active);
    applySound (target);
    notifySessionEdit();
}

void SoftLotus::recallFactoryFromUI (int slot)
{
    const auto [current, active] = captureComparison();
    if (!current.user && slot == current.slot)
    {
        rememberPresetEdit (current, active);
        applySound (referenceSound (current));
        return;
    }
    if (!RestorePreset (slot)) return;
    rememberPresetEdit (current, active);
#if defined CLAP_API
    if (_host.canUseParams()) _host.paramsRescan (CLAP_PARAM_RESCAN_VALUES);
#endif
    notifySessionEdit();
}

// The reference or A/B side can change even if every parameter stays the same.
void SoftLotus::notifySessionEdit()
{
#if defined CLAP_API
    if (_host.canUseState()) _host.stateMarkDirty();
#elif defined VST3_API
    setDirty (true);
#endif
}

void SoftLotus::recallUserFromUI (const softlotus::UserPreset& entry)
{
    const auto preset = softlotus::presets::userLibrary().load (entry);
    const auto [current, active] = captureComparison();
    rememberPresetEdit (current, active);
    applySound ({ current.slot, preset.values, preset });
    notifySessionEdit();
}

// A host recall can change the selected preset or A/B side while a menu,
// text entry or confirmation is open. Never redirect an edit to that sound.
void SoftLotus::editUserPreset (const Selection& target, UserEdit action, std::string_view name)
{
    const auto [current, active] = captureComparison();
    if (current.selection() != target) return;
    auto updated = target.user;
    auto library = softlotus::presets::userLibrary();
    switch (action)
    {
        case UserEdit::saveAs:
            updated.setName (name);
            updated.store (active.values);
            library.add (updated);
            break;
        case UserEdit::save:
            updated.store (active.values);
            library.save (target.user, updated);
            break;
        case UserEdit::rename:
            updated.setName (name);
            library.save (target.user, updated);
            break;
        case UserEdit::erase:
            library.erase (target.user);
            updated = {}; // Detach the reference without changing live values.
            break;
    }
    {
        std::lock_guard lock (sessionMutex);
        if (sessionLocked().selection() != target) return;
        session.user = updated;
    }
    notifySessionEdit();
}

// Read the program and the live values from the same audio publication,
// including a VST3 program change still waiting for controller refresh.
std::pair<SoftLotus::Session, SoftLotus::Sound> SoftLotus::captureComparison() const
{
    std::pair<Session, Sound> result;
    batch.captureSession ([&] {
        auto& [current, active] = result;
        current = sessionSnapshot();
        active.slot = current.slot;
        active.reference = current.user;
        for (int id = 0; id < NParams(); ++id) active.values[id] = GetParam (id)->Value();
    });
    return result;
}

void SoftLotus::switchComparisonSide (bool nextB)
{
    const auto [current, active] = captureComparison();
    if (nextB == current.playingB) return;
    const auto target = current.other.slot < 0 ? referenceSound (current) : current.other;
    applySound (target, &active);
    notifySessionEdit();
}

void SoftLotus::copyComparisonSide()
{
    const auto [current, active] = captureComparison();
    {
        std::lock_guard lock (sessionMutex);
        if (sessionLocked().selection() != current.selection()) return;
        session.other = active;
    }
    notifySessionEdit();
}

SoftLotus::Sound SoftLotus::referenceSound (const Session& current) const
{
    if (current.user) return { current.slot, current.user.values, current.user };
    Sound sound { current.slot };
    const auto& preset = factoryBank[sound.slot];
    for (int id = 0; id < NParams(); ++id) sound.values[id] = preset.value (id);
    return sound;
}

void SoftLotus::applySound (const Sound& sound, const Sound* alternate)
{
#if defined AU_API || defined VST3_API
    const int previousSlot = sessionSnapshot().slot;
#endif
    {
        const auto edit = editParameters();
        {
            std::lock_guard lock (sessionMutex);
            session.slot = sound.slot;
            session.user = sound.reference;
            if (alternate)
            {
                session.other = *alternate;
                session.playingB = !session.playingB;
            }
        }
        selectSlot (sound.slot);
        for (int id = 0; id < NParams(); ++id)
        {
            auto* param = GetParam (id);
            const auto target = param->ToNormalized (sound.values[id]);
            if (std::abs (target - param->GetNormalized()) < 1e-10) continue;
            BeginInformHostOfParamChangeFromUI (id);
            SendParameterValueFromUI (id, target);
            EndInformHostOfParamChangeFromUI (id);
        }
        SendCurrentParamValuesFromDelegate();
    }
    // A/B and Undo can switch slots without RestorePreset. Finish the edit
    // before notifying hosts that may query the new sound synchronously.
#if defined AU_API
    if (previousSlot != sound.slot) InformHostOfPresetChange();
#elif defined VST3_API
    if (previousSlot != sound.slot) OnPresetsModified();
#endif
}

#endif
