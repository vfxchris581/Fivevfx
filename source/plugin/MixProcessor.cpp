#include "MixProcessor.h"

namespace fcm::plug
{
MixProcessor::MixProcessor() : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true).withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    addParameter (bypass = new juce::AudioParameterBool ({ "bypass", 1 }, "Bypass", false)); addParameter (output = new juce::AudioParameterFloat ({ "output", 1 }, "Mix Output", juce::NormalisableRange<float> (-60, 12, 0.1f), 0, juce::AudioParameterFloatAttributes().withLabel ("dB")));
    controller.onStateChanged = [this] { updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true)); }; // the DAW then knows its project needs saving
}
MixProcessor::~MixProcessor() { controller.onStateChanged = nullptr; }
bool MixProcessor::isBusesLayoutSupported (const BusesLayout& l) const { const auto o = l.getMainOutputChannelSet(); return o == l.getMainInputChannelSet() && (o == juce::AudioChannelSet::mono() || o == juce::AudioChannelSet::stereo()); }
void MixProcessor::prepareToPlay (double rate, int block)
{
    fs = rate; L.assign ((size_t) juce::jmax (block, 4096), 0.0f); R = L; controller.hostPrepare (rate); const int lat = MixEngine::latencyAt (rate); setLatencySamples (lat); for (auto& d : dry) { d.prepare (lat + 1); d.setDelay (lat); d.clear(); } gain = dbToGain (output->get()); wet = bypass->get() ? 0 : 1;
}
void MixProcessor::process (juce::AudioBuffer<float>& b, bool bypassed)
{
    juce::ScopedNoDenormals nd; const int total = b.getNumSamples(), ch = juce::jmin (2, b.getNumChannels()); if (ch < 1 || L.empty()) return;
    // an offline bounce started while the project is still loading waits for the tracks instead of rendering silence
    if (isNonRealtime() && ! juce::MessageManager::existsAndIsCurrentThread()) for (int i = 0; i < 1200 && controller.hostStateLoading(); ++i) juce::Thread::sleep (50);
    bool playing = false, has = false; double sec = 0; if (auto* ph = getPlayHead()) if (const auto p = ph->getPosition()) { playing = p->getIsPlaying() || p->getIsRecording(); if (const auto t = p->getTimeInSamples()) { sec = (double) *t / fs; has = true; } else if (const auto s = p->getTimeInSeconds()) { sec = *s; has = true; } }
    const double tg = dbToGain (output->get()), tw = bypassed || bypass->get() ? 0 : 1, ag = 1 - std::exp (-1 / (0.01 * fs));
    for (int o = 0; o < total;)
    {
        const int n = juce::jmin (total - o, (int) L.size(), 4096); controller.hostProcess (L.data(), R.data(), n, playing, has, sec + o / fs); float* x = b.getWritePointer (0, o); float* y = ch > 1 ? b.getWritePointer (1, o) : nullptr;
        for (int i = 0; i < n; ++i) { gain += ag * (tg - gain); wet += ag * (tw - wet); const float g = (float) (gain * wet); if (y) { x[i] = (float) dry[0].process (x[i]) + g * L[(size_t) i]; y[i] = (float) dry[1].process (y[i]) + g * R[(size_t) i]; } else x[i] = (float) dry[0].process (x[i]) + g * 0.5f * (L[(size_t) i] + R[(size_t) i]); }
        o += n;
    }
}
void MixProcessor::getStateInformation (juce::MemoryBlock& d) { juce::XmlElement x ("FiveClickMix"); x.setAttribute ("version", 1); x.setAttribute ("bypass", bypass->get()); x.setAttribute ("output", output->get()); x.setAttribute ("width", width); x.setAttribute ("height", height); x.setAttribute ("session", controller.hostState()); copyXmlToBinary (x, d); }
void MixProcessor::setStateInformation (const void* d, int n)
{
    auto x = getXmlFromBinary (d, n); if (! x || ! x->hasTagName ("FiveClickMix")) return; *bypass = x->getBoolAttribute ("bypass"); *output = (float) x->getDoubleAttribute ("output"); width = juce::jlimit (1060, 4000, x->getIntAttribute ("width", 1280)); height = juce::jlimit (740, 3000, x->getIntAttribute ("height", 820)); if (x->getStringAttribute ("session").isNotEmpty()) controller.setHostState (x->getStringAttribute ("session"));
}
juce::AudioProcessorEditor* MixProcessor::createEditor() { return new MixEditor (*this); }

MixEditor::MixEditor (MixProcessor& p) : AudioProcessorEditor (p), proc (p) { setLookAndFeel (&theme); const int w = p.width, h = p.height; view = std::make_unique<app::MainView> (p.controller); addAndMakeVisible (*view); view->sendLookAndFeelChange(); setResizable (true, true); setResizeLimits (1060, 740, 4000, 3000); setSize (w, h); }
MixEditor::~MixEditor() { view.reset(); setLookAndFeel (nullptr); }
void MixEditor::resized() { if (view) view->setBounds (getLocalBounds()); proc.width = getWidth(); proc.height = getHeight(); }
}
