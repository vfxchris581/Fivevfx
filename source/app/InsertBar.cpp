#include "InsertBar.h"

namespace fcm::app
{
using namespace ui;
static bool settable (int role) { return role == replacesEq || role == replacesComp; }
static const char* roleText[insertRoleCount] = { "Adds to the built-in tools", "Replaces the built-in EQ", "Replaces the built-in compressor", "Replaces the built-in de-esser", "Replaces the built-in gate", "Replaces the built-in saturation" };
static const char* roleTag[insertRoleCount] = { "", "EQ", "COMP", "DE-ESS", "GATE", "SAT" };

class InsertBar::Slot : public juce::Component, public juce::SettableTooltipClient
{
public:
    Slot (InsertBar& b, int i) : bar (b), index (i) { setRepaintsOnMouseActivity (true); setWantsKeyboardFocus (false); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (2, 2); auto* s = bar.slot (index); auto p = s ? std::dynamic_pointer_cast<host::HostedPlugin> (s->proc) : nullptr; const bool lost = s && ! p && ! s->saved.empty(), hot = isMouseOver();
        if (! p && ! lost) { g.setColour (hot ? col::panelHi : col::bg); g.fillRoundedRectangle (r, 5); g.setColour (hot ? col::accent : col::line); g.drawRoundedRectangle (r.reduced (0.5f), 5, 1); g.setColour (hot ? col::text : col::dim); g.setFont (font (12.5f)); g.drawText ("+ Add plugin", r, juce::Justification::centred); return; }
        const bool on = p && p->on; g.setColour (hot ? col::panelHi.brighter (0.08f) : col::panelHi); g.fillRoundedRectangle (r, 5); auto led = r.withWidth (24); g.setColour (lost ? col::bad : on ? col::accent : col::line.brighter (0.2f)); g.fillEllipse (led.withSizeKeepingCentre (9, 9)); auto more = r.withLeft (r.getRight() - 24); g.setColour (col::dim); juce::Path t; t.addTriangle (more.getCentreX() - 4, more.getCentreY() - 2, more.getCentreX() + 4, more.getCentreY() - 2, more.getCentreX(), more.getCentreY() + 3); g.fillPath (t);
        auto m = r.withTrimmedLeft (24).withTrimmedRight (24); const juce::String tag = roleTag[s->role]; if (tag.isNotEmpty() && m.getWidth() > 90) { auto q = m.removeFromRight (tag.length() > 4 ? 42.0f : 34.0f); g.setColour (col::blue); g.setFont (font (10, true)); g.drawText (tag, q, juce::Justification::centredRight); }
        g.setColour (on ? col::text : col::dim); g.setFont (font (12.5f, true)); g.drawText (p ? p->desc.name : host::savedName (s->saved), m, juce::Justification::centredLeft, true);
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! contains (e.getPosition()) || bar.ctl.busy()) return; auto* s = bar.slot (index); if (! s) return; auto p = std::dynamic_pointer_cast<host::HostedPlugin> (s->proc);
        if (! p && s->saved.empty()) bar.pick (index); else if (e.mods.isPopupMenu() || e.x > getWidth() - 26 || ! p) bar.menu (index); else if (e.x < 26) { p->on = ! p->on; bar.ctl.dirty = true; repaint(); } else p->openWindow();
    }
    InsertBar& bar; const int index;
};

