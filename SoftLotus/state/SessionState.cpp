#include "../SoftLotus.h"
#include "SessionDecoder.h"

using namespace iplug;
using namespace softlotus::state;

namespace
{
bool appendProgram (IByteChunk& chunk, int32_t slot, uint32_t tag = programTag)
{
    return chunk.Put (&tag) > 0 && chunk.Put (&slot) > 0;
}
}

#if defined VST3_API
Steinberg::tresult PLUGIN_API SoftLotus::getState (Steinberg::IBStream* state)
{
    using namespace Steinberg;
    if (!state) return kInvalidArgument;
    IByteChunk payload;
    bool saved = false;
    batch.captureSession ([&] {
        payload.Clear();
        const int32 bypass = vstBypass.load();
        saved = SerializeState (payload) && payload.Put (&bypass) > 0;
    });
    if (!saved) return kResultFalse;
    for (int offset = 0; offset < payload.Size();)
    {
        int32 count = 0;
        const auto remaining = payload.Size() - offset;
        if (state->write (payload.GetData() + offset, remaining, &count) != kResultOk
            || count <= 0 || count > remaining) return kResultFalse;
        offset += count;
    }
    return kResultOk;
}

Steinberg::tresult PLUGIN_API SoftLotus::setState (Steinberg::IBStream* state)
{
    // The pinned adapter seeks to the return value of UnserializeState even
    // on failure. Read once and validate the trailing bypass word up front.
    using namespace Steinberg;
    if (!state) return kInvalidArgument;
    constexpr int word = sizeof (int32);
    constexpr int capacity = maxSessionBytes + word + 1; // Detect an oversized stream.
    std::array<uint8_t, capacity> payload {};
    int size = 0;
    while (size < capacity)
    {
        int32 count = 0;
        const auto result = state->read (payload.data() + size, capacity - size, &count);
        if (count < 0 || count > capacity - size) return kResultFalse;
        if (result != kResultOk && result != kResultFalse && GetHost() != kHostWaveLab) return kResultFalse;
        if (!count) break;
        size += count;
    }
    if (size <= word || size == capacity) return kResultFalse;
    size -= word;
    int32 bypass;
    std::memcpy (&bypass, payload.data() + size, word);
    if ((bypass != 0 && bypass != 1) || !restoreSession (std::span (payload).first (size), bypass != 0))
        return kResultFalse;
    UpdateParams (this, bypass);
    OnRestoreState();
    return kResultOk;
}
#elif defined AU_API
OSStatus SoftLotus::SetState (CFPropertyListRef state)
{
    // The pinned AU adapter recalls a factory program before decoding the data
    // and tests the byte offset as a boolean (-1 is an error). Our payload
    // already carries the slot, so restore it once, after validation.
    constexpr auto invalid = kAudioUnitErr_InvalidPropertyValue;
    if (!state || CFGetTypeID (state) != CFDictionaryGetTypeID()) return invalid;
    const auto dict = static_cast<CFDictionaryRef> (state);
    const auto matches = [dict] (CFStringRef key, int expected) {
        const auto n = static_cast<CFNumberRef> (CFDictionaryGetValue (dict, key));
        int32_t value = 0;
        return n && CFGetTypeID (n) == CFNumberGetTypeID()
            && CFNumberGetValue (n, kCFNumberSInt32Type, &value) && value == expected;
    };
    const auto version = CFDictionaryGetValue (dict, CFSTR (kAUPresetVersionKey));
    const auto name = CFDictionaryGetValue (dict, CFSTR (kAUPresetNameKey));
    if (!version || CFGetTypeID (version) != CFNumberGetTypeID()
        || !name || CFGetTypeID (name) != CFStringGetTypeID()
        || !matches (CFSTR (kAUPresetTypeKey), GetAUPluginType())
        || !matches (CFSTR (kAUPresetSubtypeKey), GetUniqueID())
        || !matches (CFSTR (kAUPresetManufacturerKey), GetMfrID())) return invalid;

    const auto data = static_cast<CFDataRef> (CFDictionaryGetValue (dict, CFSTR (kAUPresetDataKey)));
    if (!data || CFGetTypeID (data) != CFDataGetTypeID()) return invalid;
    const auto size = CFDataGetLength (data);
    if (size <= 0 || size > maxSessionBytes) return invalid;
    const int previousSlot = GetCurrentPresetIdx();
    if (!restoreSession ({ CFDataGetBytePtr (data), static_cast<size_t> (size) })) return invalid;
    OnRestoreState();
    if (previousSlot != GetCurrentPresetIdx()) InformHostOfPresetChange();
    return noErr;
}
#endif

