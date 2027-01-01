#include "../SoftLotus.h"
#include "SessionXML.h"
#include <cstring>
#if defined CLAP_API
#include "host-proxy.hxx"
#endif

using namespace iplug;
using namespace softlotus::state;

namespace
{
bool writeSession (IByteChunk& chunk, const Session& session, const softlotus::SoundValues& values)
{
    try
    {
        const auto xml = serializeSessionXML (session, values);
        return chunk.PutBytes (xml.data(), static_cast<int> (xml.size())) > 0;
    }
    catch (const std::exception&)
    {
        return false;
    }
}
}

#if defined VST3_API
Steinberg::tresult PLUGIN_API SoftLotus::getState (Steinberg::IBStream* state)
{
    using namespace Steinberg;
    if (!state) return kInvalidArgument;
    IByteChunk payload;
    bool bypass = false;
    const auto [current, active] = captureComparison (&bypass);
    const int32 word = bypass;
    if (!writeSession (payload, current, active.values) || !payload.Put (&word)) return kResultFalse;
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
#elif defined CLAP_API
bool SoftLotus::stateLoad (const clap_istream* stream) noexcept
{
    // Stop at the session limit even when the host supplies no stream size.
    if (!stream || !stream->read) return false;
    std::array<uint8_t, maxSessionBytes + 1> payload;
    size_t size = 0;
    while (size < payload.size())
    {
        const auto remaining = payload.size() - size;
        const auto count = stream->read (stream, payload.data() + size, remaining);
        if (count < 0 || static_cast<uint64_t> (count) > remaining) return false;
        if (!count) break;
        size += static_cast<size_t> (count);
    }
    if (size > maxSessionBytes || !restoreSession (std::span (payload).first (size))) return false;
    OnRestoreState();
    if (_host.canUseParams()) _host.paramsRescan (CLAP_PARAM_RESCAN_VALUES);
    return true;
}
#elif defined AU_API || defined AUv3_API
OSStatus SoftLotus::SetAUCustomPreset (CFStringRef name)
{
    // A negative AU preset number labels the current values without recalling a bank slot.
    if (!name || CFGetTypeID (name) != CFStringGetTypeID()) return kAudioUnitErr_InvalidPropertyValue;
    const auto copy = CFStringCreateCopy (nullptr, name);
    if (!copy) return kAudioUnitErr_InvalidPropertyValue;
    {
        std::lock_guard lock (sessionMutex);
        session.auName.reset (copy, CFRelease);
    }
    InformHostOfPresetChange();
    InformHostOfSessionChange();
    return noErr;
}

AUPreset SoftLotus::GetAUPreset() const
{
    // Keep the underlying factory slot for navigation and session recall. A negative
    // AU preset number identifies a user sound outside the factory bank.
    const auto current = sessionSnapshot();
    if (current.auName) return { -1, CFStringCreateCopy (nullptr, current.auName.get()) };
    const char* name = current.user ? current.user.name.data() : GetPresetName (current.slot);
    return { current.user ? -1 : current.slot, CFStringCreateWithCString (nullptr, name, kCFStringEncodingUTF8) };
}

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
    const auto name = static_cast<CFStringRef> (CFDictionaryGetValue (dict, CFSTR (kAUPresetNameKey)));
    if (!version || CFGetTypeID (version) != CFNumberGetTypeID()
        || !name || CFGetTypeID (name) != CFStringGetTypeID()
        || !matches (CFSTR (kAUPresetTypeKey), GetAUPluginType())
        || !matches (CFSTR (kAUPresetSubtypeKey), GetUniqueID())
        || !matches (CFSTR (kAUPresetManufacturerKey), GetMfrID())) return invalid;

    const auto data = static_cast<CFDataRef> (CFDictionaryGetValue (dict, CFSTR (kAUPresetDataKey)));
    if (!data || CFGetTypeID (data) != CFDataGetTypeID()) return invalid;
    const auto size = CFDataGetLength (data);
    if (size <= 0 || size > maxSessionBytes) return invalid;
    auto decoded = decodeSession ({ CFDataGetBytePtr (data), static_cast<size_t> (size) });
    if (!decoded || NParams() != static_cast<int> (decoded->active.size())) return invalid;
    auto& next = decoded->session;
    // ClassInfo can be renamed by the host. Keep embedded user references
    // authoritative when the enclosing dictionary still describes a factory slot.
    const bool custom = CFDictionaryGetValue (dict, CFSTR ("SoftLotusCustomPreset")) == kCFBooleanTrue;
    const auto original = CFStringCreateWithCString (nullptr, next.user ? next.user.name.data()
                                                        : GetPresetName (next.slot), kCFStringEncodingUTF8);
    if (!original) return invalid;
    const bool renamed = !CFEqual (name, original);
    CFRelease (original);
    if (next.user ? custom && renamed : custom || renamed)
    {
        const auto copy = CFStringCreateCopy (nullptr, name);
        if (!copy) return invalid;
        next.auName.reset (copy, CFRelease);
    }
    const auto previous = sessionSnapshot();
    applyState (decoded->active, next, Recall::project);
    OnRestoreState();
    if (!previous.samePreset (sessionSnapshot())) InformHostOfPresetChange();
    InformHostOfSessionChange();
    return noErr;
}
#endif

