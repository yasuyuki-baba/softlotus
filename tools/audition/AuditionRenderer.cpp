#include "Parameters.h"
#include "dsp/EffectChain.h"

#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace
{
constexpr int rate = 48000;
constexpr int sustainSeconds = 3;
constexpr int minimumTail = 6;
constexpr std::array notes { 50, 57, 64, 69, 55, 62, 66, 69, 47, 54, 62, 66, 52, 59, 64, 66 };
using Stereo = std::array<std::vector<float>, 2>;

int number (const char* argument, int minimum, int maximum)
{
    const std::string_view text (argument);
    int value = 0;
    const auto result = std::from_chars (text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc {} || result.ptr != text.data() + text.size()
        || value < minimum || value > maximum)
        throw std::invalid_argument ("Invalid render parameters");
    return value;
}

// Apple's floating-point from_chars requires a newer OS than our deployment target.
bool parseOverride (std::string_view text, float& value)
{
    if (text.empty() || text.front() == '+') return false;
    std::istringstream stream { std::string (text) };
    stream.imbue (std::locale::classic());
    return (stream >> std::noskipws >> value) && stream.eof() && std::isfinite (value);
}

Stereo arpeggio (int bpm, int tailSeconds)
{
    const int step = rate * 30 / bpm;
    const int frames = step * static_cast<int> (notes.size()) + rate * (sustainSeconds + tailSeconds);
    Stereo audio { std::vector<float> (frames), std::vector<float> (frames) };
    for (size_t index = 0; index < notes.size(); ++index)
    {
        const double frequency = 440.0 * std::exp2 ((notes[index] - 69) / 12.0);
        for (int harmonic = 1; harmonic <= 12; ++harmonic)
        {
            const double amplitude = 0.068 * std::sin (0.65 * harmonic) / std::sqrt (harmonic);
            const double angularFrequency = 2.0 * std::numbers::pi * harmonic * frequency;
            for (int frame = 0; frame < sustainSeconds * rate; ++frame)
            {
                const double time = static_cast<double> (frame) / rate;
                const double attack = std::min (time / 0.002, 1.0);
                const double release = std::min ((sustainSeconds - time) / 0.15, 1.0);
                const double envelope = attack * release * std::exp (-(1.1 + 0.12 * harmonic) * time);
                audio[0][index * step + frame] += static_cast<float> (
                    amplitude * envelope * std::sin (angularFrequency * time));
            }
        }
    }
    audio[1] = audio[0];
    return audio;
}

// FFmpeg decodes the reference excerpt to interleaved stereo s16le.
Stereo referenceInput (const std::filesystem::path& path, int tailSeconds)
{
    std::ifstream input (path, std::ios::binary | std::ios::ate);
    const std::streamoff size = input.tellg();
    if (size <= 0 || size > 20 * rate * 4 || size % 4 != 0)
        throw std::runtime_error ("Expected a 48 kHz stereo s16le reference clip of up to 20 seconds");
    const size_t frames = static_cast<size_t> (size / 4);
    input.seekg (0);
    std::vector<unsigned char> bytes (frames * 4);
    if (!input.read (reinterpret_cast<char*> (bytes.data()), bytes.size()))
        throw std::runtime_error ("Could not read reference clip");

    Stereo audio;
    for (size_t channel = 0; channel < audio.size(); ++channel)
    {
        audio[channel].resize (frames + tailSeconds * rate);
        for (size_t frame = 0; frame < frames; ++frame)
        {
            const size_t offset = frame * 4 + channel * 2;
            int sample = bytes[offset] | (bytes[offset + 1] << 8);
            audio[channel][frame] = (sample >= 32768 ? sample - 65536 : sample) / 32768.0f;
        }
    }
    return audio;
}

void writeWave (const std::filesystem::path& path, const Stereo& audio)
{
    std::ofstream out (path, std::ios::binary);
    out.exceptions (std::ios::failbit | std::ios::badbit);
    const auto littleEndian = [&] (std::uint32_t value, int bytes)
    {
        for (int byte = 0; byte < bytes; ++byte)
            out.put (static_cast<char> ((value >> (byte * 8)) & 255));
    };

    const auto dataSize = static_cast<std::uint32_t> (audio[0].size() * 4);
    out.write ("RIFF", 4);
    littleEndian (36 + dataSize, 4);
    out.write ("WAVEfmt ", 8);
    littleEndian (16, 4);
    littleEndian (1, 2);
    littleEndian (2, 2);
    littleEndian (rate, 4);
    littleEndian (rate * 4, 4);
    littleEndian (4, 2);
    littleEndian (16, 2);
    out.write ("data", 4);
    littleEndian (dataSize, 4);

    for (size_t frame = 0; frame < audio[0].size(); ++frame)
        for (const auto& channel : audio)
        {
            const auto fade = std::min (1.0f, static_cast<float> (channel.size() - frame - 1) / (rate / 5));
            const auto pcm = std::lround (32767.0f * fade * std::clamp (channel[frame], -1.0f, 1.0f));
            littleEndian (static_cast<std::uint32_t> (pcm), 2);
        }
    out.close();
}
}

