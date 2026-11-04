#include "../PluginProcessor.h"

#include <array>
#include <cmath>
#include <iostream>

namespace
{
bool processOversizedBlock (PkDistAudioProcessor& processor, bool enableOversampling)
{
    if (enableOversampling)
        processor.parameters.getParameter ("oversampling4x")->setValueNotifyingHost (1.0f);

    juce::AudioBuffer<float> buffer (2, 257);
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            buffer.setSample (channel, sample,
                              0.25f * std::sin (0.03f * static_cast<float> (sample + channel)));

    juce::MidiBuffer midi;
    processor.processBlock (buffer, midi);

    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
            if (! std::isfinite (buffer.getSample (channel, sample)))
                return false;

    return true;
}
}

int main()
{
    PkDistAudioProcessor processor;
    constexpr std::array<const char*, 5> newParameterIDs
        { "singleCurve", "splitCurve", "upperHalfReversal", "lowerHalfReversal", "expLogMix" };
    for (const auto* parameterID : newParameterIDs)
        if (processor.parameters.getParameter (parameterID) == nullptr)
        {
            std::cerr << "Missing Exponential/Log parameter: " << parameterID << '\n';
            return 2;
        }
    for (const auto* removedParameterID : { "a6", "a7", "a8" })
        if (processor.parameters.getParameter (removedParameterID) != nullptr)
        {
            std::cerr << "Removed polynomial parameter is still registered: "
                      << removedParameterID << '\n';
            return 3;
        }

    processor.prepareToPlay (48000.0, 64);

    if (! processOversizedBlock (processor, false)
        || ! processOversizedBlock (processor, true))
    {
        std::cerr << "Oversized audio block processing produced a non-finite sample.\n";
        return 1;
    }

    std::cout << "DelayLine initialization and oversized block processing checks passed.\n";
    return 0;
}