void SoftLotus::registerFactoryPresets()
{
    for (int slot = 0; slot < NPresets(); ++slot)
    {
        const auto& preset = factoryBank[slot];
        IByteChunk chunk;
        for (float value : preset.settings) { double v = value; chunk.Put (&v); }
        for (float value : preset.fx) { double v = value; chunk.Put (&v); }
        appendProgram (chunk, slot, factoryTag);
        MakePresetFromChunk (preset.name, chunk);
    }
}

bool SoftLotus::SerializeState (IByteChunk& chunk) const
{
    const auto [slot, user, other, playingB] = sessionSnapshot();
#if defined CLAP_API
    // A block can publish several final automation values during state.save.
    const int start = chunk.Size();
    bool saved = false;
    batch.captureSession ([&] {
        chunk.Resize (start);
        saved = SerializeParams (chunk);
    });
    if (!saved) return false;
#else
    if (!SerializeParams (chunk)) return false;
#endif
    if (!appendProgram (chunk, slot)) return false;
    if (user || other.reference)
    {
        const int32_t mask = (user ? 1 : 0) | (other.reference ? 2 : 0);
        if (!chunk.Put (&userTag) || !chunk.Put (&mask)) return false;
        for (auto* ref : { &user, &other.reference })
            if (*ref && (!chunk.Put (&ref->name) || !chunk.Put (&ref->values))) return false;
    }
    if (other.slot < 0) return true;
    const int32_t side = playingB ? 1 : 0;
    if (!chunk.Put (&comparisonTag) || !chunk.Put (&side) || !chunk.Put (&other.slot)) return false;
    for (const double value : other.values)
        if (!chunk.Put (&value)) return false;
    return true;
}

int SoftLotus::UnserializeState (const IByteChunk& chunk, int startPos)
{
    if (startPos < 0 || startPos >= chunk.Size()) return -1;
    const std::span bytes (chunk.GetData(), chunk.Size());
    return restoreSession (bytes.subspan (startPos)) ? chunk.Size() : -1;
}

bool SoftLotus::restoreSession (std::span<const uint8_t> bytes, [[maybe_unused]] std::optional<bool> bypass)
{
    const auto decoded = SessionDecoder::decode (bytes);
    if (!decoded || NParams() != static_cast<int> (decoded->active.size())) return false;

    // Start a grouped edit only once the entire payload has been validated.
    const auto edit = editParameters();
#if defined CLAP_API
    SupersedePendingValues();
#endif
    // Keep iPlug's UnserializeParams notification order, applying the migrated
    // values directly so a legacy recall needs no temporary byte chunk.
    ENTER_PARAMS_MUTEX
    for (int id = 0; id < NParams(); ++id) GetParam (id)->Set (decoded->active[id]);
    OnParamReset (kPresetRecall);
    LEAVE_PARAMS_MUTEX

    const auto& next = decoded->session;
    {
        std::lock_guard lock (sessionMutex);
        session.slot = next.slot;
        session.user = next.user;
        // A factory recall changes only the active side of a comparison.
        if (!decoded->factoryRecall)
        {
            session.other = next.other;
            session.playingB = next.playingB;
#if IPLUG_EDITOR
            presetUndo = {};
#endif
        }
    }
    selectSlot (next.slot);
#if defined VST3_API
    if (bypass) vstBypass.store (*bypass);
#endif
    return true;
}
