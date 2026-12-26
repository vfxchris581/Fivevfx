// FIVE CLICK MIX — hosts the user's own VST3 plug-ins in the mixer's insert slots
#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "../engine/Session.h"

namespace fcm::host
{
/** Tempo handed to hosted plug-ins (the DAW's, when running as a plug-in). */
struct Transport { std::atomic<double> bpm { 120 }; };

class HostedPlugin : public InsertProcessor, private juce::AudioProcessorListener
{
public:
    HostedPlugin (std::unique_ptr<juce::AudioPluginInstance>, juce::PluginDescription, std::shared_ptr<Transport>, bool offline); ~HostedPlugin() override;
    void prepare (double sampleRate, int maxBlock) override; double rate() const noexcept override { return fs; } int latency() const noexcept override { return lat; } void reset() override;
    void process (double* L, double* R, int n, int64_t songPos, bool playing) noexcept override;
    std::shared_ptr<InsertProcessor> offlineTwin() override { return twin; } std::string save() override; std::string displayName() const override { return desc.name.toStdString(); }

    const ControlMap* controls() const override { return map.get(); } std::vector<int> unnamedKnobs() const override; std::vector<ControlMap::Band> learned() const override; void learn (std::vector<ControlMap::Band>) override; void readNames(); juce::String knobNames() const { return names; } void setControl (int i, float v) override; float getControl (int i) const override; void enable (bool b) override { on = b; } bool enabled() const override { return on; } std::vector<float> allControls() const override; void setAllControls (const std::vector<float>&) override;
    /** Message thread, after the five steps: the audible plug-in gets what was worked out on the copy. */
    void takeFromTwin() { if (twin) { setAllControls (twin->allControls()); on = twin->on.load(); } }
    /** Message thread, before a render: creates the copy if needed and gives it the current settings. */
    juce::String updateTwin(); bool latencyChanged() const { return inst->getLatencySamples() != lat; } void refresh() { prepare (fs, block); }
    void openWindow(); void closeWindow(); bool isMono() const { return ins == 1 || outs == 1; } juce::AudioPluginInstance& instance() { return *inst; }
    /** Message thread: restarts a plug-in whose output went bad (some never recover by themselves). */
    void heal() { if (bad.exchange (false)) { const int n = block; block = 0; prepare (fs, n); } }
    const juce::PluginDescription desc; std::atomic<bool> bad { false }; std::atomic<bool> on { true }; std::atomic<juce::uint32> edits { 0 };
private:
    struct Head : juce::AudioPlayHead { std::atomic<int64_t> pos { 0 }; std::atomic<bool> playing { false }; double fs = 48000; std::shared_ptr<Transport> tr; juce::Optional<PositionInfo> getPosition() const override; };
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {} void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) override { ++edits; } void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override { if (d.programChanged || d.nonParameterStateChanged) ++edits; }
    std::shared_ptr<const ControlMap> map; juce::String names; // all knob names: plug-ins such as Helix publish knobs while they run
    class Window; std::unique_ptr<juce::AudioPluginInstance> inst; std::unique_ptr<Window> window; std::shared_ptr<HostedPlugin> twin; const bool offline; Head head; juce::SpinLock lock; juce::AudioBuffer<float> buf; juce::MidiBuffer midi; DelayLine dry[2]; double fs = 0, wet = 1; int block = 256, lat = 0, outs = 2, ins = 2;
};

/** Installed plug-ins, found by file name only: nothing is loaded until it is chosen, so a broken plug-in elsewhere on the computer cannot hurt. */
juce::StringArray installedPlugins();
/** What a file contains (loads it). Shell files hold several plug-ins. */
std::vector<juce::PluginDescription> typesIn (const juce::String& file, juce::String& error);
std::shared_ptr<HostedPlugin> create (const juce::PluginDescription&, double sampleRate, std::shared_ptr<Transport>, juce::String& error, bool offline = false);
/** From InsertProcessor::save(). automatic: refuses a plug-in that took the program down the last time it was loaded. */
std::shared_ptr<HostedPlugin> restore (const std::string& saved, double sampleRate, std::shared_ptr<Transport>, juce::String& error, bool automatic);
juce::String savedName (const std::string& saved);
juce::File hostFolder();
/** Works out which knob does what, from names and displayed values. Message thread. */
ControlMap readControls (juce::AudioPluginInstance&);
}
