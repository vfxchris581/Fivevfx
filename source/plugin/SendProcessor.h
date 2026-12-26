// FIVE CLICK MIX Send — last effect on a track; hands the track to FIVE CLICK MIX. Without it in the song, the track plays normally.
#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "Hub.h"
#include "../ui/Theme.h"

namespace fcm::plug
{
class SendProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    SendProcessor(); ~SendProcessor() override;
    void prepareToPlay (double r, int) override { fs = r; prepared = true; if (auto* l = w.lane()) l->active = 1; } void releaseResources() override { prepared = false; if (auto* l = w.lane()) l->active = 0; } bool isBusesLayoutSupported (const BusesLayout& l) const override { const auto o = l.getMainOutputChannelSet(); return o == l.getMainInputChannelSet() && (o == juce::AudioChannelSet::mono() || o == juce::AudioChannelSet::stereo()); }
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override; bool hasEditor() const override { return true; } const juce::String getName() const override { return "FIVE CLICK MIX Send"; } bool acceptsMidi() const override { return false; } bool producesMidi() const override { return false; } double getTailLengthSeconds() const override { return std::numeric_limits<double>::infinity(); }
    int getNumPrograms() override { return 1; } int getCurrentProgram() override { return 0; } void setCurrentProgram (int) override {} const juce::String getProgramName (int) override { return "Default"; } void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override; void setStateInformation (const void*, int) override; void updateTrackProperties (const TrackProperties&) override;
    juce::String trackName() const; void setCustomName (const juce::String& n) { custom = n; publish(); updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true)); } juce::String status() const; bool working() const { return w.handedOver(); }
    juce::AudioParameterBool* on = nullptr;
private:
    void timerCallback() override; void publish(); hub::Writer w; juce::String id, custom, host; mutable juce::CriticalSection lock; std::atomic<bool> prepared { false }, full { false }; double fs = 48000; juce::uint32 clash = 0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SendProcessor)
};
}
