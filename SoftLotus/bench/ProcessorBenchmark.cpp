#include "ProcessorBenchmark.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace softlotus::bench
{
bool configureParameters (Parameters& parameters, effects::FXParameters& fx,
                          ParameterOverrides overrides, std::string& errorMessage)
{
    std::vector<std::string> missingParameters;

    for (const auto& [id, value] : overrides)
    {
        const auto position = std::find_if (parameterSpecs.begin(), parameterSpecs.end(),
                                            [id] (const auto& spec) { return spec.id == id; });
        if (position != parameterSpecs.end())
            parameters[position - parameterSpecs.begin()] = value;
        else
        {
            const auto& specs = effects::fxSpecs;
            const auto it = std::find_if (specs.begin(), specs.end(), [id] (const auto& spec) {
                return std::string_view (spec.id) == id;
            });
            if (it == specs.end()) missingParameters.emplace_back (id);
            else fx[it - specs.begin()] = value;
        }
    }

    if (missingParameters.empty())
        return true;

    std::ostringstream message;
    message << "missing_parameters:";
    for (size_t i = 0; i < missingParameters.size(); ++i)
    {
        if (i > 0)
            message << ",";
        message << missingParameters[i];
    }
    errorMessage = message.str();
    return false;
}

namespace
{
template<class T>
T parseNumber (const std::string& option, const std::string& token, T minimum, T maximum)
{
    std::istringstream input (token);
    T value;
    if (!(input >> value) || !(input >> std::ws).eof() || !std::isfinite (value)
        || value < minimum || value > maximum)
        throw std::invalid_argument ("Invalid value for " + option + ": " + token);
    return value;
}

template<class T>
std::vector<T> parseList (const std::string& option, const std::string& text, T minimum, T maximum)
{
    std::istringstream input (text);
    std::vector<T> values;
    std::string token;
    while (std::getline (input, token, ','))
        values.push_back (parseNumber (option, token, minimum, maximum));
    if (values.empty() || text.back() == ',')
        throw std::invalid_argument ("Missing value for " + option);
    return values;
}

Options parseOptions (int argc, char* argv[])
{
    Options options;
    auto& limits = options.thresholds;
    for (int i = 1; i < argc; ++i)
    {
        const std::string key (argv[i]);
        if (key == "--behavior-only") { options.behaviorOnly = true; continue; }
        if (key == "--spike-check") { options.spikeCheck = true; continue; }
        if (++i == argc || !*argv[i] || std::string_view (argv[i]).starts_with ("--"))
            throw std::invalid_argument ("Missing value for " + key);
        const std::string value (argv[i]);
        const auto limit = [&] { return parseNumber (key, value, 0., std::numeric_limits<double>::max()); };
        if (key == "--sample-rates") options.sampleRates = parseList (key, value, 8000., 384000.);
        else if (key == "--buffer-sizes") options.bufferSizes = parseList (key, value, 1, std::numeric_limits<int>::max());
        else if (key == "--cpu-avg-48") limits.cpu48k.average = limit();
        else if (key == "--cpu-p99-48" || key == "--cpu-peak-48") limits.cpu48k.p99 = limit();
        else if (key == "--cpu-avg-96") limits.cpu96k.average = limit();
        else if (key == "--cpu-p99-96" || key == "--cpu-peak-96") limits.cpu96k.p99 = limit();
        else if (key == "--latency-ms") limits.latencyMilliseconds = limit();
        else if (key == "--output") options.output = value;
        else if (key == "--render-dir") options.render = value;
        else if (key == "--checklist") options.checklist = value;
        else if (key == "--behavior-report") options.report = value;
        else throw std::invalid_argument ("Unknown option " + key);
    }
    const auto folder = options.output.parent_path();
    if (options.render.empty()) options.render = folder / "audio";
    if (options.checklist.empty()) options.checklist = folder / "listening-checklist.md";
    if (options.report.empty()) options.report = folder / "behavior-report.md";
    return options;
}
}
}

int main (int argc, char* argv[])
{
    using namespace softlotus::bench;
    Options options;
    int benchmarkStatus = 0;
    try
    {
        options = parseOptions (argc, argv);
        if (!options.behaviorOnly)
            benchmarkStatus = runTimingBenchmark (options);
    }
    catch (const std::invalid_argument& error)
    {
        std::cerr << error.what() << "\n";
        return 1;
    }
    if (benchmarkStatus == 1 || (options.spikeCheck && !options.behaviorOnly))
        return benchmarkStatus;

    const int behaviorStatus = runBehaviorBenchmark (options);
    return behaviorStatus == 0 ? benchmarkStatus : behaviorStatus;
}
