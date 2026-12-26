#include "MixProcessor.h"

namespace fcm::plug
{
/** VST3 offers 31 extra stereo inputs for live tracks. Audio Unit hosts would show them as 31 side-chains without being able to route them, so the AU stays plain stereo. */
juce::AudioProcessor::BusesProperties MixProcessor::buses()
{
    auto b = BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true).withOutput ("Output", juce::AudioChannelSet::stereo(), true);
    const auto exe = juce::File::getSpecialLocation (juce::File::hostApplicationPath).getFileName(); // other DAWs offer one side-chain at most, and some misread the rest: they use FIVE CLICK MIX Send
    if (juce::PluginHostType::getPluginLoadedAs() != wrapperType_AudioUnit && (exe.containsIgnoreCase ("reaper") || exe.startsWith ("FcmMix"))) for (int i = 1; i <= app::kLivePairs; ++i) b = b.withInput ("Track " + juce::String (i), juce::AudioChannelSet::stereo(), true); return b;
}
MixProcessor::MixProcessor() : AudioProcessor (buses())
{
    controller.daw = bridge.get();
    addParameter (bypass = new juce::AudioParameterBool ({ "bypass", 1 }, "Bypass", false)); addParameter (output = new juce::AudioParameterFloat ({ "output", 1 }, "Mix Output", juce::NormalisableRange<float> (-60, 12, 0.1f), 0, juce::AudioParameterFloatAttributes().withLabel ("dB")));
    controller.onLatencyChanged = [this] { latencyChanged(); };
    controller.onStateChanged = [this] { updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true)); }; // the DAW then knows its project needs saving
}
MixProcessor::~MixProcessor() { controller.onStateChanged = nullptr; controller.onLatencyChanged = nullptr; }
/** Your own plug-ins can add delay: the DAW is told the new total and compensates. */
void MixProcessor::latencyChanged() { const int own = MixEngine::latencyAt (fs), l = juce::jlimit (0, (int) (8 * fs), std::abs (controller.session->sampleRate - fs) < 0.5 ? juce::jmax (own, controller.latency()) : own); delay = l; setLatencySamples (l); }
bool MixProcessor::isBusesLayoutSupported (const BusesLayout& l) const { for (int i = 1; i < l.inputBuses.size(); ++i) if (! l.inputBuses[i].isDisabled() && l.inputBuses[i] != juce::AudioChannelSet::stereo()) return false; const auto o = l.getMainOutputChannelSet(); return o == l.getMainInputChannelSet() && (o == juce::AudioChannelSet::mono() || o == juce::AudioChannelSet::stereo()); }
void MixProcessor::prepareToPlay (double rate, int block)
{
    fs = rate; L.assign ((size_t) juce::jmax (block, 4096), 0.0f); R = L; inL.assign (4096, 0.0f); inR = inL; bridge->prepare (rate); controller.hostPrepare (rate); latencyChanged(); delayNow = delay; for (auto* q : { dry, raw }) for (int c = 0; c < 2; ++c) { q[c].prepare ((int) (8 * rate) + 1); q[c].setDelay (delayNow); q[c].clear(); } gain = dbToGain (output->get()); wet = bypass->get() ? 0 : 1;
}
void MixProcessor::process (juce::AudioBuffer<float>& b, bool bypassed)
{
    juce::ScopedNoDenormals nd; const int total = b.getNumSamples(), ch = juce::jmin (2, getMainBusNumOutputChannels(), b.getNumChannels()); if (ch < 1 || L.empty()) return;
    if (const int l = delay.load(); l != delayNow) { delayNow = l; for (auto* q : { dry, raw }) for (int c = 0; c < 2; ++c) q[c].setDelay (l); }
    // an offline bounce started while the project is still loading waits for the tracks instead of rendering silence
    if (isNonRealtime() && ! juce::MessageManager::existsAndIsCurrentThread()) for (int i = 0; i < 1200 && (controller.hostStateLoading() || controller.insertsLoading()); ++i) juce::Thread::sleep (50);
    bool playing = false, has = false; double sec = 0; if (auto* ph = getPlayHead()) if (const auto p = ph->getPosition()) { if (const auto t = p->getBpm()) controller.transport->bpm = *t; playing = p->getIsPlaying() || p->getIsRecording(); if (const auto t = p->getTimeInSamples()) { sec = (double) *t / fs; has = true; } else if (const auto s = p->getTimeInSeconds()) { sec = *s; has = true; } }
    const float* live[64] {}; bool any = false; if (controller.hasLiveInputs.load()) for (int i = 1; i < juce::jmin (32, getBusCount (true)); ++i) if (const auto* q = getBus (true, i); q->isEnabled()) { const int at = getChannelIndexInProcessBlockBuffer (true, i, 0); if (at + 1 < b.getNumChannels()) { live[2 * i] = b.getReadPointer (at); live[2 * i + 1] = b.getReadPointer (at + 1); any = true; } }
    const double tg = dbToGain (output->get()), tw = bypassed || bypass->get() ? 0 : 1, ag = 1 - std::exp (-1 / (0.01 * fs));
    for (int o = 0; o < total;)
    {
        const int n = juce::jmin (total - o, (int) L.size(), 4096); const float* now[64]; for (int c = 0; c < 64; ++c) now[c] = live[c] ? live[c] + o : nullptr; const auto at = (int64_t) std::llround ((sec + o / fs) * fs); const bool roll = playing && has; const bool sent = controller.hasLiveInputs.load() && ! any && bridge->fetch (now, n, at, roll); { const float* il = b.getReadPointer (0, o); const float* ir = ch > 1 ? b.getReadPointer (1, o) : il; const double to = bridge->input (il, ir, n, at, roll) ? 0 : 1; for (int i = 0; i < n; ++i) { open += juce::jlimit (-0.005, 0.005, to - open); if (open < 1) for (int c = 0; c < ch; ++c) b.getWritePointer (c, o)[i] *= (float) open; } }
        controller.hostProcess (L.data(), R.data(), n, playing, has, sec + o / fs, (any || sent) ? now : nullptr); float* x = b.getWritePointer (0, o); float* y = ch > 1 ? b.getWritePointer (1, o) : nullptr;
        for (int i = 0; i < n; ++i) { gain += ag * (tg - gain); wet += ag * (tw - wet); const float g = (float) (gain * wet); double ul = 0, ur = 0; if (any || sent) { for (int c = 2; c < 64; c += 2) if (now[c]) { ul += now[c][i]; ur += now[c + 1][i]; } } ul = raw[0].process (ul) * (1 - wet); ur = raw[1].process (ur) * (1 - wet); // bypass lets you compare with the unmixed tracks
            if (y) { x[i] = (float) (dry[0].process (x[i]) + ul) + g * L[(size_t) i]; y[i] = (float) (dry[1].process (y[i]) + ur) + g * R[(size_t) i]; } else x[i] = (float) dry[0].process (x[i]) + g * 0.5f * (L[(size_t) i] + R[(size_t) i]); }
        o += n;
    }
}
void MixProcessor::getStateInformation (juce::MemoryBlock& d) { juce::XmlElement x ("FiveClickMix"); x.setAttribute ("version", 1); x.setAttribute ("bypass", bypass->get()); x.setAttribute ("output", output->get()); x.setAttribute ("width", width); x.setAttribute ("height", height); x.setAttribute ("sends", juce::JSON::toString (bridge->state(), true)); x.setAttribute ("session", controller.hostState()); copyXmlToBinary (x, d); }
void MixProcessor::setStateInformation (const void* d, int n)
{
    auto x = getXmlFromBinary (d, n); if (! x || ! x->hasTagName ("FiveClickMix")) return; *bypass = x->getBoolAttribute ("bypass"); *output = (float) x->getDoubleAttribute ("output"); width = juce::jlimit (1060, 4000, x->getIntAttribute ("width", 1280)); height = juce::jlimit (740, 3000, x->getIntAttribute ("height", 820)); if (x->hasAttribute ("sends")) bridge->setState (juce::JSON::parse (x->getStringAttribute ("sends")));
    if (x->getStringAttribute ("session").isNotEmpty()) controller.setHostState (x->getStringAttribute ("session"));
}
juce::AudioProcessorEditor* MixProcessor::createEditor() { return new MixEditor (*this); }

MixEditor::MixEditor (MixProcessor& p) : AudioProcessorEditor (p), proc (p) { setLookAndFeel (&theme); const int w = p.width, h = p.height; view = std::make_unique<app::MainView> (p.controller); addAndMakeVisible (*view); view->sendLookAndFeelChange(); setResizable (true, true); setResizeLimits (1060, 740, 4000, 3000); setSize (w, h); }
MixEditor::~MixEditor() { view.reset(); setLookAndFeel (nullptr); }
void MixEditor::resized() { if (view) view->setBounds (getLocalBounds()); proc.width = getWidth(); proc.height = getHeight(); }
}
