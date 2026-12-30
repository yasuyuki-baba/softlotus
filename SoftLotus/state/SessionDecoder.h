#pragma once

#include "Session.h"
#include <cstring>
#include <optional>
#include <span>

namespace softlotus::state
{
// The tag follows the active parameters. The host's VST3 bypass word is separate.
inline constexpr uint32_t programTag = 0x534c5035; // SLP5, tempo sync
inline constexpr uint32_t fixedTimeTag = 0x534c5034; // SLP4, six programs
inline constexpr uint32_t previousProgramTag = 0x534c5033; // SLP3, nine programs
inline constexpr uint32_t factoryTag = 0x534c4631; // SLF1, internal factory recall
inline constexpr uint32_t userTag = 0x53555031; // SUP1
inline constexpr uint32_t comparisonTag = 0x53414231; // SAB1
// Two sounds, their user references and the program, user and A/B headers.
// Names and values are written separately, without UserPreset padding.
inline constexpr int maxSessionBytes = 4 * sizeof (SoundValues) + 2 * sizeof (UserPreset::name)
                                     + 7 * sizeof (int32_t);

struct DecodedSession
{
    SoundValues active;
    Session session;
    bool factoryRecall = false;
};

class SessionDecoder
{
public:
    static std::optional<DecodedSession> decode (std::span<const uint8_t> bytes)
    {
        std::optional<DecodedSession> result (std::in_place);
        if (!SessionDecoder (bytes).readSession (*result)) result.reset();
        return result;
    }

private:
    explicit SessionDecoder (std::span<const uint8_t> data) : bytes (data) {}
    std::span<const uint8_t> bytes;
    uint32_t format = 0;
    static constexpr size_t fixedTimeCount = 40;
    size_t valueCount = std::tuple_size_v<SoundValues>;

    bool readBytes (void* dest, size_t count)
    {
        if (bytes.size() < count) return false;
        std::memcpy (dest, bytes.data(), count);
        bytes = bytes.subspan (count);
        return true;
    }

    bool read (auto& value) { return readBytes (&value, sizeof (value)); }

    bool readValues (SoundValues& values)
    {
        if (!readBytes (values.data(), valueCount * sizeof (double))) return false;
        // SLP3 and SLP4 use manual delay times on both sides and in references.
        for (size_t i = valueCount; i < values.size(); ++i)
            values[i] = effects::fxSpecs[i - parameterCount].defaultValue;
        return true;
    }

    bool readSlot (int32_t& slot)
    {
        if (!read (slot) || slot < 0) return false;
        if (format == previousProgramTag)
        {
            // Retired programs keep their saved values as edits against Soft Lotus.
            constexpr std::array<int32_t, 9> slots { 0, 1, 2, 3, 0, 4, 0, 0, 5 };
            if (slot >= static_cast<int32_t> (slots.size())) return false;
            slot = slots[slot];
        }
        return slot < static_cast<int32_t> (factoryPresets.size());
    }

    bool readReferences (Session& session)
    {
        int32_t mask;
        if (!read (mask) || mask < 1 || mask > 3) return false;
        const auto readReference = [this] (UserPreset& ref) {
            return read (ref.name) && readValues (ref.values) && ref.valid();
        };
        if ((mask & 1) && !readReference (session.user)) return false;
        if ((mask & 2) && !readReference (session.other.reference)) return false;
        return true;
    }

    bool readComparison (Session& session)
    {
        int32_t side;
        if (!read (side) || (side != 0 && side != 1)) return false;
        session.playingB = side == 1;
        return readSlot (session.other.slot) && readValues (session.other.values)
            && UserPreset::validValues (session.other.values);
    }

    bool readSession (DecodedSession& result)
    {
        // The original 40 doubles are followed by an SLP3/4 tag or by Sync
        // (0 or 1), whose first word cannot match either tag.
        constexpr size_t oldBytes = fixedTimeCount * sizeof (double);
        if (bytes.size() < oldBytes + sizeof (format) || bytes.size() > maxSessionBytes) return false;
        std::memcpy (&format, bytes.data() + oldBytes, sizeof (format));
        if (format == previousProgramTag || format == fixedTimeTag) valueCount = fixedTimeCount;

        if (!readValues (result.active) || !UserPreset::validValues (result.active) || !read (format))
            return false;
        if (valueCount != fixedTimeCount && format != programTag && format != factoryTag) return false;
        if (!readSlot (result.session.slot)) return false;
        result.factoryRecall = format == factoryTag;
        if (bytes.empty()) return true;
        if (result.factoryRecall) return false;

        uint32_t tag;
        if (!read (tag)) return false;
        if (tag == userTag)
        {
            if (!readReferences (result.session)) return false;
            // A reference for the opposite side requires an A/B record.
            if (bytes.empty()) return !result.session.other.reference;
            if (!read (tag)) return false;
        }
        return tag == comparisonTag && readComparison (result.session) && bytes.empty();
    }
};
}