void SoftLotus::registerFactoryPresets()
{
    for (int slot = 0; slot < NPresets(); ++slot)
    {
        // iPlug2 passes this private chunk back to UnserializeState on recall.
        // Only the index is needed because the factory bank is already in memory.
        IByteChunk chunk;
        chunk.Put (&slot);
        MakePresetFromChunk (factoryBank[slot].name, chunk);
    }
}

// Take the reference, alternate and active values from one editor update
// and one audio publication, including any pending VST3 program.
std::pair<SoftLotus::Session, SoftLotus::Sound> SoftLotus::captureComparison ([[maybe_unused]] bool* bypass) const
{
    std::pair<Session, Sound> result;
    batch.captureSession ([&] {
        auto& [current, active] = result;
        std::lock_guard lock (sessionMutex);
        current = sessionLocked();
#if defined VST3_API
        if (bypass) *bypass = vstBypass.load();
#endif
        active.slot = current.slot;
        active.reference = current.user;
        for (int id = 0; id < NParams(); ++id) active.values[id] = GetParam (id)->Value();
    });
    return result;
}

bool SoftLotus::SerializeState (IByteChunk& chunk) const
{
    const auto [current, active] = captureComparison();
    return writeSession (chunk, current, active.values);
}

int SoftLotus::UnserializeState (const IByteChunk& chunk, int startPos)
{
    if (startPos < 0 || startPos >= chunk.Size()) return -1;
    // Only iPlug2's own factory chunks are slot selectors. All state from
    // outside the plug-in must pass the XML reader.
    if (startPos == 0 && chunk.Size() == sizeof (int))
    {
        int slot = -1;
        if (chunk.Get (&slot, 0) != chunk.Size() || slot < 0 || slot >= NPresets()
            || &GetPreset (slot)->mChunk != &chunk) return -1;
        softlotus::SoundValues values {};
        for (int id = 0; id < NParams(); ++id) values[id] = factoryBank[slot].value (id);
        Session next;
        next.slot = slot;
        applyState (values, next, Recall::factory);
        return chunk.Size();
    }
    const std::span bytes (chunk.GetData(), chunk.Size());
    return restoreSession (bytes.subspan (startPos)) ? chunk.Size() : -1;
}

bool SoftLotus::restoreSession (std::span<const uint8_t> bytes, std::optional<bool> bypass)
{
    const auto decoded = decodeSession (bytes);
    if (!decoded || NParams() != static_cast<int> (decoded->active.size())) return false;

    applyState (decoded->active, decoded->session, Recall::project, bypass);
    return true;
}

void SoftLotus::applyState (const softlotus::SoundValues& values, const Session& next, Recall source,
                            [[maybe_unused]] std::optional<bool> bypass)
{
    // Start a grouped edit only once the entire payload has been validated.
    const auto edit = editParameters();
#if defined CLAP_API
    SupersedePendingValues();
#endif
    // A concurrent save must capture the values and references together.
    ENTER_PARAMS_MUTEX
    {
        std::lock_guard lock (sessionMutex);
        for (int id = 0; id < NParams(); ++id) GetParam (id)->Set (values[id]);
#if defined VST3_API
        pendingProgram.store (-1);
        if (bypass) vstBypass.store (*bypass);
#endif
        session.slot = next.slot;
        session.user = next.user;
#if defined AU_API || defined AUv3_API
        session.auName = next.auName;
#endif
        // A factory recall changes only the active side of a comparison.
        if (source == Recall::project)
        {
            session.other = next.other;
            session.playingB = next.playingB;
#if IPLUG_EDITOR
            presetUndo = {};
#endif
        }
    }
    OnParamReset (kPresetRecall);
    LEAVE_PARAMS_MUTEX
    selectSlot (next.slot);
}
