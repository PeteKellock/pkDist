#include "../PluginProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 256;
    constexpr int fftOrder = 15;
    constexpr int fftSize = 1 << fftOrder;
    constexpr double twoPi = 6.283185307179586476925286766559;
    constexpr std::array<const char*, 6> activeParameterIDs {
        "activeLinear", "activeExponentialLog", "activePolynomial",
        "activeSinusoid", "activeClipping", "activeFilter"
    };

    struct Candidate
    {
        std::string id;
        std::string name;
        std::string intensity;
        std::string description;
        std::string tryFirst;
        std::string order;
        std::array<bool, 6> active {};
        LinearCurveMode linearMode = LinearCurveMode::twoSegment;
        std::array<double, 7> deviations {};
        double levelIndependence = 0.0;
        std::vector<std::pair<std::string, float>> values;
    };

    struct Signal
    {
        std::string name;
        std::string family;
        std::vector<double> frequencies;
        std::vector<double> amplitudes;
        double peakScale = 1.0;
        bool useSaw = false;
        bool useSquare = false;
        bool envelope = false;
        double inputRmsTarget = 0.0;
        double inputPeakTarget = 0.0;
        int analysisStart = 0;
        int analysisLength = 0;
        int eventStart = 0;
    };

    struct RenderedSignal
    {
        std::vector<float> input;
        std::vector<float> output;
        int latencySamples = 0;
    };

    struct Spectrum
    {
        std::vector<float> magnitude;
        double binHz = 0.0;
        double windowPower = 1.0;
    };

    struct Metrics
    {
        std::string candidateID;
        std::string signalName;
        std::string family;
        double inputRms = 0.0;
        double outputRms = 0.0;
        double inputPeak = 0.0;
        double outputPeak = 0.0;
        double rmsDeltaDb = 0.0;
        double peakDeltaDb = 0.0;
        double inputHighDbfs = std::numeric_limits<double>::quiet_NaN();
        double outputHighDbfs = std::numeric_limits<double>::quiet_NaN();
        double highBandDeltaDb = std::numeric_limits<double>::quiet_NaN();
        double evenOddDb = std::numeric_limits<double>::quiet_NaN();
        double harmonicTotalDb = std::numeric_limits<double>::quiet_NaN();
        std::string dominantHarmonics;
        std::string noteChanges;
        std::string newPeaks;
        std::array<double, 4> envelopeRmsDeltaDb {
            std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN(),
            std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN()
        };
    };

    std::filesystem::path defaultWorkFolder()
    {
        return std::filesystem::path (PKDIST_SOURCE_DIR) / "build" / "preset-sound-design";
    }

    std::filesystem::path defaultPresetFolder()
    {
        return std::filesystem::path (PKDIST_SOURCE_DIR) / "_Presets";
    }

    std::string csvQuote (const std::string& value)
    {
        auto result = std::string ("\"");
        for (const auto character : value)
        {
            if (character == '"')
                result += "\"\"";
            else
                result += character;
        }
        return result + '"';
    }

    std::string dbText (double value)
    {
        if (! std::isfinite (value))
            return "n/a";
        std::ostringstream text;
        text << std::fixed << std::setprecision (1) << value;
        return text.str();
    }

    double amplitudeDb (double amplitude)
    {
        return amplitude > 0.0 ? 20.0 * std::log10 (amplitude)
                               : -std::numeric_limits<double>::infinity();
    }

    double powerDb (double power)
    {
        return power > 0.0 ? 10.0 * std::log10 (power)
                           : -std::numeric_limits<double>::infinity();
    }

    double rmsOf (const std::vector<float>& samples)
    {
        if (samples.empty())
            return 0.0;
        auto energy = 0.0;
        for (const auto sample : samples)
            energy += static_cast<double> (sample) * sample;
        return std::sqrt (energy / static_cast<double> (samples.size()));
    }

    double peakOf (const std::vector<float>& samples)
    {
        auto peak = 0.0;
        for (const auto sample : samples)
            peak = std::max (peak, std::abs (static_cast<double> (sample)));
        return peak;
    }

    void writeTextFile (const std::filesystem::path& path, const std::string& text)
    {
        std::filesystem::create_directories (path.parent_path());
        std::ofstream output (path, std::ios::binary);
        if (! output || ! (output << text))
            throw std::runtime_error ("Could not write " + path.string());
    }

    std::string readTextFile (const std::filesystem::path& path)
    {
        std::ifstream input (path, std::ios::binary);
        if (! input)
            throw std::runtime_error ("Could not read " + path.string());
        return { std::istreambuf_iterator<char> (input), std::istreambuf_iterator<char>() };
    }

    void setNativeParameter (PkDistAudioProcessor& processor, const std::string& id, float value)
    {
        auto* parameter = processor.parameters.getParameter (id);
        if (parameter == nullptr)
            throw std::runtime_error ("Missing APVTS parameter ID: " + id);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    void setBooleanParameter (PkDistAudioProcessor& processor, const std::string& id, bool value)
    {
        setNativeParameter (processor, id, value ? 1.0f : 0.0f);
    }

    std::array<std::string, 40> expectedHostNames()
    {
        return { "Dry/Wet", "Linear - Position", "Linear - Deviation",
                 "Linear - # of Segments", "Linear - Max Deviation", "Linear - Active",
                 "E/L - Single Curve", "E/L - Split Curve", "E/L - Upper Half Reversal",
                 "E/L - Lower Half Reversal", "E/L - Exp/Log", "E/L - Active",
                 "Polynomial - 1st Order", "Polynomial - 2nd Order", "Polynomial - 3rd Order",
                 "Polynomial - 4th Order", "Polynomial - 5th Order", "Polynomial - Active",
                 "Sinusoid - Depth", "Sinusoid - # of Cycles", "Sinusoid - Phase",
                 "Sinusoid - Depth Scaling", "Sinusoid - Freq Scaling", "Sinusoid - Active",
                 "Clipping - Clip Amount", "Clipping - Clip Threshold", "Clipping - Active",
                 "Filter - Cutoff", "Filter - Slope", "Filter - Active", "Oversampling 4x",
                 "Normalize Final TC", "Normalize Multiple TC Stages", "RMS Level Compensation",
                 "Remove DC", "Stage Order", "LI - Compansion Ratio", "LI - Attack",
                 "LI - Release", "Plugin On" };
    }

    void verifyHostParameterOrder (PkDistAudioProcessor& processor)
    {
        const auto names = expectedHostNames();
        const auto& hosted = processor.getParameters();
        if (hosted.size() != static_cast<int> (names.size()))
            throw std::runtime_error ("Harness expected 40 registered host parameters, found "
                                      + std::to_string (hosted.size()));
        for (int index = 0; index < hosted.size(); ++index)
        {
            const auto actual = hosted[index]->getName (128).toStdString();
            if (actual != names[static_cast<size_t> (index)])
                throw std::runtime_error ("Host parameter order mismatch at index "
                    + std::to_string (index) + ": " + actual);
        }
    }

    std::vector<Candidate> makeCandidates()
    {
        const auto stages = [] (std::string_view letters)
        {
            std::array<bool, 6> enabled {};
            for (const auto letter : letters)
            {
                const auto index = letter == 'L' ? 0 : letter == 'E' ? 1 : letter == 'P' ? 2
                                 : letter == 'S' ? 3 : letter == 'C' ? 4 : letter == 'F' ? 5 : -1;
                if (index < 0)
                    throw std::runtime_error ("Unknown stage letter in candidate");
                enabled[static_cast<size_t> (index)] = true;
            }
            return enabled;
        };
        const auto make = [&] (std::string id, std::string name, std::string intensity,
                               std::string description, std::string tryFirst,
                               std::string active, std::string order,
                               std::vector<std::pair<std::string, float>> values,
                               double independence = 0.0,
                               LinearCurveMode mode = LinearCurveMode::twoSegment,
                               std::array<double, 7> deviations = {})
        {
            Candidate candidate;
            candidate.id = std::move (id);
            candidate.name = std::move (name);
            candidate.intensity = std::move (intensity);
            candidate.description = std::move (description);
            candidate.tryFirst = std::move (tryFirst);
            candidate.active = stages (active);
            candidate.order = std::move (order);
            candidate.values = std::move (values);
            candidate.levelIndependence = independence;
            candidate.linearMode = mode;
            candidate.deviations = deviations;
            return candidate;
        };

        return {
            make ("gentle_even_edge", "Soft Brass", "Gentle",
                  "A lightly asymmetric polynomial tilt adds a little body and even-harmonic color without turning a clean source into a fuzz tone.",
                  "A 440 Hz sine at 0.12 peak, then a dry vocal or picked guitar.", "P", "LEPSCF",
                  { { "a1", 0.94f }, { "a2", 0.075f }, { "a3", 0.10f }, { "a4", 0.0f }, { "a5", 0.025f } }),
            make ("gentle_silk_ripple", "Silk Ripple", "Gentle",
                  "A low-depth two-cycle sinusoid leaves a soft, repeatable ripple across the curve and a restrained halo around sustained notes.",
                  "A 440 Hz sine at 0.12 peak, then a sustained electric piano chord.", "S", "LEPSCF",
                  { { "depth", 0.13f }, { "frequency", 2.0f }, { "phase", 0.0f },
                    { "sinusoidDepthScaling", 0.25f }, { "sinusoidFreqScaling", 0.30f } }),
            make ("gentle_soft_clip", "Soft Rim", "Gentle",
                  "A small clipping blend only rounds the upper peaks, so quiet material stays close to its input shape.",
                  "A 120 Hz sine at 0.50 peak, followed by a bass note.", "C", "LEPSCF",
                  { { "clipAmount", 0.16f }, { "threshold", 0.34f } }),
            make ("moderate_tidal_glass", "Tidal Glass", "Moderate",
                  "A fifth-order polynomial and a depth-scaled sinusoid form a moving, glassy edge while retaining the fundamental notes.",
                  "The 240/360 Hz sine fifth at matched 0.20 RMS.", "PS", "LEPSCF",
                  { { "a1", 0.72f }, { "a2", 0.10f }, { "a3", 0.27f }, { "a4", -0.04f },
                    { "a5", 0.14f }, { "depth", 0.20f }, { "frequency", 2.6f },
                    { "phase", 0.0f }, { "sinusoidDepthScaling", 0.35f },
                    { "sinusoidFreqScaling", -0.25f } }, 0.18),
            make ("moderate_amber_bend", "Amber Bend", "Moderate",
                  "An exponential/log bend followed by clipping thickens the waveform and produces a firmer, slightly asymmetric midrange.",
                  "A 440 Hz sine at 0.50 peak, then the major triad.", "EC", "LEPSCF",
                  { { "singleCurve", 4.5f }, { "expLogMix", 0.42f },
                    { "clipAmount", 0.45f }, { "threshold", 0.42f } }),
            make ("moderate_random_tide", "Random Tide", "Moderate",
                  "A fixed five-segment Linear contour feeds a restrained sinusoid; the saved deviation array makes the irregular shape repeatable.",
                  "The 240/360 Hz sine fifth at matched 0.20 RMS, then a plucked string.", "LS", "LEPSCF",
                  { { "linearPosition", 0.50f }, { "linearDeviation", 0.0f },
                    { "linearSegments", 5.0f }, { "linearMaxDeviation", 0.27f },
                    { "depth", 0.13f }, { "frequency", 2.2f }, { "phase", 0.0f },
                    { "sinusoidDepthScaling", -0.30f }, { "sinusoidFreqScaling", 0.35f } },
                  0.28, LinearCurveMode::random,
                  { 0.42, -0.76, 0.25, -0.48, 0.62, -0.31, 0.18 }),
            make ("extreme_neon_fold", "Neon Fold", "Extreme",
                  "A deep, high-cycle sinusoid reshapes each input level into a dense, shifting harmonic pattern with deliberately obvious motion.",
                  "A sustained 440 Hz sine at 0.50 peak, then a square wave.", "S", "LEPSCF",
                  { { "depth", 0.88f }, { "frequency", 8.0f }, { "phase", 0.0f },
                    { "sinusoidDepthScaling", 0.72f }, { "sinusoidFreqScaling", -0.68f } }),
            make ("extreme_crushed_ember", "Crushed Ember", "Extreme",
                  "Large polynomial terms drive a hard clipping blend, giving simple notes a dense and forceful, nearly gated edge.",
                  "A 120 Hz sine at 0.50 peak, then a saw wave.", "PC", "LEPSCF",
                  { { "a1", 0.38f }, { "a2", 0.25f }, { "a3", 0.65f }, { "a4", -0.20f },
                    { "a5", 0.42f }, { "clipAmount", 0.88f }, { "threshold", 0.76f } }),
            make ("extreme_broken_lattice", "Broken Lattice Full", "Extreme refinement",
                  "A fixed irregular Linear contour, strong clipping, and a steep low-pass stage at full wet combine into a jagged, band-limited machine tone.",
                  "The 240/360 Hz fifth at matched 0.20 RMS, then a saw wave.", "LCF", "LEPSCF",
                  { { "linearSegments", 6.0f }, { "linearMaxDeviation", 0.72f },
                    { "clipAmount", 0.90f }, { "threshold", 0.70f },
                    { "filterCutoffHz", 5200.0f }, { "filterSlope", 24.0f } },
                  0.12, LinearCurveMode::random,
                  { -0.92, 0.83, -0.71, 0.96, -0.62, 0.77, -0.38 }),
            make ("extreme_lattice_midmix", "Broken Lattice", "Extreme",
                  "The irregular Linear/clipping/filter curve is blended at 0.55 Dry/Wet to retain strong intermodulation while reducing the full-wet level jump.",
                  "The 240/360 Hz fifth at matched 0.20 RMS.", "LCF", "LEPSCF",
                  { { "amount", 0.55f }, { "linearSegments", 6.0f },
                    { "linearMaxDeviation", 0.72f }, { "clipAmount", 0.90f },
                    { "threshold", 0.70f }, { "filterCutoffHz", 5200.0f },
                    { "filterSlope", 24.0f } }, 0.12, LinearCurveMode::random,
                  { -0.92, 0.83, -0.71, 0.96, -0.62, 0.77, -0.38 })
        };
    }

    void applyCommonSettings (PkDistAudioProcessor& processor, const Candidate& candidate)
    {
        setNativeParameter (processor, "amount", 1.0f);
        setBooleanParameter (processor, "oversampling4x", true);
        setBooleanParameter (processor, "normalizeTC", true);
        setBooleanParameter (processor, "normalizeEveryStage", true);
        setBooleanParameter (processor, "rmsNormalize", false);
        setBooleanParameter (processor, "removeDc", true);
        setNativeParameter (processor, "levelIndependence",
                            static_cast<float> (candidate.levelIndependence));
        setNativeParameter (processor, "compansionAttackMs", 5.0f);
        setNativeParameter (processor, "compansionReleaseMs", 150.0f);
        setBooleanParameter (processor, "pluginOn", true);

        for (const auto* id : activeParameterIDs)
            setBooleanParameter (processor, id, false);
        for (size_t index = 0; index < candidate.active.size(); ++index)
            if (candidate.active[index])
                setBooleanParameter (processor, activeParameterIDs[index], true);

        for (const auto& [id, value] : candidate.values)
            setNativeParameter (processor, id, value);

        auto order = defaultTransferCurveStageOrder;
        if (! parseTransferCurveStageOrder (candidate.order, order))
            throw std::runtime_error ("Candidate stage order is invalid: " + candidate.order);
        if (! processor.setTransferCurveStageOrder (order))
            throw std::runtime_error ("Could not set candidate Stage Order: " + candidate.order);

        processor.setLinearCurveMode (candidate.linearMode);
        processor.setLinearRandomFractions (candidate.deviations);
    }

    std::map<std::string, std::string> parameterValuesFromPreset (const juce::String& text)
    {
        auto xml = juce::XmlDocument::parse (text);
        if (xml == nullptr)
            throw std::runtime_error ("The harness could not parse its exported preset XML");
        const auto* parameters = xml->getChildByName ("parameters");
        if (parameters == nullptr)
            throw std::runtime_error ("The exported preset has no parameters section");
        std::map<std::string, std::string> result;
        for (auto* child : parameters->getChildIterator())
            result[child->getStringAttribute ("id").toStdString()]
                = child->getStringAttribute ("value").toStdString();
        return result;
    }

    void verifyPresetRoundTrip (const Candidate& candidate,
                                PkDistAudioProcessor& builder,
                                const std::filesystem::path& presetPath,
                                PkDistAudioProcessor& restored)
    {
        const auto exportedText = builder.createPresetXmlText();
        writeTextFile (presetPath, exportedText.toStdString());

        const auto savedText = juce::String::fromUTF8 (readTextFile (presetPath).c_str());
        const auto serializedText = savedText.toStdString();
        const auto declarationCount = [&]
        {
            size_t count = 0;
            size_t position = 0;
            while ((position = serializedText.find ("<?xml", position)) != std::string::npos)
            {
                ++count;
                position += 5;
            }
            return count;
        }();
        if (declarationCount != 1)
            throw std::runtime_error (candidate.name + " preset must contain one XML declaration");
        juce::String error;
        if (! restored.loadPresetXmlText (savedText, error))
            throw std::runtime_error (candidate.name + " failed preset-reader validation: "
                                      + error.toStdString());

        const auto exportedValues = parameterValuesFromPreset (exportedText);
        const auto restoredValues = parameterValuesFromPreset (restored.createPresetXmlText());
        if (exportedValues.size() != restoredValues.size())
            throw std::runtime_error (candidate.name + " changed the registered parameter count on restore");
        for (const auto& [name, value] : exportedValues)
        {
            const auto restoredValue = restoredValues.find (name);
            const auto savedNumber = std::stod (value);
            const auto actualNumber = restoredValue == restoredValues.end()
                ? std::numeric_limits<double>::quiet_NaN() : std::stod (restoredValue->second);
            const auto tolerance = 1.0e-6 * std::max (1.0, std::abs (savedNumber));
            if (restoredValue == restoredValues.end() || ! std::isfinite (actualNumber)
                || std::abs (actualNumber - savedNumber) > tolerance)
                throw std::runtime_error (candidate.name + " parameter changed during preset restore: "
                    + name + " saved=" + value + " restored="
                    + (restoredValue == restoredValues.end() ? "<missing>" : restoredValue->second));
        }

        const auto actual = restored.getTransferCurveParameters();
        auto expectedOrder = defaultTransferCurveStageOrder;
        parseTransferCurveStageOrder (candidate.order, expectedOrder);
        if (actual.stageOrder != expectedOrder
            || actual.linearMode != candidate.linearMode
            || actual.linearRandomFractions != candidate.deviations)
            throw std::runtime_error (candidate.name
                + " did not restore its exact Stage Order, Linear mode, or deviation array");

        auto xml = juce::XmlDocument::parse (savedText);
        const auto* parameterList = xml != nullptr ? xml->getChildByName ("parameters") : nullptr;
        auto orderIndex = -1;
        if (parameterList != nullptr)
            for (auto* parameter : parameterList->getChildIterator())
                if (parameter->getStringAttribute ("id") == "Stage Order")
                    orderIndex = parameter->getIntAttribute ("value", -1);
        if (orderIndex != rankTransferCurveStageOrder (expectedOrder))
            throw std::runtime_error (candidate.name + " exported an incorrect Stage Order index");
    }

    std::vector<Signal> makeSignalBank()
    {
        std::vector<Signal> signals;
        const auto addSine = [&] (double frequency, double peak)
        {
            Signal signal;
            signal.name = "Sine " + std::to_string (static_cast<int> (frequency)) + " Hz, "
                        + (peak < 0.2 ? "0.12" : "0.50") + " peak";
            signal.family = "single-sine";
            signal.frequencies = { frequency };
            signal.amplitudes = { peak };
            signal.inputPeakTarget = peak;
            signal.analysisStart = static_cast<int> (sampleRate);
            signal.analysisLength = static_cast<int> (sampleRate);
            signals.push_back (std::move (signal));
        };
        addSine (120.0, 0.12);
        addSine (120.0, 0.50);
        addSine (440.0, 0.12);
        addSine (440.0, 0.50);

        const auto addChord = [&] (std::string name, std::string family,
                                   std::vector<double> notes, double rms)
        {
            Signal signal;
            signal.name = std::move (name);
            signal.family = std::move (family);
            signal.frequencies = std::move (notes);
            const auto amplitude = rms * std::sqrt (2.0 / signal.frequencies.size());
            signal.amplitudes.assign (signal.frequencies.size(), amplitude);
            signal.inputRmsTarget = rms;
            signal.analysisStart = static_cast<int> (sampleRate);
            signal.analysisLength = static_cast<int> (sampleRate);
            signals.push_back (std::move (signal));
        };
        addChord ("Fourth 240+320 Hz, 0.20 RMS", "interval", { 240.0, 320.0 }, 0.20);
        addChord ("Fifth 240+360 Hz, 0.20 RMS", "interval", { 240.0, 360.0 }, 0.20);
        addChord ("Major triad 240+300+360 Hz, 0.20 RMS", "triad", { 240.0, 300.0, 360.0 }, 0.20);
        addChord ("Minor triad 240+288+360 Hz, 0.20 RMS", "triad", { 240.0, 288.0, 360.0 }, 0.20);

        const auto addBandLimited = [&] (std::string name, bool square)
        {
            Signal signal;
            signal.name = std::move (name);
            signal.family = "band-limited waveform";
            signal.frequencies = { 120.0 };
            signal.peakScale = 0.35;
            signal.useSaw = ! square;
            signal.useSquare = square;
            signal.inputPeakTarget = signal.peakScale;
            signal.analysisStart = static_cast<int> (sampleRate);
            signal.analysisLength = static_cast<int> (sampleRate);

            // Normalize the Fourier series to the documented peak using one exact period.
            auto peak = 0.0;
            for (int n = 0; n < static_cast<int> (sampleRate / 120.0); ++n)
            {
                auto value = 0.0;
                for (int harmonic = 1; harmonic * 120 < sampleRate * 0.45; ++harmonic)
                {
                    if (square && harmonic % 2 == 0)
                        continue;
                    const auto coefficient = square ? 1.0 / harmonic
                        : (harmonic % 2 == 0 ? -1.0 : 1.0) / harmonic;
                    value += coefficient * std::sin (twoPi * harmonic * 120.0 * n / sampleRate);
                }
                peak = std::max (peak, std::abs (value));
            }
            signal.peakScale /= std::max (peak, 1.0e-12);
            signals.push_back (std::move (signal));
        };
        addBandLimited ("Band-limited saw 120 Hz, 0.35 peak", false);
        addBandLimited ("Band-limited square 120 Hz, 0.35 peak", true);

        const auto addEnvelope = [&] (std::string name, std::string family,
                                      std::vector<double> frequencies,
                                      std::vector<double> amplitudes,
                                      bool saw)
        {
            Signal signal;
            signal.name = std::move (name);
            signal.family = std::move (family);
            signal.frequencies = std::move (frequencies);
            signal.amplitudes = std::move (amplitudes);
            signal.useSaw = saw;
            signal.peakScale = saw ? 0.30 : 1.0;
            signal.envelope = true;
            signal.eventStart = static_cast<int> (sampleRate);
            signal.analysisStart = signal.eventStart;
            signal.analysisLength = static_cast<int> (1.45 * sampleRate);
            signals.push_back (std::move (signal));
        };
        addEnvelope ("ADSR sine 440 Hz", "envelope", { 440.0 }, { 0.42 }, false);
        addEnvelope ("ADSR fifth 240+360 Hz", "envelope", { 240.0, 360.0 },
                     { 0.16, 0.16 }, false);
        addEnvelope ("ADSR band-limited saw 120 Hz", "envelope", { 120.0 }, {}, true);
        return signals;
    }

    double periodicSample (const Signal& signal, int64_t frame)
    {
        auto value = 0.0;
        if (signal.useSaw || signal.useSquare)
        {
            for (int harmonic = 1; harmonic * 120 < sampleRate * 0.45; ++harmonic)
            {
                if (signal.useSquare && harmonic % 2 == 0)
                    continue;
                const auto coefficient = signal.useSquare ? 1.0 / harmonic
                    : (harmonic % 2 == 0 ? -1.0 : 1.0) / harmonic;
                value += coefficient * std::sin (twoPi * harmonic * 120.0 * frame / sampleRate);
            }
            return value * signal.peakScale;
        }
        for (size_t index = 0; index < signal.frequencies.size(); ++index)
            value += signal.amplitudes[index]
                   * std::sin (twoPi * signal.frequencies[index] * frame / sampleRate);
        return value;
    }

    double adsrEnvelope (double seconds)
    {
        constexpr auto attack = 0.10;
        constexpr auto decay = 0.15;
        constexpr auto sustain = 0.55;
        constexpr auto releaseStart = 1.00;
        constexpr auto release = 0.30;
        if (seconds < 0.0 || seconds >= releaseStart + release)
            return 0.0;
        if (seconds < attack)
            return seconds / attack;
        if (seconds < attack + decay)
            return 1.0 + (sustain - 1.0) * (seconds - attack) / decay;
        if (seconds < releaseStart)
            return sustain;
        return sustain * (1.0 - (seconds - releaseStart) / release);
    }

    RenderedSignal render (PkDistAudioProcessor& restored, const Signal& signal)
    {
        const auto curve = restored.getTransferCurveParameters();
        auto prepared = prepareTransferCurve (curve, 1);
        PkDistDspTargets targets;
        targets.curve = curve;
        targets.preparedCurve = prepared;
        targets.compansion.levelIndependence = restored.parameters.getRawParameterValue (
            "levelIndependence")->load();
        targets.compansion.attackMilliseconds = restored.parameters.getRawParameterValue (
            "compansionAttackMs")->load();
        targets.compansion.releaseMilliseconds = restored.parameters.getRawParameterValue (
            "compansionReleaseMs")->load();
        targets.amount = restored.parameters.getRawParameterValue ("amount")->load();
        targets.normalizationGain = 1.0f; // RMS Level Compensation is deliberately disabled.
        targets.dcMix = restored.parameters.getRawParameterValue ("removeDc")->load();
        targets.oversamplingEnabled = restored.parameters.getRawParameterValue (
            "oversampling4x")->load() >= 0.5f;

        PkDistDspKernel kernel;
        kernel.prepare (sampleRate, blockSize, 1, targets);
        const auto latency = kernel.getLatencySamples();
        const auto frames = signal.analysisStart + signal.analysisLength + latency + blockSize;
        std::vector<float> input (static_cast<size_t> (frames), 0.0f);
        std::vector<float> output (static_cast<size_t> (frames), 0.0f);
        for (int frame = 0; frame < frames; ++frame)
        {
            auto value = periodicSample (signal, frame);
            if (signal.envelope)
            {
                const auto relativeSeconds = (frame - signal.eventStart) / sampleRate;
                value *= adsrEnvelope (relativeSeconds);
            }
            input[static_cast<size_t> (frame)] = static_cast<float> (value);
        }

        for (int start = 0; start < frames; start += blockSize)
        {
            const auto count = std::min (blockSize, frames - start);
            juce::AudioBuffer<float> block (1, count);
            std::copy_n (input.begin() + start, count, block.getWritePointer (0));
            kernel.process (block, 1, targets);
            std::copy_n (block.getReadPointer (0), count, output.begin() + start);
        }

        RenderedSignal result;
        result.latencySamples = latency;
        result.input.assign (input.begin() + signal.analysisStart,
                             input.begin() + signal.analysisStart + signal.analysisLength);
        // The kernel reports fixed latency; shift its output back by that amount
        // so spectral measurements compare the same input-time interval.
        result.output.assign (output.begin() + signal.analysisStart + latency,
                              output.begin() + signal.analysisStart + latency + signal.analysisLength);
        return result;
    }

    Spectrum spectrumOf (const std::vector<float>& samples)
    {
        juce::dsp::FFT fft (fftOrder);
        juce::dsp::WindowingFunction<float> window (fftSize,
            juce::dsp::WindowingFunction<float>::hann, false);
        std::vector<float> data (static_cast<size_t> (fftSize) * 2, 0.0f);
        auto windowPower = 0.0;
        const auto available = std::min (fftSize, static_cast<int> (samples.size()));
        for (int index = 0; index < available; ++index)
        {
            const auto weight = 0.5 - 0.5 * std::cos (twoPi * index / (fftSize - 1));
            data[static_cast<size_t> (index)] = samples[static_cast<size_t> (index)]
                                              * static_cast<float> (weight);
            windowPower += weight * weight;
        }
        fft.performFrequencyOnlyForwardTransform (data.data());
        Spectrum result;
        result.magnitude.assign (data.begin(), data.begin() + fftSize / 2 + 1);
        result.binHz = sampleRate / fftSize;
        result.windowPower = std::max (windowPower, 1.0);
        return result;
    }

    double bandPower (const Spectrum& spectrum, double lowHz, double highHz)
    {
        const auto first = std::max (1, static_cast<int> (std::ceil (lowHz / spectrum.binHz)));
        const auto last = std::min (static_cast<int> (spectrum.magnitude.size()) - 1,
                                    static_cast<int> (std::floor (highHz / spectrum.binHz)));
        auto power = 0.0;
        for (auto bin = first; bin <= last; ++bin)
        {
            const auto magnitude = spectrum.magnitude[static_cast<size_t> (bin)];
            power += static_cast<double> (magnitude) * magnitude;
        }
        // The same FFT/window normalization is used for every input/output pair.
        return power / (fftSize * spectrum.windowPower);
    }

    double componentPower (const Spectrum& spectrum, double frequency)
    {
        const auto center = static_cast<int> (std::llround (frequency / spectrum.binHz));
        auto power = 0.0;
        for (auto bin = std::max (0, center - 1);
             bin <= std::min (static_cast<int> (spectrum.magnitude.size()) - 1, center + 1); ++bin)
        {
            const auto magnitude = spectrum.magnitude[static_cast<size_t> (bin)];
            power += static_cast<double> (magnitude) * magnitude;
        }
        return power / (fftSize * spectrum.windowPower);
    }

    std::string strongestHarmonics (const Spectrum& spectrum, double fundamental)
    {
        const auto basePower = componentPower (spectrum, fundamental);
        std::vector<std::pair<double, int>> harmonics;
        for (int harmonic = 2; harmonic * fundamental < 20000.0; ++harmonic)
            harmonics.emplace_back (powerDb (componentPower (spectrum, harmonic * fundamental)
                                              / std::max (basePower, 1.0e-30)), harmonic);
        std::sort (harmonics.begin(), harmonics.end(), std::greater<>());
        std::ostringstream result;
        const auto count = std::min<size_t> (5, harmonics.size());
        for (size_t i = 0; i < count; ++i)
        {
            if (i != 0)
                result << "; ";
            result << harmonics[i].second << "x " << std::fixed << std::setprecision (1)
                   << harmonics[i].first << " dBc";
        }
        return result.str();
    }

    std::pair<double, double> evenOddEnergy (const Spectrum& spectrum, double fundamental)
    {
        auto even = 0.0;
        auto odd = 0.0;
        for (int harmonic = 2; harmonic * fundamental < 20000.0; ++harmonic)
        {
            const auto power = componentPower (spectrum, harmonic * fundamental);
            (harmonic % 2 == 0 ? even : odd) += power;
        }
        return { even, odd };
    }

    std::pair<std::string, std::string> chordSpectralNotes (const Spectrum& input,
                                                            const Spectrum& output,
                                                            const Signal& signal)
    {
        std::ostringstream noteChanges;
        auto firstNote = 0.0;
        for (size_t index = 0; index < signal.frequencies.size(); ++index)
        {
            const auto frequency = signal.frequencies[index];
            const auto change = powerDb (componentPower (output, frequency)
                / std::max (componentPower (input, frequency), 1.0e-30));
            if (index != 0)
                noteChanges << "; ";
            noteChanges << static_cast<int> (frequency) << " Hz " << std::fixed
                        << std::setprecision (1) << change << " dB";
            if (index == 0)
                firstNote = componentPower (output, frequency);
        }

        std::vector<std::pair<double, double>> newPeaks;
        for (size_t bin = 2; bin + 2 < output.magnitude.size(); ++bin)
        {
            const auto magnitude = output.magnitude[bin];
            if (magnitude <= output.magnitude[bin - 1] || magnitude <= output.magnitude[bin + 1]
                || magnitude < 1.0e-3f * *std::max_element (output.magnitude.begin(), output.magnitude.end()))
                continue;
            const auto frequency = bin * output.binHz;
            if (frequency < 40.0 || frequency > 18000.0)
                continue;
            auto belongsToHarmonicSeries = false;
            for (const auto note : signal.frequencies)
            {
                const auto harmonic = std::max (1.0, std::round (frequency / note));
                if (std::abs (frequency - harmonic * note) <= 3.0 * output.binHz)
                {
                    belongsToHarmonicSeries = true;
                    break;
                }
            }
            if (! belongsToHarmonicSeries)
                newPeaks.emplace_back (amplitudeDb (magnitude / std::max (
                    output.magnitude[static_cast<size_t> (std::llround (signal.frequencies.front()
                                                                        / output.binHz))], 1.0e-20f)),
                    frequency);
        }
        std::sort (newPeaks.begin(), newPeaks.end(), std::greater<>());
        std::ostringstream peakText;
        const auto count = std::min<size_t> (4, newPeaks.size());
        if (count == 0)
            peakText << "none above -60 dBc";
        for (size_t index = 0; index < count; ++index)
        {
            if (index != 0)
                peakText << "; ";
            peakText << std::fixed << std::setprecision (1) << newPeaks[index].second
                     << " Hz " << newPeaks[index].first << " dBc";
        }
        juce::ignoreUnused (firstNote);
        return { noteChanges.str(), peakText.str() };
    }

    std::array<double, 4> envelopeWindowChanges (const RenderedSignal& rendered,
                                                  const Signal& signal)
    {
        std::array<std::pair<double, double>, 4> windows {
            std::pair { 0.00, 0.10 }, std::pair { 0.10, 0.25 },
            std::pair { 0.35, 0.95 }, std::pair { 1.00, 1.30 }
        };
        std::array<double, 4> result {};
        for (size_t window = 0; window < windows.size(); ++window)
        {
            const auto first = signal.eventStart + static_cast<int> (windows[window].first * sampleRate);
            const auto last = signal.eventStart + static_cast<int> (windows[window].second * sampleRate);
            const std::vector<float> input (rendered.input.begin() + first - signal.analysisStart,
                                            rendered.input.begin() + last - signal.analysisStart);
            const std::vector<float> output (rendered.output.begin() + first - signal.analysisStart,
                                             rendered.output.begin() + last - signal.analysisStart);
            result[window] = amplitudeDb (rmsOf (output) / std::max (rmsOf (input), 1.0e-30));
        }
        return result;
    }

    Metrics analyze (const Candidate& candidate, const Signal& signal,
                     const RenderedSignal& rendered)
    {
        Metrics result;
        result.candidateID = candidate.id;
        result.signalName = signal.name;
        result.family = signal.family;
        result.inputRms = rmsOf (rendered.input);
        result.outputRms = rmsOf (rendered.output);
        result.inputPeak = peakOf (rendered.input);
        result.outputPeak = peakOf (rendered.output);
        result.rmsDeltaDb = amplitudeDb (result.outputRms / std::max (result.inputRms, 1.0e-30));
        result.peakDeltaDb = amplitudeDb (result.outputPeak / std::max (result.inputPeak, 1.0e-30));

        const auto inputSpectrum = spectrumOf (rendered.input);
        const auto outputSpectrum = spectrumOf (rendered.output);
        const auto inputUpperPower = bandPower (inputSpectrum, 8000.0, 20000.0);
        const auto outputUpperPower = bandPower (outputSpectrum, 8000.0, 20000.0);
        result.inputHighDbfs = powerDb (inputUpperPower);
        result.outputHighDbfs = powerDb (outputUpperPower);
        // Do not turn a window-leakage floor into a misleading huge dB increase
        // for a pure sine with effectively no input energy in this band.
        if (result.inputHighDbfs > -100.0)
            result.highBandDeltaDb = result.outputHighDbfs - result.inputHighDbfs;

        if (signal.family == "single-sine")
        {
            const auto fundamental = signal.frequencies.front();
            const auto [even, odd] = evenOddEnergy (outputSpectrum, fundamental);
            const auto harmonicEnergy = even + odd;
            result.harmonicTotalDb = powerDb (harmonicEnergy
                / std::max (componentPower (outputSpectrum, fundamental), 1.0e-30));
            result.evenOddDb = powerDb (even / std::max (odd, 1.0e-30));
            result.dominantHarmonics = strongestHarmonics (outputSpectrum, fundamental);
            if (result.harmonicTotalDb < -60.0)
            {
                result.evenOddDb = std::numeric_limits<double>::quiet_NaN();
                result.dominantHarmonics = "harmonics below -60 dBc; ratio not meaningful";
            }
        }
        if (signal.family == "interval" || signal.family == "triad")
        {
            const auto [notes, peaks] = chordSpectralNotes (inputSpectrum, outputSpectrum, signal);
            result.noteChanges = notes;
            result.newPeaks = peaks;
        }
        if (signal.envelope)
            result.envelopeRmsDeltaDb = envelopeWindowChanges (rendered, signal);
        return result;
    }

    void appendCsvRow (std::ostream& output, const Metrics& metrics)
    {
        output << csvQuote (metrics.candidateID) << ',' << csvQuote (metrics.signalName) << ','
               << csvQuote (metrics.family) << ',' << std::setprecision (9)
               << metrics.inputRms << ',' << metrics.outputRms << ',' << metrics.inputPeak << ','
               << metrics.outputPeak << ',' << dbText (metrics.rmsDeltaDb) << ','
               << dbText (metrics.peakDeltaDb) << ',' << dbText (metrics.inputHighDbfs) << ','
               << dbText (metrics.outputHighDbfs) << ',' << dbText (metrics.highBandDeltaDb) << ','
               << dbText (metrics.harmonicTotalDb) << ',' << dbText (metrics.evenOddDb) << ','
               << csvQuote (metrics.dominantHarmonics) << ',' << csvQuote (metrics.noteChanges) << ','
               << csvQuote (metrics.newPeaks) << ',';
        for (size_t i = 0; i < metrics.envelopeRmsDeltaDb.size(); ++i)
        {
            if (i != 0)
                output << ',';
            output << dbText (metrics.envelopeRmsDeltaDb[i]);
        }
        output << '\n';
    }

    void writeFloatStereoWave (const std::filesystem::path& path,
                               const std::vector<float>& mono, double gain = 1.0)
    {
        std::filesystem::create_directories (path.parent_path());
        std::ofstream output (path, std::ios::binary);
        if (! output)
            throw std::runtime_error ("Could not create WAV: " + path.string());
        const auto frameCount = static_cast<uint32_t> (mono.size());
        const auto byteCount = frameCount * 2u * static_cast<uint32_t> (sizeof (float));
        const auto writeU16 = [&] (uint16_t value)
        {
            output.put (static_cast<char> (value & 0xff));
            output.put (static_cast<char> ((value >> 8) & 0xff));
        };
        const auto writeU32 = [&] (uint32_t value)
        {
            for (int byte = 0; byte < 4; ++byte)
                output.put (static_cast<char> ((value >> (8 * byte)) & 0xff));
        };
        const auto writeFourCC = [&] (const char* text) { output.write (text, 4); };

        writeFourCC ("RIFF"); writeU32 (36u + byteCount); writeFourCC ("WAVE");
        writeFourCC ("fmt "); writeU32 (16u); writeU16 (3u); writeU16 (2u);
        writeU32 (static_cast<uint32_t> (sampleRate)); writeU32 (static_cast<uint32_t> (sampleRate) * 8u);
        writeU16 (8u); writeU16 (32u); writeFourCC ("data"); writeU32 (byteCount);
        for (const auto sample : mono)
        {
            const auto value = static_cast<float> (sample * gain);
            uint32_t bits = 0;
            std::memcpy (&bits, &value, sizeof (bits));
            writeU32 (bits); writeU32 (bits);
        }
        if (! output)
            throw std::runtime_error ("WAV write failed: " + path.string());
    }

    std::vector<float> repeatForAudition (const std::vector<float>& source, int seconds = 3)
    {
        std::vector<float> result;
        result.reserve (source.size() * static_cast<size_t> (seconds));
        for (int i = 0; i < seconds; ++i)
            result.insert (result.end(), source.begin(), source.end());
        return result;
    }

    const Metrics& findMetric (const std::vector<Metrics>& metrics,
                               const std::string& candidateID, const std::string& signalName)
    {
        const auto found = std::find_if (metrics.begin(), metrics.end(), [&] (const Metrics& item)
        {
            return item.candidateID == candidateID && item.signalName == signalName;
        });
        if (found == metrics.end())
            throw std::runtime_error ("Missing analysis row for " + candidateID + " / " + signalName);
        return *found;
    }

    std::string activeLetters (const Candidate& candidate)
    {
        constexpr std::array<char, 6> letters { 'L', 'E', 'P', 'S', 'C', 'F' };
        std::string result;
        for (size_t index = 0; index < letters.size(); ++index)
            if (candidate.active[index])
                result += letters[index];
        return result;
    }

    bool isPilotCandidate (const Candidate& candidate)
    {
        return candidate.id == "gentle_even_edge"
            || candidate.id == "moderate_tidal_glass"
            || candidate.id == "extreme_lattice_midmix";
    }

    void writeComparisonSheet (const std::filesystem::path& folder,
                               const std::vector<Candidate>& candidates,
                               const std::vector<Metrics>& metrics,
                               const std::vector<Signal>& signals)
    {
        std::filesystem::create_directories (folder);
        std::ofstream csv (folder / "comparison.csv", std::ios::binary);
        if (! csv)
            throw std::runtime_error ("Could not create comparison.csv");
        csv << "candidate,signal,family,input_rms,output_rms,input_peak,output_peak,rms_delta_db,"
               "peak_delta_db,input_8_20k_dbfs,output_8_20k_dbfs,upper_band_delta_db,"
               "harmonics_vs_fundamental_db,even_vs_odd_harmonics_db,dominant_harmonics,"
               "input_note_changes_db,new_off_series_peaks,envelope_attack_db,envelope_decay_db,"
               "envelope_sustain_db,envelope_release_db\n";
        for (const auto& metric : metrics)
            appendCsvRow (csv, metric);

        std::ofstream sheet (folder / "Comparison Sheet.md", std::ios::binary);
        if (! sheet)
            throw std::runtime_error ("Could not create Comparison Sheet.md");
        sheet << "# pkDist pilot preset comparison\n\n"
              << "Generated by `PresetTestHarness/PresetSoundDesignHarness.cpp`. All plotted/analysed values are code-rendered; no Max listening was performed by the harness.\n\n"
              << "## Test conditions\n\n"
              << "- Sample rate: 48 kHz; 32-bit float stereo WAV audition files (mono signal copied equally to L/R).\n"
              << "- Single sines: 120 Hz and 440 Hz at 0.12 and 0.50 peak.\n"
              << "- Intervals: 240/320 Hz fourth and 240/360 Hz fifth. Triads: 240/300/360 Hz major and 240/288/360 Hz minor. Each chord input is scaled to 0.20 RMS, so major/minor are level matched.\n"
              << "- Saw and square: 120 Hz fundamentals, Fourier-limited below 0.45 Nyquist (21.6 kHz), scaled to 0.35 peak.\n"
              << "- ADSR: 440 Hz sine, 240/360 Hz fifth, and 120 Hz band-limited saw. 100 ms linear attack, 150 ms decay to 0.55 sustain, sustain through 1.00 s, then 300 ms release.\n"
              << "- Each kernel is warmed for one second on the steady tests. Output is shifted by `getLatencySamples()` before measurements. FFT uses a Hann window, 32768 points, 8–20 kHz upper-band integration, and harmonic bins gathered around each target partial.\n"
              << "- Candidates use Oversampling 4x on, Remove DC on, RMS Level Compensation off, and both curve-normalization switches on. Dry/Wet is 1.00 except the selected Broken Lattice refinement at 0.55. Level Independence varies only where listed in the candidate table.\n\n"
              << "## Pilot designs and measured distinctions\n\n"
              << "| Intensity / preset | Active stages | Input to try first | 440 Hz sine, 0.50 peak: harmonic energy; E/O; strongest partials | Fifth: note changes; strongest new peaks | Saw / square upper band change | ADSR sine RMS change A/D/S/R |\n"
              << "|---|---|---|---|---|---:|---|\n";
        for (const auto& candidate : candidates)
        {
            if (! isPilotCandidate (candidate))
                continue;
            const auto& sine = findMetric (metrics, candidate.id, "Sine 440 Hz, 0.50 peak");
            const auto& fifth = findMetric (metrics, candidate.id, "Fifth 240+360 Hz, 0.20 RMS");
            const auto& saw = findMetric (metrics, candidate.id, "Band-limited saw 120 Hz, 0.35 peak");
            const auto& square = findMetric (metrics, candidate.id, "Band-limited square 120 Hz, 0.35 peak");
            const auto& env = findMetric (metrics, candidate.id, "ADSR sine 440 Hz");
            sheet << "| " << candidate.intensity << " — **" << candidate.name << "** | `"
                  << activeLetters (candidate) << "` | " << candidate.tryFirst << " | "
                  << dbText (sine.harmonicTotalDb) << " dBc; " << dbText (sine.evenOddDb)
                  << " dB; " << sine.dominantHarmonics << " | " << fifth.noteChanges << "; "
                  << fifth.newPeaks << " | saw " << dbText (saw.highBandDeltaDb)
                  << " dB / square " << dbText (square.highBandDeltaDb) << " dB | "
                  << dbText (env.envelopeRmsDeltaDb[0])
                  << "/" << dbText (env.envelopeRmsDeltaDb[1]) << "/"
                  << dbText (env.envelopeRmsDeltaDb[2]) << "/"
                  << dbText (env.envelopeRmsDeltaDb[3]) << " dB |\n";
        }

        sheet << "\n## Quiet/loud and triad detail\n\n"
              << "| Preset | 120 Hz sine RMS Δ quiet → loud | 440 Hz sine RMS Δ quiet → loud | Fourth: off-series peaks | Major triad: off-series peaks | Minor triad: off-series peaks |\n"
              << "|---|---:|---:|---|---|---|\n";
        for (const auto& candidate : candidates)
        {
            if (! isPilotCandidate (candidate))
                continue;
            const auto& quiet120 = findMetric (metrics, candidate.id, "Sine 120 Hz, 0.12 peak");
            const auto& loud120 = findMetric (metrics, candidate.id, "Sine 120 Hz, 0.50 peak");
            const auto& quiet440 = findMetric (metrics, candidate.id, "Sine 440 Hz, 0.12 peak");
            const auto& loud440 = findMetric (metrics, candidate.id, "Sine 440 Hz, 0.50 peak");
            const auto& fourth = findMetric (metrics, candidate.id, "Fourth 240+320 Hz, 0.20 RMS");
            const auto& major = findMetric (metrics, candidate.id, "Major triad 240+300+360 Hz, 0.20 RMS");
            const auto& minor = findMetric (metrics, candidate.id, "Minor triad 240+288+360 Hz, 0.20 RMS");
            sheet << "| **" << candidate.name << "** | " << dbText (quiet120.rmsDeltaDb) << " → "
                  << dbText (loud120.rmsDeltaDb) << " dB | " << dbText (quiet440.rmsDeltaDb)
                  << " → " << dbText (loud440.rmsDeltaDb) << " dB | " << fourth.newPeaks
                  << " | " << major.newPeaks << " | " << minor.newPeaks << " |\n";
        }

        const auto& fullWetLattice = findMetric (metrics, "extreme_broken_lattice",
                                                  "Fifth 240+360 Hz, 0.20 RMS");
        const auto& refinedLattice = findMetric (metrics, "extreme_lattice_midmix",
                                                  "Fifth 240+360 Hz, 0.20 RMS");
        const auto& fullWetSaw = findMetric (metrics, "extreme_broken_lattice",
                                              "Band-limited saw 120 Hz, 0.35 peak");
        const auto& refinedSaw = findMetric (metrics, "extreme_lattice_midmix",
                                              "Band-limited saw 120 Hz, 0.35 peak");
        sheet << "\nRefinement: the full-wet Lattice candidate raised the 0.20 RMS fifth by "
              << dbText (fullWetLattice.rmsDeltaDb) << " dB RMS and "
              << dbText (fullWetLattice.peakDeltaDb) << " dB peak. At Dry/Wet 0.55, the selected "
              << "Broken Lattice raises it by " << dbText (refinedLattice.rmsDeltaDb)
              << " dB RMS and " << dbText (refinedLattice.peakDeltaDb)
              << " dB peak; the saw's upper-band change moves from "
              << dbText (fullWetSaw.highBandDeltaDb) << " to "
              << dbText (refinedSaw.highBandDeltaDb)
              << " dB. This keeps the distinctive clipping/intermodulation while reducing the raw level jump.\n\n";

        sheet << "\n## Full-bank notes\n\n"
              << "The CSV contains one row for every candidate/signal pair, including output RMS and peak at their actual un-matched levels. `new_off_series_peaks` lists detected chord peaks outside the input notes' harmonic series (frequency and dBc relative to the first input note). Sine even/odd ratios exclude DC and the fundamental; entries below -60 dBc are marked as too small to interpret. `input_note_changes_db` compares each chord fundamental against its corresponding input note. `upper_band_delta_db` is output minus input energy from 8–20 kHz; it is `n/a` when a pure-sine input has no measurable energy in that band.\n\n"
              << "For an amplitude-modulated input, the final four CSV columns are output/input RMS changes over attack (0–100 ms), decay (100–250 ms), sustain (350–950 ms), and release (1000–1300 ms). These are measured windows, not listening claims.\n\n"
              << "## Listening distinction\n\n"
              << "The measurements can identify harmonic balance, level changes, note retention, intermodulation peaks, upper-band loss/addition, and envelope-dependent gain. They cannot decide whether a preset feels musical or pleasing. Listen to the level-matched clips in Max before treating the descriptive sound words as host-confirmed.\n\n"
              << "The pilots are named `Soft Brass`, `Tidal Glass`, and `Broken Lattice`. Their descriptions and suggested inputs are in `Preset Notes.md`. Other candidates remain evaluation-only in the ignored build workspace.\n\n"
              << "## Rerun\n\n"
              << "From the pkDist project root:\n\n"
              << "```sh\n"
              << "cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64\n"
              << "cmake --build build --config Release --target pkDist_preset_sound_design_harness\n"
              << "build/pkDist_preset_sound_design_harness --work-dir build/preset-sound-design --preset-dir _Presets\n"
              << "```\n\n"
              << "The harness writes final `.pkdist` presets to `_Presets/`, and the comparison sheet and audition WAVs to `_Presets/Preset Harness Results/`. Candidate XML and intermediate analysis are regenerated under ignored `build/preset-sound-design/`. Existing user presets are not deleted; the three pilot filenames are overwritten on rerun.\n";

        std::ofstream notes (folder / "Preset Notes.md", std::ios::binary);
        if (! notes)
            throw std::runtime_error ("Could not create Preset Notes.md");
        notes << "# pkDist pilot presets\n\n"
              << "All three presets keep Oversampling 4x, Remove DC, Normalize Final TC, and Normalize Multiple TC Stages on, with RMS Level Compensation off. Each uses one to three active stages. The proposed descriptions below are design intent informed by the offline measurements; they are not claims of having been heard in Max.\n\n"
              << "## Soft Brass — gentle\n\n"
              << "A lightly asymmetric polynomial tilt adds restrained even-harmonic body while preserving the note. Try it first on a 440 Hz sine at 0.12 peak, then on a clean vocal or picked guitar.\n\n"
              << "## Tidal Glass — moderate\n\n"
              << "A fifth-order polynomial feeds a depth-scaled sinusoid for a more obvious glassy edge, with mild Level Independence helping the curve react more consistently across input levels. Try the level-matched 240/360 Hz fifth first.\n\n"
              << "## Broken Lattice — extreme\n\n"
              << "A saved six-segment Linear contour drives clipping before a steep low-pass stage; 0.55 Dry/Wet keeps its strong new tones and filtered saw character while reducing the full-wet output jump. Try the 240/360 Hz fifth or the band-limited saw.\n\n"
              << "## Max audition check\n\n"
              << "1. Load the Release ARM64 VST3 in a fresh Max `mcs.vst~` instance. Feed a sine or the supplied `Fifth`/`Saw` dry WAV.\n"
              << "2. Load each pilot from `_Presets/` in turn. Keep host input gain and all plug-in settings fixed; RMS Level Compensation is off. Broken Lattice deliberately uses 0.55 Dry/Wet; the other two are fully wet.\n"
              << "3. Compare at the same playback level first. Then use the level-matched WAV set for tone-only comparison and the raw WAV set to hear the actual output level.\n"
              << "4. Listen for stability across quiet/loud inputs and for changes through attack, sustain, and release. Record whether the measured descriptions sound accurate and whether the interval tones remain clear.\n";
        juce::ignoreUnused (signals);
    }

    void writeAuditionClips (const std::filesystem::path& folder,
                             const std::vector<Candidate>& candidates,
                             const std::vector<Signal>& signals,
                             const std::map<std::string, std::map<std::string, RenderedSignal>>& renders)
    {
        const std::array<std::string, 2> auditionSignals {
            "Fifth 240+360 Hz, 0.20 RMS", "Band-limited saw 120 Hz, 0.35 peak"
        };
        for (const auto& signalName : auditionSignals)
        {
            const auto signal = std::find_if (signals.begin(), signals.end(), [&] (const Signal& item)
            {
                return item.name == signalName;
            });
            if (signal == signals.end())
                throw std::runtime_error ("Missing audition signal " + signalName);

            std::vector<double> safeRms;
            for (const auto& candidate : candidates)
                if (isPilotCandidate (candidate))
                {
                    const auto& rendered = renders.at (candidate.id).at (signalName);
                    const auto rms = rmsOf (rendered.output);
                    const auto peak = peakOf (rendered.output);
                    safeRms.push_back (rms * std::min (1.0, 0.90 / std::max (peak, 1.0e-12)));
                }
            const auto targetRms = *std::min_element (safeRms.begin(), safeRms.end());
            const auto dry = repeatForAudition (renders.at (candidates.front().id).at (signalName).input);
            const auto safeTarget = std::min (targetRms, rmsOf (dry)
                * std::min (1.0, 0.90 / std::max (peakOf (dry), 1.0e-12)));
            const auto slug = signalName.find ("Fifth") == 0 ? "Fifth" : "Saw";
            writeFloatStereoWave (folder / (std::string ("Dry - ") + slug + ".wav"), dry,
                safeTarget / std::max (rmsOf (dry), 1.0e-12));

            for (const auto& candidate : candidates)
                if (isPilotCandidate (candidate))
                {
                    const auto& rendered = renders.at (candidate.id).at (signalName);
                    const auto raw = repeatForAudition (rendered.output);
                    writeFloatStereoWave (folder / (candidate.name + " - " + slug + " - raw.wav"), raw);
                    writeFloatStereoWave (folder / (candidate.name + " - " + slug
                        + " - level matched.wav"), raw, safeTarget / std::max (rmsOf (raw), 1.0e-12));
                }
        }
    }

    int run (const std::filesystem::path& workFolder,
             const std::filesystem::path& presetFolder)
    {
        const auto candidates = makeCandidates();
        const auto signals = makeSignalBank();
        std::filesystem::create_directories (workFolder / "candidate-presets");
        std::filesystem::create_directories (presetFolder);

        std::vector<Metrics> metrics;
        std::map<std::string, std::map<std::string, RenderedSignal>> renders;
        std::map<std::string, std::filesystem::path> finalPresetPaths;
        for (const auto& candidate : candidates)
        {
            PkDistAudioProcessor builder;
            verifyHostParameterOrder (builder);
            applyCommonSettings (builder, candidate);
            const auto presetPath = workFolder / "candidate-presets" / (candidate.id + ".pkdist");
            PkDistAudioProcessor restored;
            verifyPresetRoundTrip (candidate, builder, presetPath, restored);

            const std::string finalName = candidate.id == "gentle_even_edge" ? "01 Soft Brass.pkdist"
                : candidate.id == "moderate_tidal_glass" ? "02 Tidal Glass.pkdist"
                : candidate.id == "extreme_lattice_midmix" ? "03 Broken Lattice.pkdist" : "";
            if (! finalName.empty())
            {
                const auto finalPath = presetFolder / finalName;
                writeTextFile (finalPath, readTextFile (presetPath));
                PkDistAudioProcessor finalCheck;
                juce::String finalError;
                if (! finalCheck.loadPresetXmlText (juce::String::fromUTF8 (
                        readTextFile (finalPath).c_str()), finalError))
                    throw std::runtime_error ("Final preset failed reader validation: " + finalError.toStdString());
                finalPresetPaths[candidate.id] = finalPath;
            }

            for (const auto& signal : signals)
            {
                auto rendered = render (restored, signal);
                metrics.push_back (analyze (candidate, signal, rendered));
                renders[candidate.id].emplace (signal.name, std::move (rendered));
            }
            std::cout << "Round-trip verified and rendered: " << candidate.name << " ("
                      << candidate.order << ", " << activeLetters (candidate) << ")\n";
        }

        const auto resultsFolder = presetFolder / "Preset Harness Results";
        writeComparisonSheet (resultsFolder, candidates, metrics, signals);
        writeAuditionClips (resultsFolder / "Audio", candidates, signals, renders);

        std::ofstream summary (workFolder / "candidate-summary.csv", std::ios::binary);
        summary << "candidate,intensity,name,active_stages,stage_order,level_independence,preset_path\n";
        for (const auto& candidate : candidates)
        {
            const auto found = finalPresetPaths.find (candidate.id);
            summary << csvQuote (candidate.id) << ',' << csvQuote (candidate.intensity) << ','
                    << csvQuote (candidate.name) << ',' << csvQuote (activeLetters (candidate)) << ','
                    << csvQuote (candidate.order) << ',' << candidate.levelIndependence << ','
                    << csvQuote (found == finalPresetPaths.end() ? "evaluation candidate only"
                        : found->second.string()) << '\n';
        }
        std::cout << "Signals per candidate: " << signals.size() << "\n"
                  << "Candidate metrics: " << (workFolder / "candidate-summary.csv") << "\n"
                  << "Comparison sheet: " << (resultsFolder / "Comparison Sheet.md") << "\n"
                  << "Audio clips: " << (resultsFolder / "Audio") << "\n";
        return 0;
    }
}

int main (int argc, char** argv)
{
    try
    {
        auto workFolder = defaultWorkFolder();
        auto presetFolder = defaultPresetFolder();
        for (int index = 1; index < argc; ++index)
        {
            const std::string argument = argv[index];
            if (argument == "--work-dir" && index + 1 < argc)
                workFolder = argv[++index];
            else if (argument == "--preset-dir" && index + 1 < argc)
                presetFolder = argv[++index];
            else
                throw std::runtime_error ("Usage: pkDist_preset_sound_design_harness"
                    " [--work-dir PATH] [--preset-dir PATH]");
        }
        return run (workFolder, presetFolder);
    }
    catch (const std::exception& error)
    {
        std::cerr << "Preset sound-design harness failed: " << error.what() << '\n';
        return 1;
    }
}