class Picker : public juce::Component, private juce::ListBoxModel, private juce::TextEditor::Listener
{
public:
    Picker (juce::StringArray f, std::function<void (juce::String)> c) : files (std::move (f)), done (std::move (c))
    {
        search.setTextToShowWhenEmpty ("Search your VST3 plugins", col::dim); search.setFont (font (14)); search.addListener (this); addAndMakeVisible (search); list.setModel (this); list.setRowHeight (28); list.setColour (juce::ListBox::backgroundColourId, col::bg); addAndMakeVisible (list); note.setFont (font (12.5f)); note.setColour (juce::Label::textColourId, col::dim); note.setJustificationType (juce::Justification::centred); addChildComponent (note); setSize (340, 380); filter();
    }
    void resized() override { auto r = getLocalBounds().reduced (6); search.setBounds (r.removeFromTop (30)); r.removeFromTop (6); list.setBounds (r); note.setBounds (r.reduced (16)); }
private:
    static juce::String nameOf (const juce::String& f) { return juce::File::createFileWithoutCheckingPath (f).getFileNameWithoutExtension(); }
    void filter() { shown.clear(); juce::StringArray w; w.addTokens (search.getText(), " ", ""); for (auto& f : files) { bool ok = true; if (f == "Built-in") { shown.add (f); continue; } for (auto& x : w) ok &= nameOf (f).containsIgnoreCase (x); if (ok) shown.add (f); } note.setText (files.isEmpty() ? "No VST3 plugins were found in this computer's VST3 folders." : "Nothing matches.", juce::dontSendNotification); note.setVisible (shown.isEmpty()); list.setVisible (! shown.isEmpty()); list.updateContent(); list.repaint(); }
    void textEditorTextChanged (juce::TextEditor&) override { filter(); } void textEditorReturnKeyPressed (juce::TextEditor&) override { if (shown.size() > 0) done (shown[0]); }
    int getNumRows() override { return shown.size(); } void listBoxItemClicked (int r, const juce::MouseEvent&) override { if (juce::isPositiveAndBelow (r, shown.size())) done (shown[r]); }
    void paintListBoxItem (int r, juce::Graphics& g, int w, int h, bool) override { if (r % 2) g.fillAll (col::panel); g.setColour (col::text); g.setFont (font (13.5f)); g.drawText (nameOf (shown[r]), 10, 0, w - 20, h, juce::Justification::centredLeft, true); }
    juce::StringArray files, shown; std::function<void (juce::String)> done; juce::TextEditor search; juce::ListBox list; juce::Label note;
};

