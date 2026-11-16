#include "../../PluginProcessor.h"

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
        std::string presetFileName;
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

        auto candidates = std::vector<Candidate> {
            // Recreate the committed first Soft Brass exactly as a measurement
            // and loudness-matched audition reference; it is not part of the bank.
            make ("original_soft_brass_reference", "Original Soft Brass (reference)", "Reference",
                  "The earlier gentle pilot is retained here only to quantify and level-match the redesign.",
                  "A 440 Hz sine at 0.12 peak, then a clean picked guitar.", "P", "LEPSCF",
                  { { "amount", 1.0f }, { "a1", 0.94f }, { "a2", 0.08f },
                    { "a3", 0.10f }, { "a4", 0.0f }, { "a5", 0.03f },
                    { "compansionAttackMs", 5.0f }, { "compansionReleaseMs", 150.0f } }),
            make ("trial_gentle_silk_lower", "Trial — Gentle Silk Lower", "Trial Gentle",
                  "A lower-depth one-stage sinusoid candidate used to compare a subtler contour against Silk Ripple.",
                  "A 440 Hz sine at 0.12 and 0.50 peak.", "S", "LEPSCF",
                  { { "depth", 0.11f }, { "frequency", 1.35f },
                    { "sinusoidDepthScaling", 0.08f }, { "sinusoidFreqScaling", 0.0f } }, 0.08),
            make ("trial_gentle_log_shallow", "Trial — Gentle Log Shallow", "Trial Gentle",
                  "A shallower single-stage exponential/log candidate compared with Velvet Log.",
                  "A 440 Hz sine at 0.12 and 0.50 peak.", "E", "LEPSCF",
                  { { "singleCurve", 1.2f }, { "expLogMix", 0.16f } }, 0.08),
            make ("trial_moderate_even_fold", "Trial — Moderate Even Fold", "Trial Moderate",
                  "A polynomial-plus-clipping alternative compared with the more level-sensitive moderate designs.",
                  "The 240/360 Hz fifth and a 440 Hz sine at 0.50 peak.", "PC", "LEPSCF",
                  { { "a1", 0.76f }, { "a2", 0.12f }, { "a3", 0.30f },
                    { "a4", -0.06f }, { "a5", 0.18f },
                    { "clipAmount", 0.42f }, { "threshold", 0.50f } }, 0.18),
            make ("trial_moderate_exp_sine", "Trial — Moderate Exp Sine", "Trial Moderate",
                  "An exponential/log and sinusoid pair compared with Tidal Glass and Amber Bend.",
                  "A held fifth that swells from quiet to firm.", "ES", "LEPSCF",
                  { { "singleCurve", 2.8f }, { "expLogMix", 0.26f },
                    { "depth", 0.18f }, { "frequency", 2.3f },
                    { "sinusoidDepthScaling", 0.20f },
                    { "sinusoidFreqScaling", 0.20f } }, 0.25),
            make ("trial_extreme_e_p_c", "Trial — Extreme E/P/C", "Trial Extreme",
                  "A three-stage exponential, polynomial and clipping chain compared with the selected extreme pairs.",
                  "A 440 Hz sine, major triad and band-limited saw.", "EPC", "LEPSCF",
                  { { "singleCurve", 6.5f }, { "expLogMix", 0.58f },
                    { "a1", 0.46f }, { "a2", 0.24f }, { "a3", 0.62f },
                    { "a4", -0.18f }, { "a5", 0.38f },
                    { "clipAmount", 0.82f }, { "threshold", 0.72f } }, 0.12),
            make ("trial_extreme_all_order", "Trial — Extreme All Order", "Trial Extreme",
                  "An alternate all-six sequence tested against Grand Mosaic; it is analysis-only.",
                  "A swelling major triad and band-limited square.", "LEPSCF", "FCSPEL",
                  { { "amount", 0.75f }, { "linearSegments", 6.0f },
                    { "linearMaxDeviation", 0.60f }, { "singleCurve", 4.8f },
                    { "splitCurve", 2.4f }, { "upperHalfReversal", 0.48f },
                    { "lowerHalfReversal", 0.22f }, { "expLogMix", 0.50f },
                    { "a1", 0.50f }, { "a2", 0.18f }, { "a3", 0.45f },
                    { "a4", -0.12f }, { "a5", 0.30f }, { "depth", 0.68f },
                    { "frequency", 5.6f }, { "sinusoidDepthScaling", 0.42f },
                    { "sinusoidFreqScaling", -0.40f }, { "clipAmount", 0.68f },
                    { "threshold", 0.64f }, { "filterCutoffHz", 6800.0f },
                    { "filterSlope", 18.0f } }, 0.22, LinearCurveMode::random,
                  { -0.64, 0.51, -0.42, 0.72, -0.58, 0.36, -0.24 }),
            make ("gentle_even_edge", "Soft Brass", "Gentle",
                  "A restrained asymmetric polynomial contour adds a clearly measurable second-harmonic body while keeping the fundamental dominant.",
                  "A 440 Hz sine at 0.12 peak, then picked guitar with a firm but relaxed attack.", "P", "LEPSCF",
                  { { "a1", 0.92f }, { "a2", 0.18f }, { "a3", 0.13f },
                    { "a4", 0.02f }, { "a5", 0.05f } }, 0.08),
            make ("gentle_silk_ripple", "Silk Ripple", "Gentle",
                  "A low-depth sinusoid adds a soft, repeatable contour ripple without clipping or polynomial asymmetry.",
                  "A sustained electric-piano chord; let the notes swell naturally.", "S", "LEPSCF",
                  { { "amount", 0.55f }, { "depth", 0.16f }, { "frequency", 1.8f },
                    { "phase", 0.0f }, { "sinusoidDepthScaling", 0.18f },
                    { "sinusoidFreqScaling", 0.25f } }, 0.16),
            make ("gentle_soft_rim", "Soft Rim", "Gentle",
                  "A low clipping blend rounds the strongest peaks and gives bass or drum transients a soft-edged outline.",
                  "A 120 Hz sine at 0.50 peak or a bass note played with changing pressure.", "C", "LEPSCF",
                  { { "clipAmount", 0.28f }, { "threshold", 0.60f } }, 0.0),
            make ("gentle_velvet_log", "Velvet Log", "Gentle",
                  "A shallow exponential/log curve eases the waveform shoulders and adds odd-harmonic warmth without an extra stage.",
                  "A sustained 440 Hz sine at 0.50 peak, followed by a clean electric piano note.", "E", "LEPSCF",
                  { { "singleCurve", 2.4f }, { "expLogMix", 0.28f } }, 0.12),
            make ("moderate_tidal_glass", "Tidal Glass", "Moderate",
                  "A fifth-order polynomial and a depth-scaled sinusoid make a moving glassy edge while the original fifth remains audible.",
                  "The 240/360 Hz sine fifth at matched 0.20 RMS; then vary the input level.", "PS", "LEPSCF",
                  { { "a1", 0.72f }, { "a2", 0.10f }, { "a3", 0.27f }, { "a4", -0.04f },
                    { "a5", 0.14f }, { "depth", 0.20f }, { "frequency", 2.6f },
                    { "phase", 0.0f }, { "sinusoidDepthScaling", 0.35f },
                    { "sinusoidFreqScaling", -0.25f } }, 0.18),
            make ("moderate_amber_bend", "Amber Bend", "Moderate",
                  "An exponential/log bend into clipping thickens the midrange and adds a firm, slightly asymmetric edge.",
                  "A 440 Hz sine at 0.50 peak, then a major triad played with an even stroke.", "EC", "LEPSCF",
                  { { "singleCurve", 4.5f }, { "expLogMix", 0.42f },
                    { "clipAmount", 0.45f }, { "threshold", 0.42f } }, 0.24),
            make ("moderate_random_tide", "Random Tide", "Moderate",
                  "A saved five-segment Linear contour feeding a sinusoid makes plucked notes vary with level while the stored deviations keep the shape repeatable.",
                  "A plucked guitar string or the fifth at matched 0.20 RMS; compare a soft and firm pluck.", "LS", "LEPSCF",
                  { { "linearPosition", 0.50f }, { "linearDeviation", 0.0f },
                    { "linearSegments", 5.0f }, { "linearMaxDeviation", 0.27f },
                    { "depth", 0.13f }, { "frequency", 2.2f }, { "phase", 0.0f },
                    { "sinusoidDepthScaling", -0.30f }, { "sinusoidFreqScaling", 0.35f } },
                  0.32, LinearCurveMode::random,
                  { 0.42, -0.76, 0.25, -0.48, 0.62, -0.31, 0.18 }),
            make ("moderate_silver_lilt", "Silver Lilt", "Moderate",
                  "A mostly odd-symmetric polynomial gives a clear third-harmonic lift while leaving the input note centered and stable.",
                  "A 440 Hz sine at 0.50 peak, then a held woodwind or reed note.", "P", "LEPSCF",
                  { { "a1", 0.78f }, { "a2", 0.0f }, { "a3", 0.42f },
                    { "a4", 0.0f }, { "a5", 0.17f } }, 0.20),
            make ("extreme_neon_fold", "Neon Fold", "Extreme",
                  "A high-cycle sinusoid after clipping folds the waveform into a dense, bright pattern with a deliberately unstable, animated edge.",
                  "A sustained 440 Hz sine at 0.50 peak or a square wave; hold the note and listen to the upper partials.", "SC", "LEPCSF",
                  { { "depth", 0.82f }, { "frequency", 7.0f }, { "phase", 0.0f },
                    { "sinusoidDepthScaling", 0.60f }, { "sinusoidFreqScaling", -0.55f },
                    { "clipAmount", 0.38f }, { "threshold", 0.52f } }, 0.18),
            make ("extreme_crushed_ember", "Crushed Ember", "Extreme",
                  "Large polynomial terms into hard clipping make simple notes dense and forceful, with strong extra tones on chords.",
                  "A 120 Hz sine at 0.50 peak or the major triad; keep an eye on output peak.", "PC", "LEPSCF",
                  { { "a1", 0.38f }, { "a2", 0.25f }, { "a3", 0.65f }, { "a4", -0.20f },
                    { "a5", 0.42f }, { "clipAmount", 0.88f }, { "threshold", 0.76f } }, 0.0),
            make ("extreme_broken_lattice", "Broken Lattice", "Extreme",
                  "A fixed irregular Linear contour drives clipping before a steep low-pass stage; a 0.55 blend keeps its intermodulation and filtered saw bite manageable.",
                  "The 240/360 Hz fifth at matched 0.20 RMS, then the band-limited saw.", "LCF", "LEPSCF",
                  { { "amount", 0.55f }, { "linearSegments", 6.0f },
                    { "linearMaxDeviation", 0.72f }, { "clipAmount", 0.90f },
                    { "threshold", 0.70f }, { "filterCutoffHz", 5200.0f },
                    { "filterSlope", 24.0f } }, 0.12, LinearCurveMode::random,
                  { -0.92, 0.83, -0.71, 0.96, -0.62, 0.77, -0.38 }),
            make ("extreme_grand_mosaic", "Grand Mosaic", "Extreme",
                  "All six stages act as one designed chain: uneven Linear bends, redirected exponential/log curvature, polynomial body, sinusoidal motion, clipping, and a final low-pass edge.",
                  "A swelling fifth or guitar chord followed by a sustained note; compare its attack and release at two input levels.", "LEPSCF", "ELPSCF",
                  { { "amount", 0.80f }, { "linearSegments", 6.0f },
                    { "linearMaxDeviation", 0.38f }, { "singleCurve", -2.2f },
                    { "splitCurve", 3.8f }, { "upperHalfReversal", 0.62f },
                    { "lowerHalfReversal", 0.30f }, { "expLogMix", 0.34f },
                    { "a1", 0.82f }, { "a2", 0.08f }, { "a3", 0.16f },
                    { "a4", -0.04f }, { "a5", 0.09f }, { "depth", 0.24f },
                    { "frequency", 3.2f }, { "phase", 30.0f },
                    { "sinusoidDepthScaling", 0.20f }, { "sinusoidFreqScaling", -0.24f },
                    { "clipAmount", 0.38f }, { "threshold", 0.56f },
                    { "filterCutoffHz", 8800.0f }, { "filterSlope", 12.0f } },
                  0.28, LinearCurveMode::random,
                  { 0.24, -0.34, 0.42, -0.20, 0.31, -0.16, 0.08 })
        };

        // Numbering is a bank identity, not candidate construction order: keep the
        // three established pilot names in their existing slots when the bank is
        // regenerated, even though the designs are grouped by intensity above.
        const std::array<std::pair<std::string_view, std::string_view>, 12> bankFiles {
            std::pair { "gentle_even_edge", "01 Soft Brass.pkdist" },
            std::pair { "moderate_tidal_glass", "02 Tidal Glass.pkdist" },
            std::pair { "extreme_broken_lattice", "03 Broken Lattice.pkdist" },
            std::pair { "gentle_silk_ripple", "04 Silk Ripple.pkdist" },
            std::pair { "gentle_soft_rim", "05 Soft Rim.pkdist" },
            std::pair { "gentle_velvet_log", "06 Velvet Log.pkdist" },
            std::pair { "moderate_amber_bend", "07 Amber Bend.pkdist" },
            std::pair { "moderate_random_tide", "08 Random Tide.pkdist" },
            std::pair { "moderate_silver_lilt", "09 Silver Lilt.pkdist" },
            std::pair { "extreme_neon_fold", "10 Neon Fold.pkdist" },
            std::pair { "extreme_crushed_ember", "11 Crushed Ember.pkdist" },
            std::pair { "extreme_grand_mosaic", "12 Grand Mosaic.pkdist" }
        };
        for (const auto& bankFile : bankFiles)
        {
            const auto candidate = std::find_if (candidates.begin(), candidates.end(),
                [&bankFile] (const Candidate& item) { return item.id == bankFile.first; });
            if (candidate == candidates.end())
                throw std::runtime_error ("Bank filename has no matching candidate: "
                    + std::string (bankFile.first));
            candidate->presetFileName = bankFile.second;
        }
        std::stable_sort (candidates.begin(), candidates.end(), [] (const Candidate& left,
                                                                      const Candidate& right)
        {
            if (left.presetFileName.empty() || right.presetFileName.empty())
                return left.presetFileName.empty() && ! right.presetFileName.empty();
            return left.presetFileName < right.presetFileName;
        });
        return candidates;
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
        // One millisecond is the lower legal native value for both controls;
        // zero is outside the APVTS range and is intentionally never written.
        setNativeParameter (processor, "compansionAttackMs", 1.0f);
        setNativeParameter (processor, "compansionReleaseMs", 1.0f);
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

        if (! candidate.presetFileName.empty())
        {
            for (const auto* name : { "LI - Attack", "LI - Release" })
            {
                const auto found = exportedValues.find (name);
                if (found == exportedValues.end() || std::stod (found->second) != 1.0)
                    throw std::runtime_error (candidate.name + " must save " + name
                        + " at the 1 ms minimum native value");
            }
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
        return ! candidate.presetFileName.empty();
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
        sheet << "# pkDist 12-preset bank comparison\n\n"
              << "Generated by `_Presets/Preset Test Harness/PresetSoundDesignHarness.cpp`. Spectra, levels and envelope changes are offline code measurements; no new Max or Poikilophone listening was performed by the harness.\n\n"
              << "## Test and bank conditions\n\n"
              << "- 48 kHz; 32-bit float stereo audition files (mono test signals copied equally to L/R).\n"
              << "- Single sines: 120 Hz and 440 Hz at 0.12 and 0.50 peak; fourth 240/320 Hz and fifth 240/360 Hz; major 240/300/360 Hz and minor 240/288/360 Hz triads, each chord at 0.20 RMS.\n"
              << "- Saw and square: 120 Hz fundamentals, Fourier-limited below 21.6 kHz, scaled to 0.35 peak. ADSR tests use a 440 Hz sine, the fifth and a band-limited saw: 100 ms attack, 150 ms decay to 0.55, sustain to 1.00 s, then 300 ms release.\n"
              << "- Steady signals are warmed for one second. Captures are latency-aligned with `getLatencySamples()`. FFT uses a Hann window, 32768 points, harmonic-bin integration, and 8–20 kHz upper-band energy.\n"
              << "- Every bank preset uses Oversampling 4x on, Remove DC on, RMS Level Compensation off, and both curve-normalization switches on. LI Attack and Release are both 1 ms, the lowest legal native values (the range begins at 1 ms; zero is invalid). The historical Soft Brass reference retains its original 5/150 ms timing and is not a bank preset.\n"
              << "- LI Compansion Ratio is the native 0–1 slider; displayed ratios below are converted using pkDist's mapping. Dry/Wet is 1.00 except Broken Lattice at 0.55 and Grand Mosaic at 0.80.\n\n"
              << "## Preset designs and measurements\n\n"
              << "| # / intensity / preset | Active stages / order | LI ratio; Attack/Release | Description and first input | 440 Hz sine, 0.50 peak: harmonics; E/O; strongest partials | Fifth: RMS change; note changes; largest new peaks | Saw / square upper-band change | ADSR sine RMS A/D/S/R |\n"
              << "|---|---|---|---|---|---|---:|---|\n";
        for (const auto& candidate : candidates)
        {
            if (! isPilotCandidate (candidate))
                continue;
            const auto& sine = findMetric (metrics, candidate.id, "Sine 440 Hz, 0.50 peak");
            const auto& fifth = findMetric (metrics, candidate.id, "Fifth 240+360 Hz, 0.20 RMS");
            const auto& saw = findMetric (metrics, candidate.id, "Band-limited saw 120 Hz, 0.35 peak");
            const auto& square = findMetric (metrics, candidate.id, "Band-limited square 120 Hz, 0.35 peak");
            const auto& env = findMetric (metrics, candidate.id, "ADSR sine 440 Hz");
            std::ostringstream ratio;
            ratio << std::fixed << std::setprecision (2) << compansionRatioFromSlider (
                candidate.levelIndependence) << ":1 (" << candidate.levelIndependence << ")";
            sheet << "| " << candidate.presetFileName.substr (0, candidate.presetFileName.size() - 7)
                  << " — " << candidate.intensity << " — **" << candidate.name << "** | `"
                  << activeLetters (candidate) << "` / `" << candidate.order << "` | "
                  << ratio.str() << "; 1/1 ms | " << candidate.description << " Try: "
                  << candidate.tryFirst << " | " << dbText (sine.harmonicTotalDb) << " dBc; "
                  << dbText (sine.evenOddDb) << " dB; " << sine.dominantHarmonics << " | "
                  << dbText (fifth.rmsDeltaDb) << " dB RMS; " << fifth.noteChanges << "; "
                  << fifth.newPeaks << " | saw " << dbText (saw.highBandDeltaDb)
                  << " dB / square " << dbText (square.highBandDeltaDb) << " dB | "
                  << dbText (env.envelopeRmsDeltaDb[0]) << "/"
                  << dbText (env.envelopeRmsDeltaDb[1]) << "/"
                  << dbText (env.envelopeRmsDeltaDb[2]) << "/"
                  << dbText (env.envelopeRmsDeltaDb[3]) << " dB |\n";
        }

        sheet << "\n## Deliberately tested alternatives (not exported)\n\n"
              << "These six hand-authored alternatives were rendered through the same restored-state path and signal bank, then left out of the 12-file bank because the selected designs gave a more useful balance of intensity and distinct character. Their full measurements are in `comparison.csv`.\n\n"
              << "| Alternative | Stages | 440 Hz / 0.50 peak harmonic total; E/O; dominant partials | Fifth RMS change and new peaks | Saw upper-band change | ADSR sine A/D/S/R |\n"
              << "|---|---|---|---|---:|---|\n";
        for (const auto& candidate : candidates)
        {
            if (candidate.intensity.rfind ("Trial ", 0) != 0)
                continue;
            const auto& sine = findMetric (metrics, candidate.id, "Sine 440 Hz, 0.50 peak");
            const auto& fifth = findMetric (metrics, candidate.id, "Fifth 240+360 Hz, 0.20 RMS");
            const auto& saw = findMetric (metrics, candidate.id, "Band-limited saw 120 Hz, 0.35 peak");
            const auto& env = findMetric (metrics, candidate.id, "ADSR sine 440 Hz");
            sheet << "| " << candidate.name << " | `" << activeLetters (candidate) << "` | "
                  << dbText (sine.harmonicTotalDb) << " dBc; " << dbText (sine.evenOddDb)
                  << " dB; " << sine.dominantHarmonics << " | " << dbText (fifth.rmsDeltaDb)
                  << " dB; " << fifth.newPeaks << " | " << dbText (saw.highBandDeltaDb)
                  << " dB | " << dbText (env.envelopeRmsDeltaDb[0]) << "/"
                  << dbText (env.envelopeRmsDeltaDb[1]) << "/"
                  << dbText (env.envelopeRmsDeltaDb[2]) << "/"
                  << dbText (env.envelopeRmsDeltaDb[3]) << " dB |\n";
        }

        sheet << "\n## Gentle floor: dry and original Soft Brass comparison\n\n"
              << "The next table uses a 440 Hz sine at 0.12 peak. Output RMS columns are the actual, unmatched levels; the WAV comparison set includes dry, original Soft Brass and all four redesigned gentle presets normalized to one shared RMS target, so loudness alone cannot explain the tone comparison. `n/a` means the measured harmonic energy is too low for a stable even/odd ratio.\n\n"
              << "| Signal | Output RMS (actual) | RMS Δ | Harmonic energy | Even/odd | Dominant harmonics |\n"
              << "|---|---:|---:|---:|---:|---|\n";
        for (const auto& candidate : candidates)
        {
            if (candidate.id != "original_soft_brass_reference"
                && candidate.intensity != "Gentle")
                continue;
            const auto& metric = findMetric (metrics, candidate.id, "Sine 440 Hz, 0.12 peak");
            sheet << "| " << candidate.name << " | " << std::fixed << std::setprecision (6)
                  << metric.outputRms << " | " << dbText (metric.rmsDeltaDb) << " dB | "
                  << dbText (metric.harmonicTotalDb) << " dBc | "
                  << dbText (metric.evenOddDb) << " dB | " << metric.dominantHarmonics << " |\n";
        }

        sheet << "\n## Quiet/loud, interval and triad detail\n\n"
              << "Actual RMS and peak for every signal are in `comparison.csv`. These rows show RMS change from input and the measured off-series chord peaks, not a subjective consonance score.\n\n"
              << "| Preset | 120 Hz sine Δ quiet → loud | 440 Hz sine Δ quiet → loud | Fourth peaks | Major triad peaks | Minor triad peaks |\n"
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
            sheet << "| **" << candidate.name << "** | " << dbText (quiet120.rmsDeltaDb)
                  << " → " << dbText (loud120.rmsDeltaDb) << " dB | "
                  << dbText (quiet440.rmsDeltaDb) << " → " << dbText (loud440.rmsDeltaDb)
                  << " dB | " << fourth.newPeaks << " | " << major.newPeaks
                  << " | " << minor.newPeaks << " |\n";
        }

        sheet << "\n## Measurement interpretation\n\n"
              << "Sine even/odd energy excludes DC and the fundamental. A centered odd-symmetric curve generally adds odd harmonics; the asymmetric polynomial/Linear and exponential/log shapes can add even components. Values below -60 dBc are too small for a reliable E/O ratio. Upper-band change is output minus input energy from 8–20 kHz and is `n/a` when the pure-sine input has no measurable band energy. `new_off_series_peaks` lists detected chord peaks outside the input notes' harmonic series, referenced to the lowest input note.\n\n"
              << "The final four CSV columns report output/input RMS changes over attack (0–100 ms), decay (100–250 ms), sustain (350–950 ms), and release (1000–1300 ms). These are measurements from the offline kernel, not host-listening claims. Level-matched clips are peak-safe; raw clips preserve actual output level.\n\n"
              << "## Max audition and listening distinction\n\n"
              << "Load the 12 numbered files from `_Presets/` in Max or the Poikilophone and judge timbre, feel and musical appeal there. For the gentle comparison, audition both the 440 Hz / 0.12 peak and 120 Hz / 0.50 peak sets: each has a dry file, the original Soft Brass reference, and the four redesigned gentle presets, all normalized to one shared RMS target within that set. The stronger 120 Hz comparison is included because Soft Rim's clipping response becomes more apparent as the input reaches its threshold. The harness measured the level and spectrum; it did not listen in either host.\n\n"
              << "## Rerun\n\nFrom the project root:\n\n```sh\n"
              << "cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64\n"
              << "cmake --build build --config Release --target pkDist_preset_sound_design_harness\n"
              << "build/pkDist_preset_sound_design_harness --work-dir build/preset-sound-design --preset-dir _Presets\n```\n\n"
              << "The harness overwrites only the 12 numbered bank files and its own files in `_Presets/Preset Harness Results/12-Preset Bank/`. Other files in `_Presets/` remain untouched; intermediate candidate presets and `candidate-summary.csv` are written under ignored `build/preset-sound-design/`.\n";

        std::ofstream notes (folder / "Preset Notes.md", std::ios::binary);
        if (! notes)
            throw std::runtime_error ("Could not create Preset Notes.md");
        notes << "# pkDist 12-preset bank\n\n"
              << "All 12 bank files use Oversampling 4x, Remove DC, and both curve-normalization switches on; RMS Level Compensation is off. LI Attack and Release are set to 1 ms, the lowest legal native setting (zero is unsupported). Compansion Ratio varies by preset. There are five one-stage presets, six with two or three stages, and one all-six chain.\n\n"
              << "The following descriptions are design intent supported by offline measurements, not claims of listening in Max or on the Poikilophone. Each bank preset is listed with its suggested first input in the comparison sheet. The historic Soft Brass pilot is included in analysis only, not among the 12 files.\n\n"
              << "## Max/Poikilophone check\n\n"
              << "1. Load the Release ARM64 VST3 in Max and open a fresh `mcs.vst~` instance. Load two presets from `_Presets/`, first Soft Brass and Tidal Glass.\n"
              << "2. For the gentle floor, compare both matched sets in `Audio/`: the 440 Hz sine at 0.12 peak and the 120 Hz sine at 0.50 peak. Each set contains dry, the historical reference, and all four redesigned gentle presets. Then try each preset on its suggested musical input.\n"
              << "3. For LI behavior, compare quiet and loud notes and a swelling/fading signal with host input gain fixed. Attack and Release should both read 1 ms; Ratio differs by preset.\n"
              << "4. Compare level-matched clips for tone, then raw clips for actual output-level behavior. The final musicality and intensity judgments are yours in the hosts.\n";
        juce::ignoreUnused (signals);
    }

    void writeAuditionClips (const std::filesystem::path& folder,
                             const std::vector<Candidate>& candidates,
                             const std::vector<Signal>& signals,
                             const std::map<std::string, std::map<std::string, RenderedSignal>>& renders)
    {
        const std::array<std::string, 4> auditionSignals {
            "Fifth 240+360 Hz, 0.20 RMS", "Band-limited saw 120 Hz, 0.35 peak",
            "Sine 440 Hz, 0.12 peak", "Sine 120 Hz, 0.50 peak"
        };
        for (const auto& signalName : auditionSignals)
        {
            const auto signal = std::find_if (signals.begin(), signals.end(), [&] (const Signal& item)
            {
                return item.name == signalName;
            });
            if (signal == signals.end())
                throw std::runtime_error ("Missing audition signal " + signalName);

            const auto isInAuditionSet = [&] (const Candidate& candidate)
            {
                if (signalName == "Sine 440 Hz, 0.12 peak"
                    || signalName == "Sine 120 Hz, 0.50 peak")
                    return candidate.id == "original_soft_brass_reference"
                        || candidate.intensity == "Gentle";
                return isPilotCandidate (candidate);
            };

            std::vector<double> safeRms;
            for (const auto& candidate : candidates)
                if (isInAuditionSet (candidate))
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
            const std::string slug = signalName.find ("Fifth") == 0 ? "Fifth"
                                   : signalName.find ("Band-limited saw") == 0 ? "Saw"
                                   : signalName == "Sine 120 Hz, 0.50 peak"
                                       ? "Gentle 120 Hz Loud Sine" : "Gentle 440 Sine";
            const auto dryName = slug == "Gentle 440 Sine" || slug == "Gentle 120 Hz Loud Sine"
                ? slug + " - Dry.wav"
                : std::string ("Dry - ") + slug + ".wav";
            writeFloatStereoWave (folder / dryName, dry,
                safeTarget / std::max (rmsOf (dry), 1.0e-12));

            for (const auto& candidate : candidates)
                if (isInAuditionSet (candidate))
                {
                    const auto& rendered = renders.at (candidate.id).at (signalName);
                    const auto raw = repeatForAudition (rendered.output);
                    const auto baseName = std::string (slug) + " - " + candidate.name;
                    writeFloatStereoWave (folder / (baseName + " - raw.wav"), raw);
                    writeFloatStereoWave (folder / (baseName
                        + " - level matched.wav"), raw, safeTarget / std::max (rmsOf (raw), 1.0e-12));
                }
        }
    }

    int run (const std::filesystem::path& workFolder,
             const std::filesystem::path& presetFolder)
    {
        const auto candidates = makeCandidates();
        const auto signals = makeSignalBank();
        std::array<int, 3> intensityCounts {};
        int singleStageCount = 0;
        int twoOrThreeStageCount = 0;
        int allSixStageCount = 0;
        for (const auto& candidate : candidates)
        {
            if (! isPilotCandidate (candidate))
                continue;
            const auto intensityIndex = candidate.intensity == "Gentle" ? 0
                : candidate.intensity == "Moderate" ? 1 : 2;
            ++intensityCounts[static_cast<size_t> (intensityIndex)];
            const auto activeCount = static_cast<int> (std::count (
                candidate.active.begin(), candidate.active.end(), true));
            if (activeCount == 1)
                ++singleStageCount;
            else if (activeCount >= 2 && activeCount <= 3)
                ++twoOrThreeStageCount;
            else if (activeCount == 6)
                ++allSixStageCount;
        }
        if (intensityCounts != std::array<int, 3> { 4, 4, 4 }
            || singleStageCount != 5 || twoOrThreeStageCount != 6 || allSixStageCount != 1)
            throw std::runtime_error ("The selected bank must contain four presets per intensity, "
                "five single-stage, six two/three-stage, and one all-six-stage design");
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
            PkDistAudioProcessor finalCheck;
            auto* renderState = &restored;

            if (! candidate.presetFileName.empty())
            {
                const auto finalPath = presetFolder / candidate.presetFileName;
                writeTextFile (finalPath, readTextFile (presetPath));
                juce::String finalError;
                if (! finalCheck.loadPresetXmlText (juce::String::fromUTF8 (
                        readTextFile (finalPath).c_str()), finalError))
                    throw std::runtime_error ("Final preset failed reader validation: " + finalError.toStdString());
                const auto finalCurve = finalCheck.getTransferCurveParameters();
                const auto expectedOrder = [&]
                {
                    auto order = defaultTransferCurveStageOrder;
                    parseTransferCurveStageOrder (candidate.order, order);
                    return order;
                }();
                if (finalCurve.stageOrder != expectedOrder
                    || finalCurve.linearMode != candidate.linearMode
                    || finalCurve.linearRandomFractions != candidate.deviations)
                    throw std::runtime_error (candidate.name
                        + " final bank file changed Stage Order, Linear mode, or deviations");
                renderState = &finalCheck;
                finalPresetPaths[candidate.id] = finalPath;
            }

            for (const auto& signal : signals)
            {
                auto rendered = render (*renderState, signal);
                metrics.push_back (analyze (candidate, signal, rendered));
                renders[candidate.id].emplace (signal.name, std::move (rendered));
            }
            std::cout << "Round-trip verified and rendered: " << candidate.name << " ("
                      << candidate.order << ", " << activeLetters (candidate) << ")\n";
        }

        const auto resultsFolder = presetFolder / "Preset Harness Results" / "12-Preset Bank";
        writeComparisonSheet (resultsFolder, candidates, metrics, signals);
        writeAuditionClips (resultsFolder / "Audio", candidates, signals, renders);

        std::ofstream summary (workFolder / "candidate-summary.csv", std::ios::binary);
        summary << "candidate,intensity,name,active_stages,stage_order,level_independence,attack_ms,release_ms,preset_path\n";
        for (const auto& candidate : candidates)
        {
            const auto found = finalPresetPaths.find (candidate.id);
            const auto attack = candidate.id == "original_soft_brass_reference" ? 5.0 : 1.0;
            const auto release = candidate.id == "original_soft_brass_reference" ? 150.0 : 1.0;
            summary << csvQuote (candidate.id) << ',' << csvQuote (candidate.intensity) << ','
                    << csvQuote (candidate.name) << ',' << csvQuote (activeLetters (candidate)) << ','
                    << csvQuote (candidate.order) << ',' << candidate.levelIndependence << ','
                    << attack << ',' << release << ','
                    << csvQuote (found == finalPresetPaths.end() ? "evaluation candidate only"
                        : found->second.string()) << '\n';
        }
        std::cout << "Signals per candidate: " << signals.size() << "\n"
                  << "Candidate metrics: " << (workFolder / "candidate-summary.csv") << "\n"
                  << "Final bank presets: " << finalPresetPaths.size() << "\n"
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
