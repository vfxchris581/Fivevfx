#include "SendProcessor.h"

namespace fcm::plug
{
using namespace ui;
SendProcessor::SendProcessor() : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true).withOutput ("Output", juce::AudioChannelSet::stereo(), true)), id (juce::Uuid().toString()) { addParameter (on = new juce::AudioParameterBool ({ "on", 1 }, "Send to mix", true)); startTimerHz (10); }
SendProcessor::~SendProcessor() { stopTimer(); w.release(); }
void SendProcessor::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals nd; const int ch = juce::jmin (2, b.getNumChannels(), getMainBusNumOutputChannels()); if (ch < 1) return; bool playing = false; int64_t pos = 0; if (auto* ph = getPlayHead()) if (const auto p = ph->getPosition()) { if (const auto t = p->getTimeInSamples()) { pos = *t; playing = p->getIsPlaying() || p->getIsRecording(); } else if (const auto s = p->getTimeInSeconds()) { pos = (int64_t) std::llround (*s * fs); playing = p->getIsPlaying() || p->getIsRecording(); } }
    w.process (b.getWritePointer (0), ch > 1 ? b.getWritePointer (1) : nullptr, b.getNumSamples(), pos, playing, on->get(), fs);
}
juce::String SendProcessor::trackName() const { const juce::ScopedLock l (lock); return custom.isNotEmpty() ? custom : host.isNotEmpty() ? host : "Track " + juce::String (juce::jmax (1, w.index() + 1)); }
void SendProcessor::updateTrackProperties (const TrackProperties& p) { const juce::ScopedLock l (lock); if (p.name.has_value()) host = *p.name; }
/** Message thread, 10 Hz: takes a lane once the DAW really uses this instance (not while it only scans) and keeps name and identity published. */
void SendProcessor::timerCallback() { if (! w.lane()) { if (! prepared) return; full = ! w.claim(); if (full) return; w.lane()->active = 1; } publish(); }
void SendProcessor::publish()
{
    auto* l = w.lane(); if (! l) return; trackName().copyToUTF8 (l->name, sizeof l->name); juce::String want; { const juce::ScopedLock k (lock); want = id; } if (juce::String (juce::CharPointer_UTF8 (l->id)) == want) return;
    bool taken = false; for (auto& o : hub::get().lanes) taken |= &o != l && o.owner.load() != 0 && juce::String (juce::CharPointer_UTF8 (o.id)) == want; // a copied Send carries its original's identity; an undo in the DAW briefly has both
    if (taken) { const auto now = juce::Time::getMillisecondCounter(); if (clash == 0) clash = juce::jmax<juce::uint32> (1, now); if (now - clash < 2500) return; const juce::ScopedLock k (lock); id = want = juce::Uuid().toString(); } clash = 0; want.copyToUTF8 (l->id, sizeof l->id);
}
juce::String SendProcessor::status() const { if (full) return "All 31 connections are in use. This track plays normally."; if (! on->get()) return "Off. This track plays normally."; if (! prepared || ! w.lane()) return "Waiting for the DAW"; auto& h = hub::get(); if (h.mix.load() == 0) return "Add FIVE CLICK MIX to the main output. Until then this track plays normally."; if (h.connected.load() == 0) return "Disconnected in FIVE CLICK MIX. This track plays normally."; return w.handedOver() ? "Connected. Mixed in FIVE CLICK MIX." : "FIVE CLICK MIX is switched off. This track plays normally."; }
void SendProcessor::getStateInformation (juce::MemoryBlock& d) { juce::XmlElement x ("FiveClickMixSend"); const juce::ScopedLock l (lock); x.setAttribute ("id", id); x.setAttribute ("name", custom); x.setAttribute ("on", on->get()); copyXmlToBinary (x, d); }
void SendProcessor::setStateInformation (const void* d, int n) { auto x = getXmlFromBinary (d, n); if (! x || ! x->hasTagName ("FiveClickMixSend")) return; { const juce::ScopedLock l (lock); if (x->getStringAttribute ("id").isNotEmpty()) id = x->getStringAttribute ("id"); custom = x->getStringAttribute ("name"); } *on = x->getBoolAttribute ("on", true); }

class SendEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit SendEditor (SendProcessor& p) : AudioProcessorEditor (p), proc (p), att (*p.on, on)
    {
        setLookAndFeel (&theme); name.setText (p.trackName(), false); name.setFont (font (15)); name.setTitle ("Track name"); name.onFocusLost = name.onReturnKey = [this] { if (name.getText().trim() != proc.trackName()) proc.setCustomName (name.getText().trim()); }; addAndMakeVisible (name); on.setButtonText ("Send this track to the mix"); addAndMakeVisible (on); setSize (380, 170); startTimerHz (8);
    }
    ~SendEditor() override { setLookAndFeel (nullptr); }
    void resized() override { auto r = getLocalBounds().reduced (14); r.removeFromTop (30); name.setBounds (r.removeFromTop (30)); r.removeFromTop (8); on.setBounds (r.removeFromTop (26)); }
    void paint (juce::Graphics& g) override { g.fillAll (col::bg); auto r = getLocalBounds().reduced (14); g.setColour (col::accent); g.setFont (font (15, true)); g.drawText ("FIVE CLICK MIX  SEND", r.removeFromTop (22), juce::Justification::centredLeft); auto s = r.removeFromBottom (38); g.setColour (proc.working() ? col::good : col::line.brighter (0.3f)); g.fillEllipse ((float) s.getX(), (float) s.getCentreY() - 5, 10, 10); g.setColour (proc.working() ? col::text : col::dim); g.setFont (font (13)); g.drawFittedText (proc.status(), s.withTrimmedLeft (20), juce::Justification::centredLeft, 2); }
private:
    void timerCallback() override { if (! name.hasKeyboardFocus (true) && name.getText() != proc.trackName()) name.setText (proc.trackName(), false); repaint(); }
    SendProcessor& proc; Theme theme; juce::TextEditor name; juce::ToggleButton on; juce::ButtonParameterAttachment att;
};
juce::AudioProcessorEditor* SendProcessor::createEditor() { return new SendEditor (*this); }
}