int main (int argc, char** argv)
{
    try
    {
        if (argc == 2 && std::string_view (argv[1]) == "--metadata")
        {
            std::cout << "{\"parameters\":[";
            for (int index = 0; index < softlotus::parameterCount; ++index)
            {
                const auto& spec = softlotus::parameterSpecs[index];
                if (index != 0) std::cout << ',';
                std::cout << "{\"id\":\"" << spec.id << "\",\"name\":\"" << spec.name
                          << "\",\"min\":" << spec.minimum << ",\"max\":" << spec.maximum
                          << ",\"unit\":\"" << spec.unit << "\"}";
            }
            std::cout << "],\"presets\":[";
            for (size_t index = 0; index < softlotus::factoryPresets.size(); ++index)
            {
                if (index) std::cout << ',';
                const auto& preset = softlotus::factoryPresets[index];
                std::cout << "{\"name\":\"" << preset.name << "\",\"values\":[";
                const auto values = preset.settings;
                for (int parameter = 0; parameter < softlotus::parameterCount; ++parameter)
                {
                    if (parameter != 0) std::cout << ',';
                    std::cout << values[parameter];
                }
                std::cout << "],\"fxValues\":[";
                for (size_t fx = 0; fx < preset.fx.size(); ++fx)
                {
                    if (fx) std::cout << ',';
                    std::cout << preset.fx[fx];
                }
                std::cout << "]}";
            }
            std::cout << "],\"fxParameters\":[";
            for (int index = 0; index < softlotus::effects::fxParameterCount; ++index)
            {
                const auto& spec = softlotus::effects::fxSpecs[index];
                if (index) std::cout << ',';
                std::cout << "{\"id\":\"" << spec.id << "\",\"name\":\"" << spec.name
                          << "\",\"min\":" << spec.minimum << ",\"max\":" << spec.maximum
                          << ",\"default\":" << spec.defaultValue << ",\"step\":" << spec.step
                          << ",\"unit\":\"" << spec.unit << "\",\"group\":\"" << spec.group << "\""
                          << ",\"toggle\":" << (spec.isToggle() ? "true" : "false") << '}';
            }
            std::cout << "]}\n";
            return 0;
        }
        if (argc < 6)
            throw std::invalid_argument ("Usage: softlotus-audition <bpm> <preset index> <reverb mix or preset> <dry.wav> <softlotus.wav> [--no-symphonic] [--reference-pcm file] [--param id value ...]");

        const auto bpm = number (argv[1], 60, 160);
        const auto preset = number (argv[2], 0, static_cast<int> (softlotus::factoryPresets.size()) - 1);
        auto parameters = softlotus::factoryPresets[preset].settings;
        bool bypass = false;
        auto fx = softlotus::factoryPresets[preset].fx;
        if (std::string_view (argv[3]) != "preset")
            fx[softlotus::effects::reverbMix] = static_cast<float> (number (argv[3], 0, 100));
        std::filesystem::path reference;
        for (int argument = 6; argument < argc; ++argument)
        {
            const std::string_view option (argv[argument]);
            if (option == "--no-symphonic")
                bypass = true;
            else if (option == "--reference-pcm" && argument + 1 < argc)
                reference = argv[++argument];
            else if (option == "--fx" && argument + 2 < argc)
            {
                const std::string_view id (argv[++argument]);
                const std::string_view text (argv[++argument]);
                float value = 0;
                const auto& specs = softlotus::effects::fxSpecs;
                const auto spec = std::find_if (specs.begin(), specs.end(),
                    [&] (const auto& item) { return item.id == id; });
                if (spec == specs.end() || !parseOverride (text, value) || value < spec->minimum || value > spec->maximum
                    || (spec->isToggle() && value != std::floor (value)))
                    throw std::invalid_argument ("Invalid FX override");
                fx[static_cast<size_t> (spec - specs.begin())] = value;
            }
            else if (option == "--param" && argument + 2 < argc)
            {
                const std::string_view id (argv[++argument]);
                const std::string_view text (argv[++argument]);
                float value = 0;
                const auto spec = std::find_if (softlotus::parameterSpecs.begin(), softlotus::parameterSpecs.end(),
                    [&] (const auto& item) { return item.id == id; });
                if (spec == softlotus::parameterSpecs.end() || !parseOverride (text, value)
                    || value < spec->minimum || value > spec->maximum)
                    throw std::invalid_argument ("Invalid parameter override");
                parameters[static_cast<size_t> (spec - softlotus::parameterSpecs.begin())] = value;
            }
            else
                throw std::invalid_argument ("Invalid render option");
        }
        const int tailSeconds = std::max (minimumTail, static_cast<int> (std::ceil (parameters[softlotus::decay])));
        auto audio = reference.empty() ? arpeggio (bpm, tailSeconds) : referenceInput (reference, tailSeconds);
        writeWave (argv[4], audio);
        softlotus::EffectChain dsp;
        dsp.reset (rate, parameters, !bypass, fx, bpm);
        const auto frames = static_cast<int> (audio[0].size());
        for (int offset = 0; offset < frames; offset += 256)
        {
            float* channels[] { audio[0].data() + offset, audio[1].data() + offset };
            dsp.process (channels, 2, channels, 2, std::min (256, frames - offset), parameters);
        }
        writeWave (argv[5], audio);
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
