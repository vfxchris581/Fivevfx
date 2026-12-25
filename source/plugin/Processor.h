// FIVE CLICK MIX Strip — VST3 / AU plug-in built on the same core as the application
#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "../dsp/Limiter.h"
#include "../dsp/SpaceFx.h"
#include "../mixing/AutoMixer.h"
#include "../ui/StripEditor.h"
#include "Link.h"

namespace fcm::plug
{
/** Plug-in-only parameters after the shared strip/reverb/delay sets. */
namespace xp { enum Id { revMix, dlyMix, limOn, limGain, limCeil, count }; const ParamLayout& layout(); }

class Processor : public juce::AudioProcessor, private juce::Timer, private juce::Thread
{
public:
    Processor(); ~Processor() override;
    void prepareToPlay (double, int) override; void releaseResources() override {} bool isBusesLayoutSupported (const BusesLayout&) const override; void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override; void processBlock (juce::AudioBuffer<double>&, juce::MidiBuffer&) override; bool supportsDoublePrecisionProcessing() const override { return true; } void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override; bool hasEditor() const override { return true; } const juce::String getName() const override { return JucePlugin_Name; } bool acceptsMidi() const override { return false; } bool producesMidi() const override { return false; } double getTailLengthSeconds() const override { return rev.get (rp::decay) * 1.5; }
    int getNumPrograms() override { return 1; } int getCurrentProgram() override { return 0; } void setCurrentProgram (int) override {} const juce::String getProgramName (int) override { return "Default"; } void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override; void setStateInformation (const void*, int) override; void updateTrackProperties (const TrackProperties& p) override { if (p.name.has_value()) { const juce::ScopedLock l (lock); trackName = *p.name; } } juce::AudioProcessorParameter* getBypassParameter() const override { return bypass; }

    // ---- analysis and linking (message thread) ----
    void startListening(); void stopListening(); bool listening() const { return capturing.load(); } float listened() const { return capL.empty() ? 0.0f : (float) captured.load() / (float) capL.size(); } bool working() const { return isThreadRunning(); }
    void buildStrip(); void balanceGroup(); void setRole (Role r) { role = r; roleByUser = true; publish(); } juce::String name() const; std::vector<juce::String> log() const { const juce::ScopedLock l (lock); return notes; } void applyCommand (const LinkCommand&); void publish();
    Role role = Role::other; bool roleByUser = false; float priority = 3; Direction direction = Direction::balanced; int linkGroup = 0; std::shared_ptr<TrackAnalysis> analysis; StripMeasure measured; std::unique_ptr<Link> link; bool lowLatency = false; void setLowLatency (bool);
    ParamSet strip { sp::layout() }, rev { rp::layout() }, dly { dp::layout() }, ext { xp::layout() }; StripMeters meters; ui::SpectrumTap tap; juce::RangedAudioParameter* parameter (const ParamSet& s, int i) const; std::atomic<float> limGr { 0 }; double rate() const { return fs; }
private:
    template <typename T> void render (juce::AudioBuffer<T>&, bool bypassed); void timerCallback() override; void run() override; void syncParams (bool audioThread) noexcept; void rebuildDsp();
    struct Bank { ParamSet* set; std::vector<juce::RangedAudioParameter*> p; std::vector<float> seen; }; std::vector<Bank> banks; juce::AudioParameterBool* bypass = nullptr; double fs = 48000; ChannelStrip dsp; Reverb reverb; StereoDelay delay; LookaheadLimiter limiter; DelayLine dry[2]; BypassFader byp; double gR = 0, gD = 0, gL = 1; int chans = 2; std::vector<double> kL, kR, bL, bR; std::vector<float> capL, capR;
    std::atomic<bool> capturing { false }; std::atomic<int> captured { 0 }; juce::CriticalSection lock; juce::String trackName; std::vector<juce::String> notes; enum class Task { none, analyse, build, measure } task = Task::none; std::shared_ptr<AudioData> audio; std::vector<float> pendingStrip; std::atomic<bool> done { false }; uint32_t measuredVersion = 0; int idleTicks = 0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Processor)
};
}
