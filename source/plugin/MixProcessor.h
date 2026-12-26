// FIVE CLICK MIX — the complete application as a VST3 / AU plug-in: same window, same engine.
// The song's files are imported into the plug-in and play in sync with the DAW's transport.
#pragma once
#include "../app/MainView.h"
#include "DawBridge.h"

namespace fcm::plug
{
class MixProcessor : public juce::AudioProcessor
{
public:
    MixProcessor(); ~MixProcessor() override;
    void prepareToPlay (double, int) override; void releaseResources() override { bridge->released(); } bool isBusesLayoutSupported (const BusesLayout&) const override; void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override { process (b, false); } void processBlockBypassed (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override { process (b, true); }
    juce::AudioProcessorEditor* createEditor() override; bool hasEditor() const override { return true; } const juce::String getName() const override { return "FIVE CLICK MIX"; } bool acceptsMidi() const override { return false; } bool producesMidi() const override { return false; } double getTailLengthSeconds() const override { return std::numeric_limits<double>::infinity(); } // it plays its own files: never suspend it for lack of input
    int getNumPrograms() override { return 1; } int getCurrentProgram() override { return 0; } void setCurrentProgram (int) override {} const juce::String getProgramName (int) override { return "Default"; } void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override; void setStateInformation (const void*, int) override; juce::AudioProcessorParameter* getBypassParameter() const override { return bypass; }
    juce::VST3ClientExtensions* getVST3ClientExtensions() override { return bridge->extensions(); }
    std::unique_ptr<DawBridge> bridge { makeDawBridge() }; app::Controller controller { app::Controller::Mode::hosted }; int width = 1280, height = 820; juce::AudioParameterFloat* output = nullptr; juce::AudioParameterBool* bypass = nullptr;
private:
    void process (juce::AudioBuffer<float>&, bool bypassed); std::vector<float> L, R; DelayLine dry[2], raw[2]; static BusesProperties buses(); std::vector<float> inL, inR; double open = 1; double gain = 1, wet = 1, fs = 48000; std::atomic<int> delay { 0 }; int delayNow = -1; void latencyChanged();
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixProcessor)
};
class MixEditor : public juce::AudioProcessorEditor
{
public: explicit MixEditor (MixProcessor&); ~MixEditor() override; void resized() override;
private: MixProcessor& proc; ui::Theme theme; std::unique_ptr<app::MainView> view;
};
}
