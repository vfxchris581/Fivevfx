#include "Editor.h"
using namespace fcm::ui;

namespace fcm::plug
{
struct Target : ParamTarget
{
    Target (Processor& p, ParamSet& s) : proc (p), set_ (s) {} const ParamSet& params() const override { return set_; } void begin (int i) override { if (auto* q = proc.parameter (set_, i)) q->beginChangeGesture(); } void end (int i) override { if (auto* q = proc.parameter (set_, i)) q->endChangeGesture(); }
    void set (int i, float v) override { v = set_.layout()[(size_t) i].clamp (v); if (auto* q = proc.parameter (set_, i)) q->setValueNotifyingHost (q->convertTo0to1 (v)); set_.set (i, v); } Processor& proc; ParamSet& set_;
};
Editor::Editor (Processor& p) : AudioProcessorEditor (p), proc (p)
{
    setLookAndFeel (&theme); std::vector<std::pair<std::unique_ptr<ParamTarget>, juce::String>> ex; ex.emplace_back (std::make_unique<Target> (p, p.ext), "Output FX"); ex.emplace_back (std::make_unique<Target> (p, p.rev), "Reverb"); ex.emplace_back (std::make_unique<Target> (p, p.dly), "Delay"); strip = std::make_unique<StripEditor> (std::make_unique<Target> (p, p.strip), p.rate(), &p.meters, col::accent, "Channel strip", std::move (ex), false); strip->graph().tap = &p.tap; addAndMakeVisible (*strip);
    title.setText ("FIVE CLICK MIX Strip", juce::dontSendNotification); title.setFont (font (16, true)); title.setColour (juce::Label::textColourId, col::accent); addAndMakeVisible (title);
    for (int r = 0; r < (int) Role::count; ++r) role.addItem (roleName ((Role) r), r + 1); role.setTitle ("Instrument"); role.onChange = [this] { if (role.getSelectedId() - 1 != (int) proc.role) proc.setRole ((Role) (role.getSelectedId() - 1)); }; for (int i = 1; i <= 5; ++i) prio.addItem ("Priority " + juce::String (i), i); prio.onChange = [this] { proc.priority = (float) prio.getSelectedId(); }; for (int d = 0; d < (int) Direction::count; ++d) dir.addItem (directionName ((Direction) d), d + 1); dir.setTitle ("Musical direction"); dir.onChange = [this] { proc.direction = (Direction) (dir.getSelectedId() - 1); }; for (int g = 0; g < 8; ++g) group.addItem ("Link group " + juce::String::charToString ((juce::juce_wchar) ('A' + g)), g + 1); group.setTooltip ("Instances in the same group see each other. Use different groups for different songs."); group.onChange = [this] { proc.linkGroup = group.getSelectedId() - 1; if (proc.link) proc.link->setGroup (proc.linkGroup); };
    listen.setTooltip ("Play the busiest part of the song, press Listen, press again to finish (up to 45 s)"); listen.onClick = [this] { proc.listening() ? proc.stopListening() : proc.startListening(); }; build.setTooltip ("Create the whole channel strip from what was heard. Undo with your DAW."); build.onClick = [this] { proc.buildStrip(); }; balance.setTooltip ("Sets levels and frequency space on every linked track that has listened"); balance.onClick = [this] { proc.balanceGroup(); }; low.setTooltip ("Zero latency for recording: saturation runs without oversampling and the output limiter is off"); low.onClick = [this] { proc.setLowLatency (low.getToggleState()); };
    info.setMultiLine (true); info.setReadOnly (true); info.setFont (font (12)); info.setColour (juce::TextEditor::backgroundColourId, col::panel); info.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack); for (juce::Component* c : std::initializer_list<juce::Component*> { &role, &prio, &dir, &group, &listen, &build, &balance, &low, &info }) addAndMakeVisible (*c); setResizable (true, true); setResizeLimits (900, 560, 2200, 1400); setSize (1120, 640); timerCallback(); startTimerHz (8);
}
Editor::~Editor() { stopTimer(); strip.reset(); setLookAndFeel (nullptr); }
void Editor::paint (juce::Graphics& g) { g.fillAll (col::bg); }
void Editor::resized()
{
    auto r = getLocalBounds().reduced (6); auto t = r.removeFromTop (30); title.setBounds (t.removeFromLeft (190)); listen.setBounds (t.removeFromLeft (110).reduced (2)); role.setBounds (t.removeFromLeft (130).reduced (2, 3)); dir.setBounds (t.removeFromLeft (124).reduced (2, 3)); prio.setBounds (t.removeFromLeft (92).reduced (2, 3)); build.setBounds (t.removeFromLeft (96).reduced (2)); low.setBounds (t.removeFromRight (118)); r.removeFromTop (3);
    auto side = r.removeFromRight (232); group.setBounds (side.removeFromTop (26).reduced (2)); balance.setBounds (side.removeFromTop (30).reduced (2)); info.setBounds (side.reduced (2)); strip->setBounds (r);
}
void Editor::timerCallback()
{
    if (! role.isPopupActive()) role.setSelectedId ((int) proc.role + 1, juce::dontSendNotification); prio.setSelectedId (juce::roundToInt (proc.priority), juce::dontSendNotification); dir.setSelectedId ((int) proc.direction + 1, juce::dontSendNotification); group.setSelectedId (proc.linkGroup + 1, juce::dontSendNotification); low.setToggleState (proc.lowLatency, juce::dontSendNotification); const bool heard = proc.analysis && ! proc.analysis->silent;
    listen.setButtonText (proc.listening() ? "Finish " + juce::String (juce::roundToInt (proc.listened() * 45)) + " s" : proc.working() ? "Thinking..." : heard ? "Listen again" : "Listen"); listen.setToggleState (proc.listening(), juce::dontSendNotification); listen.setEnabled (proc.listening() || ! proc.working()); build.setEnabled (heard && ! proc.working() && ! proc.listening());
    juce::String s ("LINKED TRACKS\n"); int n = 0, ready = 0; if (proc.link && proc.link->ok()) for (auto& q : proc.link->peers()) { ++n; ready += q.rec.analysed; s << (q.self ? "> " : "  ") << juce::String::fromUTF8 (q.rec.name) << " - " << roleName ((Role) q.rec.role) << (q.rec.analysed ? "  " + juce::String (q.rec.lufs + q.rec.outGain, 1) + " LUFS" : juce::String ("  not heard yet")) << "\n"; } else s << "  Linking unavailable (no free slot or no disk access)\n"; balance.setEnabled (ready > 1); s << "\nTHIS TRACK\n"; const auto l = proc.log(); if (l.empty()) s << "Play your song and press Listen.\n"; for (auto& x : l) s << x << "\n"; if (s != shown) { shown = s; info.setText (s, false); }
}
}
