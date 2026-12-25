#include "MainView.h"
using namespace fcm::ui;

namespace fcm::app
{
class ChannelView : public juce::Component
{
public:
    enum class Kind { track, bus, fx, master };
    ChannelView (Controller& c, std::shared_ptr<Channel> ch, Kind k) : ctl (c), chan (std::move (ch)), kind (k), fader (juce::Slider::LinearVertical, juce::Slider::TextBoxBelow), pan (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox)
    {
        track = dynamic_cast<Track*> (chan.get()); const auto nm = juce::String::fromUTF8 (chan->name.c_str()); fader.setRange (-90, 12, 0.1); fader.setSkewFactorFromMidPoint (-12); fader.setDoubleClickReturnValue (true, 0); fader.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack); fader.setColour (juce::Slider::textBoxTextColourId, col::dim); fader.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 60, 15); fader.setTitle (nm + " fader"); fader.textFromValueFunction = [narrow = kind != Kind::track] (double v) { const auto t = formatValue (mp::layout()[mp::fader], (float) v); return narrow ? t.upToFirstOccurrenceOf (" ", false, false) : t; }; bind (fader, mp::fader, "Fader"); addAndMakeVisible (fader);
        if (kind != Kind::master) { pan.setRange (-100, 100, 1); pan.setDoubleClickReturnValue (true, 0); pan.setTitle (nm + " pan"); pan.setPopupDisplayEnabled (true, true, nullptr); pan.textFromValueFunction = [] (double v) { return formatValue (mp::layout()[mp::pan], (float) v); }; bind (pan, mp::pan, "Pan"); addAndMakeVisible (pan); }
        name.setText (nm, juce::dontSendNotification); name.setJustificationType (juce::Justification::centred); name.setFont (font (12.5f, true)); name.setMinimumHorizontalScale (0.7f); name.setTooltip (nm); if (track) { name.setEditable (false, true); name.onTextChange = [this] { ctl.rename (chan->id, name.getText()); }; } name.addMouseListener (this, false); addAndMakeVisible (name);
        auto tog = [this] (juce::TextButton& b, int id, juce::Colour on, const char* tip) { b.setClickingTogglesState (true); b.setColour (juce::TextButton::buttonOnColourId, on); b.setTooltip (tip); b.onClick = [this, &b, id] { ctl.edit (id == mp::mute ? "Mute" : "Solo"); chan->mix.set (id, b.getToggleState() ? 1.0f : 0.0f); }; addAndMakeVisible (b); }; tog (mute, mp::mute, col::bad, "Mute"); if (kind == Kind::track || kind == Kind::bus) tog (solo, mp::solo, col::accent, "Solo");
        if (kind == Kind::track)
        {
            phase.setClickingTogglesState (true); phase.setTooltip ("Invert polarity"); phase.setColour (juce::TextButton::buttonOnColourId, col::blue); phase.onClick = [this] { ctl.edit ("Polarity"); chan->strip.set (sp::phase, phase.getToggleState() ? 1.0f : 0.0f); }; addAndMakeVisible (phase); lock.setClickingTogglesState (true); lock.setTooltip ("Keep: automatic mixing will not change this track"); lock.setColour (juce::TextButton::buttonOnColourId, col::good); lock.onClick = [this] { ctl.edit ("Keep track"); track->locked = lock.getToggleState(); }; addAndMakeVisible (lock);
            for (int r = 0; r < (int) Role::count; ++r) role.addItem (roleName ((Role) r), r + 1); role.setTooltip (juce::String::fromUTF8 (track->roleReason.c_str())); role.setTitle (nm + " instrument"); role.onChange = [this] { const auto r = (Role) (role.getSelectedId() - 1); if (r != track->role) juce::MessageManager::callAsync ([&c = ctl, id = chan->id, r] { c.setRole (id, r); }); }; addAndMakeVisible (role);
            for (int p = 1; p <= 5; ++p) prio.addItem ("Priority " + juce::String (p), p); prio.setTooltip ("How important this part is to the mix (3 = normal). Used the next time you press Mix."); prio.onChange = [this] { const auto p = (float) prio.getSelectedId(); if (std::abs (p - track->priority) > 0.01f) { ctl.edit ("Priority"); track->priority = p; } }; addAndMakeVisible (prio);
            for (auto* s : { &rev, &dly }) { s->setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag); s->setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0); s->setRange (-60, 6, 0.1); s->setSkewFactorFromMidPoint (-18); s->setPopupDisplayEnabled (true, true, nullptr); s->setDoubleClickReturnValue (true, -60); s->setColour (juce::Slider::rotarySliderFillColourId, col::blue); addAndMakeVisible (*s); } rev.setTooltip ("Reverb send"); dly.setTooltip ("Delay send"); bind (rev, mp::sendRev, "Reverb send"); bind (dly, mp::sendDly, "Delay send"); for (auto* s : { &rev, &dly }) s->textFromValueFunction = [] (double v) { return formatValue (mp::layout()[mp::sendRev], (float) v); };
        }
        refresh(); fader.updateText();
    }
    ~ChannelView() override { name.removeMouseListener (this); }
    juce::Colour colour() const { return track ? busColour (track->bus) : kind == Kind::bus ? busColour (static_cast<Bus&> (*chan).kind) : kind == Kind::master ? col::accent : col::blue; }
    void refresh()
    {
        const auto& m = chan->mix; auto put = [] (juce::Slider& s, float v) { if (! s.isMouseButtonDown()) s.setValue (v, juce::dontSendNotification); }; put (fader, m.get (mp::fader)); put (pan, m.get (mp::pan)); mute.setToggleState (m.on (mp::mute), juce::dontSendNotification); solo.setToggleState (m.on (mp::solo), juce::dontSendNotification);
        if (track) { put (rev, m.get (mp::sendRev)); put (dly, m.get (mp::sendDly)); phase.setToggleState (chan->strip.on (sp::phase), juce::dontSendNotification); lock.setToggleState (track->locked, juce::dontSendNotification); if (! role.isPopupActive()) role.setSelectedId ((int) track->role + 1, juce::dontSendNotification); if (! prio.isPopupActive()) prio.setSelectedId (juce::roundToInt (track->priority), juce::dontSendNotification); }
        if (kind == Kind::master) { ml.feed (ctl.engine->masterL.exchange (0)); mr.feed (ctl.engine->masterR.exchange (0)); const float g = ctl.engine->limiterGr.exchange (0); gr = juce::jmax (g, gr * 0.85f); } else { ml.feed (chan->postPeakL.exchange (0)); mr.feed (chan->postPeakR.exchange (0)); gr = juce::jmax (chan->meters.compGr.load(), gr * 0.85f); } const bool sel = ctl.selectedId == chan->id; if (sel != selected) { selected = sel; repaint(); } repaint (meter); }
    void mouseDown (const juce::MouseEvent& e) override { ctl.select (chan->id); if (e.mods.isPopupMenu() && track) menu(); }
    void menu()
    {
        juce::PopupMenu m, b; for (int i = 0; i < (int) BusKind::count; ++i) b.addItem (100 + i, busName ((BusKind) i), true, (int) track->bus == i); m.addSubMenu ("Send to bus", b); m.addItem (1, "Move left"); m.addItem (2, "Move right"); m.addSeparator(); m.addItem (3, "Remove track");
        m.showMenuAsync ({}, [&c = ctl, id = chan->id] (int r) { if (r >= 100) c.setBus (id, (BusKind) (r - 100)); else if (r == 1) c.moveTrack (id, -1); else if (r == 2) c.moveTrack (id, 1); else if (r == 3) c.removeTrack (id); });
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (5); r.removeFromTop (4); name.setBounds (r.removeFromTop (20)); if (track) { role.setBounds (r.removeFromTop (21).reduced (0, 1)); prio.setBounds (r.removeFromTop (21).reduced (0, 1)); auto s = r.removeFromTop (juce::jmin (34, getHeight() / 9)); rev.setBounds (s.removeFromLeft (s.getWidth() / 2)); dly.setBounds (s); } r.removeFromTop (2);
        if (kind != Kind::master) pan.setBounds (r.removeFromTop (juce::jmin (38, getHeight() / 8))); auto b = r.removeFromTop (20); if (track) { const int w = b.getWidth() / 4; mute.setBounds (b.removeFromLeft (w).reduced (1, 0)); solo.setBounds (b.removeFromLeft (w).reduced (1, 0)); phase.setBounds (b.removeFromLeft (w).reduced (1, 0)); lock.setBounds (b.reduced (1, 0)); } else if (kind == Kind::bus) { mute.setBounds (b.removeFromLeft (b.getWidth() / 2).reduced (1, 0)); solo.setBounds (b.reduced (1, 0)); } else mute.setBounds (b.reduced (1, 0));
        r.removeFromTop (4); auto mt = r.withTrimmedBottom (16); meter = mt.removeFromRight (30); fader.setBounds (r.withTrimmedRight (30));
    }
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (1.5f); g.setColour (selected ? col::panelHi : col::panel); g.fillRoundedRectangle (r, 5); g.setColour (colour()); g.fillRoundedRectangle (r.withHeight (4), 2); if (selected) { g.setColour (colour()); g.drawRoundedRectangle (r, 5, 1.5f); }
        auto m = meter.toFloat(); drawMeter (g, m.removeFromLeft (8), ml.level, ml.hold); m.removeFromLeft (2); drawMeter (g, m.removeFromLeft (8), mr.level, mr.hold); m.removeFromLeft (3); auto q = m.removeFromLeft (5); g.setColour (juce::Colours::black.withAlpha (0.6f)); g.fillRect (q); g.setColour (col::accent); g.fillRect (q.withHeight (q.getHeight() * juce::jlimit (0.0f, 1.0f, gr / 18)));
    }