InsertBar::InsertBar (Controller& c) : ctl (c) { for (int i = 0; i < kInserts; ++i) addAndMakeVisible (slots.add (new Slot (*this, i))); setTitle ("Plugin slots"); }
InsertBar::~InsertBar() { if (box) box->dismiss(); }
InsertSlot* InsertBar::slot (int i) const { auto c = ctl.channel (id); return c ? &c->inserts[(size_t) i] : nullptr; }
void InsertBar::show (int c) { if (c != id && box) box->dismiss(); id = c; refresh(); }
void InsertBar::refresh()
{
    for (auto* s : slots) { auto* q = slot (s->index); s->setTooltip (! q || (! q->proc && q->saved.empty()) ? juce::String ("Load one of your own VST3 plugins into this channel, after the built-in strip and before the fader") : q->proc ? juce::String (roleText[q->role]) + (! settable (q->role) ? "" : ! q->automatic ? ", set by you" : q->ready ? ", set by FIVE CLICK MIX" : ". Press Build to have FIVE CLICK MIX set it") + ". Click to open it, the dot to switch it on or off, the arrow for more." : juce::String ("Not loaded. Its settings are kept. Click for options.")); s->repaint(); }
}
void InsertBar::paint (juce::Graphics& g) { g.setColour (col::dim); g.setFont (font (12, true)); g.drawText ("YOUR PLUGINS", getLocalBounds().removeFromLeft (96).withTrimmedLeft (6), juce::Justification::centredLeft); }
void InsertBar::resized() { auto r = getLocalBounds(); r.removeFromLeft (96); const int w = r.getWidth() / kInserts; for (auto* s : slots) s->setBounds (r.removeFromLeft (w)); }
juce::CallOutBox* choosePlugin (juce::Component& target, juce::LookAndFeel& lf, Controller& ctl, bool offerBuiltIn, std::function<void (const juce::PluginDescription*)> done)
{
    static const juce::String builtIn ("Built-in"); auto files = host::installedPlugins(); if (offerBuiltIn) files.insert (0, builtIn); juce::Component::SafePointer<juce::Component> at (&target); auto shown = std::make_shared<juce::Component::SafePointer<juce::CallOutBox>>(); auto* c = &ctl; auto* look = &lf;
    auto p = std::make_unique<Picker> (files, [=] (juce::String f) { juce::MessageManager::callAsync ([=] {
        if (! at) return; if (*shown) (*shown)->dismiss(); if (f == builtIn) { done (nullptr); return; } juce::String err; juce::MouseCursor::showWaitCursor(); auto types = host::typesIn (f, err); juce::MouseCursor::hideWaitCursor(); if (types.empty()) { if (c->onMessage) c->onMessage (juce::File::createFileWithoutCheckingPath (f).getFileNameWithoutExtension(), err); return; }
        if (types.size() == 1) { done (&types[0]); return; }
        juce::PopupMenu m; m.setLookAndFeel (look); m.addSectionHeader ("This file holds several plugins"); for (size_t k = 0; k < types.size(); ++k) m.addItem ((int) k + 1, types[k].name); m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (at.getComponent()), [=] (int r) { if (at && r > 0) done (&types[(size_t) r - 1]); }); }); });
    p->setLookAndFeel (look); juce::Component* parent = target.findParentComponentOfClass<juce::AudioProcessorEditor>(); if (! parent) parent = target.getTopLevelComponent(); auto& b = juce::CallOutBox::launchAsynchronously (std::move (p), parent->getLocalArea (&target, target.getLocalBounds()), parent); b.setLookAndFeel (look); *shown = &b; return &b;
}
void InsertBar::pick (int i) { if (! slot (i)) return; juce::Component::SafePointer<InsertBar> me (this); box = choosePlugin (*slots[i], getLookAndFeel(), ctl, false, [me, i] (const juce::PluginDescription* d) { if (me && d) me->add (i, *d); }); }
void InsertBar::add (int i, const juce::PluginDescription& d)
{
    juce::MouseCursor::showWaitCursor(); const auto err = ctl.addInsert (id, i, d); juce::MouseCursor::hideWaitCursor(); if (err.isNotEmpty()) { if (ctl.onMessage) ctl.onMessage (d.name, err); return; } askRole (i);
}
void InsertBar::askRole (int i)
{
    auto* s = slot (i); if (! s) return; juce::PopupMenu m; m.setLookAndFeel (&getLookAndFeel()); m.addSectionHeader ("What does it do here?"); for (int r = 0; r < insertRoleCount; ++r) m.addItem (r + 1, roleText[r], true, s->role == r); const int ch = id; juce::Component::SafePointer<InsertBar> me (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (slots[i]), [me, i, ch] (int r) { if (! me) return; if (r > 0) me->ctl.setInsertRole (ch, i, r - 1); if (auto c = me->ctl.channel (ch)) if (auto p = std::dynamic_pointer_cast<host::HostedPlugin> (c->inserts[(size_t) i].proc)) p->openWindow(); });
}
void InsertBar::menu (int i)
{
    auto* s = slot (i); if (! s) return; auto p = std::dynamic_pointer_cast<host::HostedPlugin> (s->proc); juce::PopupMenu m, roles; m.setLookAndFeel (&getLookAndFeel()); auto& c = ctl; const int ch = id; juce::Component::SafePointer<InsertBar> me (this);
    if (p) { m.addItem ("Open", [p] { p->openWindow(); }); m.addItem (p->on ? "Switch off" : "Switch on", [p, me] { p->on = ! p->on; if (me) { me->ctl.dirty = true; me->refresh(); } }); for (int r = 0; r < insertRoleCount; ++r) roles.addItem (roleText[r], true, s->role == r, [&c, ch, i, r] { c.setInsertRole (ch, i, r); }); m.addSubMenu ("Its job", roles); if (settable (s->role)) { m.addItem ("FIVE CLICK MIX sets its knobs", true, s->automatic, [&c, ch, i] { c.setInsertAutomatic (ch, i, true); }); m.addItem ("I set its knobs", true, ! s->automatic, [&c, ch, i] { c.setInsertAutomatic (ch, i, false); }); } }
    else m.addItem ("Try loading it again", [&c, ch, i] { c.reloadInsert (ch, i); });
    m.addSeparator(); m.addItem ("Move left", i > 0, false, [&c, ch, i] { c.moveInsert (ch, i, i - 1); }); m.addItem ("Move right", i < kInserts - 1, false, [&c, ch, i] { c.moveInsert (ch, i, i + 1); });
    if (p && dynamic_cast<Track*> (ctl.channel (id).get())) m.addItem ("Copy to every track", [&c, ch, i] { c.copyInsertToTracks (ch, i); });
    m.addSeparator(); m.addItem ("Replace...", [me, i] { if (me) me->pick (i); }); m.addItem ("Remove", [&c, ch, i] { c.removeInsert (ch, i); }); m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (slots[i]));
}
}