private:
    void bind (juce::Slider& s, int id, const char* label) { s.onDragStart = [this, label] { ctl.edit (label); }; s.onValueChange = [this, &s, id] { chan->mix.set (id, (float) s.getValue()); }; s.addMouseListener (this, false); }
    Controller& ctl; std::shared_ptr<Channel> chan; Track* track = nullptr; Kind kind; juce::Slider fader, pan, rev, dly; juce::Label name; juce::TextButton mute { "M" }, solo { "S" }, phase { juce::String::fromUTF8 ("\xc3\x98") }, lock { "K" }; juce::ComboBox role, prio; MeterState ml, mr; float gr = 0; bool selected = false; juce::Rectangle<int> meter;
};

MixerView::MixerView (Controller& c) : ctl (c) { view.setViewedComponent (&holder, false); view.setScrollBarsShown (false, true); view.setScrollBarThickness (10); addAndMakeVisible (view); addAndMakeVisible (fixed); }
MixerView::~MixerView() = default;
void MixerView::rebuild()
{
    const auto pos = view.getViewPosition(); tracks.clear(); buses.clear(); auto& s = *ctl.session; for (auto& t : s.tracks) holder.addAndMakeVisible (tracks.add (new ChannelView (ctl, t, ChannelView::Kind::track))); for (auto& b : s.buses) if (b->used) fixed.addAndMakeVisible (buses.add (new ChannelView (ctl, b, ChannelView::Kind::bus)));
    if (! s.tracks.empty()) { fixed.addAndMakeVisible (buses.add (new ChannelView (ctl, s.reverbReturn, ChannelView::Kind::fx))); fixed.addAndMakeVisible (buses.add (new ChannelView (ctl, s.delayReturn, ChannelView::Kind::fx))); } fixed.addAndMakeVisible (buses.add (new ChannelView (ctl, s.master, ChannelView::Kind::master))); resized(); view.setViewPosition (pos);
}
void MixerView::resized() { auto r = getLocalBounds(); const int bw = 74, fw = juce::jmin (buses.size() * bw + 6, r.getWidth() * 62 / 100); auto f = r.removeFromRight (fw); fixed.setBounds (f); const int w = buses.isEmpty() ? bw : juce::jmin (bw, (fw - 6) / buses.size()); for (int i = 0; i < buses.size(); ++i) buses[i]->setBounds (6 + i * w, 0, w, f.getHeight() - 10); view.setBounds (r); const int tw = 96; holder.setSize (tracks.size() * tw, r.getHeight() - 10); for (int i = 0; i < tracks.size(); ++i) tracks[i]->setBounds (i * tw, 0, tw, r.getHeight() - 10); }
void MixerView::refresh() { for (auto* t : tracks) t->refresh(); for (auto* b : buses) b->refresh(); }
}
