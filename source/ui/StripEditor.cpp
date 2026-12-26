#include "StripEditor.h"
#include "../analysis/Fft.h"
#include "../shared/AudioIO.h"

namespace fcm::ui
{
// ------------------------------------------------------------------ ParamControl
ParamControl::ParamControl (ParamTarget& t, int i, juce::String l) : target (t), pid (i), name (std::move (l)) { build(); startTimerHz (20); }
ParamControl::~ParamControl() { stopTimer(); }
void ParamControl::rebind (int n) { if (n == pid) return; pid = n; editing = false; build(); }
void ParamControl::build()
{
    knob.reset(); toggle.reset(); combo.reset(); const auto& p = target.params().layout()[(size_t) pid]; if (name.isEmpty()) name = p.name; shown = -1e9f;
    if (p.kind == PKind::toggle) { toggle = std::make_unique<juce::ToggleButton> (name); toggle->onClick = [this] { target.click (pid, toggle->getToggleState() ? 1.0f : 0.0f); }; addAndMakeVisible (*toggle); }
    else if (p.kind == PKind::choice) { combo = std::make_unique<juce::ComboBox>(); for (int k = 0; k < (int) p.choices.size(); ++k) combo->addItem (p.choices[(size_t) k], k + 1); combo->onChange = [this] { target.click (pid, (float) combo->getSelectedId() - 1); }; combo->setTitle (name); addAndMakeVisible (*combo); }
    else
    {
        knob = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow); auto* k = knob.get(); const ParamInfo* info = &p;
        juce::NormalisableRange<double> r (p.min, p.max, [info] (double, double, double x) { return (double) info->fromNorm ((float) x); }, [info] (double, double, double v) { return (double) info->toNorm ((float) v); }); k->setNormalisableRange (r); k->textFromValueFunction = [info] (double v) { return formatValue (*info, (float) v); };
        k->valueFromTextFunction = [info] (const juce::String& s) { double v = s.getDoubleValue(); if (s.containsIgnoreCase ("k")) v *= 1000; return v; }; k->setDoubleClickReturnValue (true, p.def); k->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack); k->setColour (juce::Slider::textBoxTextColourId, col::dim); k->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 72, 15); k->setTitle (juce::String (p.section) + " " + name); k->setTooltip (juce::String (p.section) + ": " + p.name + " (double-click resets, Shift/Ctrl-drag is finer)");
        k->onDragStart = [this] { editing = true; target.begin (pid); }; k->onDragEnd = [this] { target.end (pid); editing = false; }; k->onValueChange = [this] { const float v = (float) knob->getValue(); if (editing) target.set (pid, v); else if (std::abs (v - shown) > 1e-6f) target.click (pid, v); shown = v; }; addAndMakeVisible (*k); k->updateText();
    }
    refresh (true); resized();
}
void ParamControl::refresh (bool force)
{
    const float v = target.params().get (pid); if (! force && (editing || juce::approximatelyEqual (v, shown))) return; shown = v; if (knob) knob->setValue (v, juce::dontSendNotification); if (toggle) toggle->setToggleState (v > 0.5f, juce::dontSendNotification); if (combo) combo->setSelectedId ((int) v + 1, juce::dontSendNotification);
}
void ParamControl::timerCallback() { if (isShowing()) refresh (false); }
void ParamControl::resized() { auto r = getLocalBounds(); if (knob) { r.removeFromTop (14); knob->setBounds (r); } if (toggle) toggle->setBounds (r.withSizeKeepingCentre (r.getWidth(), 20)); if (combo) { r.removeFromTop (14); combo->setBounds (r.withSizeKeepingCentre (r.getWidth(), 22)); } }
void ParamControl::paint (juce::Graphics& g) { if (toggle) return; g.setColour (col::dim); g.setFont (font (11)); g.drawFittedText (name, getLocalBounds().removeFromTop (14), juce::Justification::centred, 1); }

// ------------------------------------------------------------------ EqGraph
EqGraph::EqGraph (ParamTarget& t, double sr) : fs (sr), target (t) { setTooltip ("Drag a point: frequency and gain. Mouse wheel: width. Double-click: reset the band."); startTimerHz (24); }
float EqGraph::xOf (double f) const { return (float) (std::log (f / 20) / std::log (1000.0)) * (float) getWidth(); }
double EqGraph::fOf (float x) const { return 20 * std::pow (1000.0, juce::jlimit (0.0, 1.0, (double) x / getWidth())); }
float EqGraph::yOf (double db) const { return (float) (0.5 - db / 40) * (float) getHeight(); }
double EqGraph::dbOf (float y) const { return (0.5 - (double) y / getHeight()) * 40; }
int EqGraph::hit (juce::Point<float> p) const { const auto& s = target.params(); int best = -1; float bd = 18; for (int b = 0; b < kEqBands; ++b) { const float d = p.getDistanceFrom ({ xOf (s.get (sp::eq (b, sp::eFreq))), yOf (s.get (sp::eq (b, sp::eGain))) }); if (d < bd) { bd = d; best = b; } } return best; }
void EqGraph::mouseDown (const juce::MouseEvent& e) { drag = hit (e.position); if (drag < 0) return; selected = drag; if (onSelect) onSelect (drag); target.begin (sp::eq (drag, sp::eFreq)); target.begin (sp::eq (drag, sp::eGain)); repaint(); }
void EqGraph::mouseDrag (const juce::MouseEvent& e) { if (drag < 0) return; target.set (sp::eq (drag, sp::eFreq), (float) fOf (e.position.x)); target.set (sp::eq (drag, sp::eGain), (float) dbOf (e.position.y)); }
void EqGraph::mouseUp (const juce::MouseEvent&) { if (drag < 0) return; target.end (sp::eq (drag, sp::eFreq)); target.end (sp::eq (drag, sp::eGain)); drag = -1; }
void EqGraph::mouseDoubleClick (const juce::MouseEvent& e) { const int b = hit (e.position); if (b < 0) return; for (auto f : { sp::eGain, sp::eFreq, sp::eQ }) target.click (sp::eq (b, f), target.params().layout()[(size_t) sp::eq (b, f)].def); }
void EqGraph::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) { int b = hit (e.position); if (b < 0) b = selected; const int id = sp::eq (b, sp::eQ); target.click (id, target.params().get (id) * std::pow (2.0f, w.deltaY * 1.5f)); }
void EqGraph::timerCallback()
{
    if (! isShowing()) return; const auto v = target.params().version(); bool dirty = v != seen; seen = v;
    if (tap)
    {
        constexpr int N = 4096; static const Fft fft (N); float t[N]; tap->copy (t, N); fb.resize (N); for (int i = 0; i < N; ++i) fb[(size_t) i] = t[i] * (0.5 - 0.5 * std::cos (kTwoPi * i / N)); fft.forward (fb); const int W = 160; if (spec.size() != (size_t) W) spec.assign (W, -100); bool alive = false;
        for (int k = 0; k < W; ++k) { const double f0 = 20 * std::pow (1000.0, (double) k / W), f1 = 20 * std::pow (1000.0, (k + 1.0) / W); const int a = juce::jmax (1, (int) (f0 * N / fs)), b = juce::jlimit (a + 1, N / 2, (int) std::ceil (f1 * N / fs)); double e = 0; for (int q = a; q < b; ++q) e += std::norm (fb[(size_t) q]); const float d = (float) (10 * std::log10 (e / (b - a) * (f1 - f0) * 5.3 / N / fs + 1e-14)) + 6; auto& s = spec[(size_t) k]; s = d > s ? s + (d - s) * 0.6f : juce::jmax (d, s - 1.8f); alive |= s > -90; } dirty |= alive;
    }
    if (dirty) repaint();
}
void EqGraph::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat(); g.setColour (juce::Colour (0xff101216)); g.fillRoundedRectangle (r, 5); g.reduceClipRegion (getLocalBounds()); g.setFont (font (10));
    for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 }) { g.setColour (col::line.withAlpha (0.55f)); g.drawVerticalLine ((int) xOf (f), 0, r.getHeight()); g.setColour (col::dim.withAlpha (0.8f)); g.drawText (f >= 1000 ? juce::String (f / 1000) + "k" : juce::String (f), (int) xOf (f) + 3, getHeight() - 14, 40, 12, juce::Justification::left); }
    for (int d = -12; d <= 12; d += 6) { g.setColour (d ? col::line.withAlpha (0.45f) : col::line.brighter (0.2f)); g.drawHorizontalLine ((int) yOf (d), 0, r.getWidth()); if (d) { g.setColour (col::dim.withAlpha (0.8f)); g.drawText ((d > 0 ? "+" : "") + juce::String (d), getWidth() - 28, (int) yOf (d) - 6, 24, 12, juce::Justification::right); } }
    auto sy = [&] (float db) { return juce::jmap (db, -90.0f, 0.0f, r.getHeight(), 4.0f); };
    if (! spec.empty()) { juce::Path p; p.startNewSubPath (0, r.getHeight()); for (size_t k = 0; k < spec.size(); ++k) p.lineTo ((float) k / (float) spec.size() * r.getWidth(), sy (spec[k])); p.lineTo (r.getWidth(), r.getHeight()); p.closeSubPath(); g.setColour (col::blue.withAlpha (0.22f)); g.fillPath (p); }
    const auto& s = target.params(); const bool on = s.on (sp::eqOn); std::vector<double> tot ((size_t) getWidth() / 2 + 1, 0.0);
    auto addCurve = [&] (const BiquadCoefs& c, std::vector<double>& t) { for (size_t i = 0; i < t.size(); ++i) t[i] += biquadMagDb (c, fs, juce::jmin (fOf ((float) i * 2), fs * 0.499)); };
    for (int b = 0; b < kEqBands; ++b)
    {
        const auto c = designMatched ((EqType) (int) s.get (sp::eq (b, sp::eType)), fs, s.get (sp::eq (b, sp::eFreq)), s.get (sp::eq (b, sp::eGain)), s.get (sp::eq (b, sp::eQ))); if (s.on (sp::eq (b, sp::eOn))) addCurve (c, tot);
        if (s.on (sp::eq (b, sp::eDynOn)) && s.on (sp::eq (b, sp::eOn))) { std::vector<double> t (tot.size(), 0.0); addCurve (designMatched ((EqType) (int) s.get (sp::eq (b, sp::eType)), fs, s.get (sp::eq (b, sp::eFreq)), s.get (sp::eq (b, sp::eGain)) + s.get (sp::eq (b, sp::eDynRange)), s.get (sp::eq (b, sp::eQ))), t); juce::Path p; for (size_t i = 0; i < t.size(); ++i) { const juce::Point<float> q ((float) i * 2, yOf (t[i])); if (i) p.lineTo (q); else p.startNewSubPath (q); } g.setColour (col::good.withAlpha (0.55f)); const float ds[] = { 4, 3 }; juce::Path dp; juce::PathStrokeType (1.2f).createDashedStroke (dp, p, ds, 2); g.fillPath (dp); }
    }
    if (s.on (sp::hpOn)) for (double q : s.on (sp::hpSlope) ? std::vector<double> { 0.541, 1.307 } : std::vector<double> { 0.7071 }) addCurve (designMatchedHighPass (fs, s.get (sp::hpFreq), q), tot); if (s.on (sp::lpOn)) addCurve (designMatchedLowPass (fs, s.get (sp::lpFreq), 0.7071), tot);
    juce::Path p; for (size_t i = 0; i < tot.size(); ++i) { const juce::Point<float> q ((float) i * 2, yOf (juce::jlimit (-40.0, 24.0, tot[i]))); if (i) p.lineTo (q); else p.startNewSubPath (q); } const auto ac = on ? col::accent : col::dim; auto fill = p; fill.lineTo (r.getWidth(), yOf (0)); fill.lineTo (0, yOf (0)); fill.closeSubPath(); g.setColour (ac.withAlpha (0.13f)); g.fillPath (fill); g.setColour (ac); g.strokePath (p, juce::PathStrokeType (2));
    for (int b = 0; b < kEqBands; ++b) { const juce::Point<float> c (xOf (s.get (sp::eq (b, sp::eFreq))), yOf (s.get (sp::eq (b, sp::eGain)))); const bool act = s.on (sp::eq (b, sp::eOn)); const float rad = b == selected ? 10.0f : 8.0f; g.setColour (act ? (b == selected ? col::accent : col::panelHi.brighter (0.25f)) : col::panel); g.fillEllipse (juce::Rectangle<float> (rad * 2, rad * 2).withCentre (c)); g.setColour (b == selected ? juce::Colours::black : col::text); g.setFont (font (11, true)); g.drawText (juce::String (b + 1), juce::Rectangle<float> (20, 14).withCentre (c), juce::Justification::centred); }
}

// ------------------------------------------------------------------ Module panel
class StripEditor::Module : public juce::Component
{
public:
    Module (ParamTarget& pt, juce::String t, std::vector<int> ids, std::function<float()> gr) : title (std::move (t)), meter (std::move (gr))
    {
        setName (title);
        const auto& l = pt.params().layout(); onId = -1; const bool strip = &l == &sp::layout(); for (int i : ids) { if (onId < 0 && l[(size_t) i].kind == PKind::toggle && i == ids.front()) { onId = i; sw = std::make_unique<ParamControl> (pt, i, title); addAndMakeVisible (*sw); continue; } addAndMakeVisible (ctl.add (new ParamControl (pt, i, ! strip ? juce::String (l[(size_t) i].id == "lim_tp" ? "dBTP" : "") : i == sp::phase ? "Invert" : i == sp::compAuto ? "Auto" : i == sp::compRms ? "RMS" : juce::String()))); }
    }
    int width() const { return juce::jmax (150, ((ctl.size() + 1) / 2) * 74 + 16) + (meter ? 14 : 0); }
    void resized() override { auto r = getLocalBounds().reduced (8, 6); if (sw) sw->setBounds (r.removeFromTop (22)); else r.removeFromTop (22); r.removeFromTop (4); if (meter) r.removeFromRight (14); const int cols = juce::jmax (1, (ctl.size() + 1) / 2), w = r.getWidth() / cols, h = juce::jmin (92, r.getHeight() / 2); for (int i = 0; i < ctl.size(); ++i) ctl[i]->setBounds (r.getX() + (i % cols) * w, r.getY() + (i / cols) * (h + 2), w - 4, h); }
    void paint (juce::Graphics& g) override { g.setColour (col::panel); g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (2), 6); if (! sw) { g.setColour (col::text); g.setFont (font (13, true)); g.drawText (title, 12, 6, getWidth() - 20, 22, juce::Justification::centredLeft); }
        if (meter) { auto r = getLocalBounds().reduced (8).removeFromRight (7).withTrimmedTop (30).toFloat(); g.setColour (juce::Colours::black.withAlpha (0.6f)); g.fillRoundedRectangle (r, 2); g.setColour (col::accent); g.fillRect (r.withHeight (r.getHeight() * juce::jlimit (0.0f, 1.0f, val / 18))); } }
    void tick() { if (! meter) return; const float v = juce::jmax (meter(), val * 0.8f); if (std::abs (v - val) > 0.05f) { val = v; repaint(); } }
private: juce::String title; std::function<float()> meter; float val = 0; int onId; std::unique_ptr<ParamControl> sw; juce::OwnedArray<ParamControl> ctl;
};

// ------------------------------------------------------------------ StripEditor
juce::File StripEditor::presetDir() { auto d = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile (
   #if JUCE_MAC
    "Application Support/"
   #endif
    "FIVE CLICK MIX/Strip Presets"); d.createDirectory(); return d; }

class StripEditor::Cover : public juce::Component
{
public:
    Cover (int w, Guest q) : which (w), g (std::move (q))
    {
        addAndMakeVisible (open); open.setButtonText ("Open " + g.name); open.onClick = [this] { if (g.open) g.open(); }; if (! g.active) { addAndMakeVisible (insist); insist.setButtonText ("Use mine, I'll set it"); insist.onClick = [this] { if (g.insist) { auto f = g.insist; juce::MessageManager::callAsync (f); } }; }
    }
    void paint (juce::Graphics& c) override
    {
        auto r = getLocalBounds().toFloat(); c.setColour (g.active ? col::panel : juce::Colour (0xff3a2a12)); c.fillRoundedRectangle (r, 5); c.setColour (col::accent); c.drawRoundedRectangle (r.reduced (0.5f), 5, 1); auto t = getLocalBounds().reduced (12, 8); if (g.active) t.removeFromBottom (36); else t.removeFromRight (which ? 0 : 330); const juce::String tool = which ? "compressor" : "EQ";
        if (g.active) { c.setColour (col::accent); c.setFont (font (12, true)); c.drawText (which ? "YOUR COMPRESSOR" : "YOUR EQ", t.removeFromTop (18), juce::Justification::centredLeft); c.setColour (col::text); c.setFont (font (18, true)); c.drawFittedText (g.name, t.removeFromTop (26), juce::Justification::centredLeft, 1); t.removeFromTop (4); c.setColour (col::dim); c.setFont (font (13)); c.drawFittedText (g.text, t, juce::Justification::topLeft, 8); }
        else { c.setColour (col::text); c.setFont (font (12.5f)); c.drawFittedText ("The built-in " + tool + " is still working. " + g.name + ": " + g.text, t, juce::Justification::centredLeft, which ? 7 : 3); }
    }
    void resized() override { auto r = getLocalBounds().reduced (10, 8); if (g.active) { open.setBounds (r.removeFromBottom (30).removeFromLeft (juce::jmin (r.getWidth(), 260))); return; } if (which) { auto b = r.removeFromBottom (28); open.setBounds (b.removeFromLeft (b.getWidth() / 2).reduced (2, 0)); insist.setBounds (b.reduced (2, 0)); } else { insist.setBounds (r.removeFromRight (150).withSizeKeepingCentre (150, 28)); r.removeFromRight (6); open.setBounds (r.removeFromRight (160).withSizeKeepingCentre (160, 28)); } }
    const int which; const Guest g; juce::TextButton open, insist;
};
void StripEditor::setGuest (int w, const Guest& q)
{
    if (cover[w] ? cover[w]->g == q : q.name.isEmpty()) return; cover[w].reset(); if (q.name.isNotEmpty()) { cover[w] = std::make_unique<Cover> (w, q); if (w) holder.addAndMakeVisible (*cover[w]); else addAndMakeVisible (*cover[w]); } const bool shown = ! (cover[0] && cover[0]->g.active); eq->setVisible (shown); for (auto* c : bandCtl) c->setVisible (shown); for (auto* b : bandBtn) b->setVisible (shown); io[0]->setVisible (shown); resized();
}
StripEditor::StripEditor (std::unique_ptr<ParamTarget> t, double fs, StripMeters* m, juce::Colour a, juce::String ti, std::vector<std::pair<std::unique_ptr<ParamTarget>, juce::String>> ex, bool exFirst) : target (std::move (t)), extra (std::move (ex)), meters (m), accent (a), title (std::move (ti))
{
    eq = std::make_unique<EqGraph> (*target, fs); addAndMakeVisible (*eq); eq->onSelect = [this] (int b) { selectBand (b); }; for (auto f : { sp::eOn, sp::eType, sp::eRoute, sp::eFreq, sp::eGain, sp::eQ, sp::eDynOn, sp::eDynThr, sp::eDynRange, sp::eDynAtt, sp::eDynRel }) { static const char* n[] = { "Band on", "Type", "Freq", "Gain", "Q", "Channel", "Dynamic", "Threshold", "Range", "Attack", "Release" }; addAndMakeVisible (bandCtl.add (new ParamControl (*target, sp::eq (0, f), n[f]))); }
    for (int b = 0; b < kEqBands; ++b) { auto* q = bandBtn.add (new juce::TextButton (juce::String (b + 1))); q->setClickingTogglesState (false); q->onClick = [this, b] { eq->selected = b; selectBand (b); }; addAndMakeVisible (q); } selectBand (0); eqOn = std::make_unique<juce::ToggleButton>(); addAndMakeVisible (io.add (new ParamControl (*target, sp::eqOn, "EQ")));
    using I = std::vector<int>; auto range = [] (int x, int y) { I v; for (int i = x; i <= y; ++i) v.push_back (i); return v; }; auto gr = [this] (std::atomic<float> StripMeters::* f) { return meters ? std::function<float()> ([this, f] { return (meters->*f).load(); }) : std::function<float()>(); };
    auto add = [this] (const char* n, I ids, std::function<float()> g) { holder.addAndMakeVisible (modules.add (new Module (*target, n, std::move (ids), std::move (g)))); };
    auto addExtras = [this] { for (auto& x : extra) { std::vector<int> v; for (int i = 0; i < x.first->params().size(); ++i) v.push_back (i); holder.addAndMakeVisible (modules.add (new Module (*x.first, x.second, v, {}))); } }; if (exFirst) addExtras();
    add ("Input", { sp::trim, sp::phase, sp::outGain }, {}); add ("High-pass", range (sp::hpOn, sp::hpSlope), {}); add ("Low-pass", range (sp::lpOn, sp::lpFreq), {}); add ("Gate", range (sp::gateOn, sp::gateScHp), gr (&StripMeters::gateGr)); add ("Compressor", range (sp::compOn, sp::compMix), gr (&StripMeters::compGr)); add ("Multiband", range (sp::mbOn, sp::mbGainH), meters ? std::function<float()> ([this] { return juce::jmax (meters->mbGr[0].load(), meters->mbGr[1].load(), meters->mbGr[2].load()); }) : std::function<float()>()); add ("De-esser", range (sp::deOn, sp::deRange), gr (&StripMeters::deGr)); add ("Transient", range (sp::trOn, sp::trSustain), {}); add ("Exciter", range (sp::exOn, sp::exAmount), {}); add ("Saturation", range (sp::satOn, sp::satMix), {}); add ("Clipper", range (sp::clipOn, sp::clipSoft), gr (&StripMeters::clipGr)); add ("Ducker", range (sp::duckOn, sp::duckRel), gr (&StripMeters::duckGr)); add ("Stereo image", range (sp::imgOn, sp::imgMonoBelow), {});
    if (! exFirst) addExtras();
    view.setViewedComponent (&holder, false); view.setScrollBarsShown (false, true); view.setScrollBarThickness (9); addAndMakeVisible (view); presets.onClick = [this] { presetMenu(); }; addAndMakeVisible (presets); startTimerHz (24);
}
StripEditor::~StripEditor() { stopTimer(); }
void StripEditor::selectBand (int b) { static const sp::EqField f[] = { sp::eOn, sp::eType, sp::eRoute, sp::eFreq, sp::eGain, sp::eQ, sp::eDynOn, sp::eDynThr, sp::eDynRange, sp::eDynAtt, sp::eDynRel }; for (int i = 0; i < bandCtl.size(); ++i) bandCtl[i]->rebind (sp::eq (b, f[i])); for (int i = 0; i < bandBtn.size(); ++i) bandBtn[i]->setToggleState (i == b, juce::dontSendNotification); eq->repaint(); }
void StripEditor::timerCallback() { if (isShowing()) for (auto* m : modules) m->tick(); }
void StripEditor::paint (juce::Graphics& g) { g.fillAll (col::bg); g.setColour (accent); g.fillRect (8, 9, 4, 18); g.setColour (col::text); g.setFont (font (15, true)); g.drawText (title, 18, 6, 300, 24, juce::Justification::centredLeft); }
void StripEditor::resized()
{
    auto r = getLocalBounds().reduced (6); auto h = r.removeFromTop (26); presets.setBounds (h.removeFromRight (84).reduced (0, 1)); h.removeFromRight (8); io[0]->setBounds (h.removeFromRight (70)); r.removeFromTop (4); auto mod = r.removeFromBottom (juce::jlimit (176, 230, r.getHeight() * 50 / 100)); view.setBounds (mod); int x = 0; for (auto* m : modules) { m->setBounds (x, 0, m->width(), mod.getHeight() - 10); x += m->width() + 4; } holder.setSize (x, mod.getHeight() - 10); r.removeFromBottom (4);
    auto side = r.removeFromRight (juce::jlimit (380, 460, r.getWidth() * 38 / 100)); eq->setBounds (r.withTrimmedRight (6)); auto bb = side.removeFromTop (22); const int bw = bb.getWidth() / kEqBands; for (auto* b : bandBtn) b->setBounds (bb.removeFromLeft (bw).reduced (1, 0)); side.removeFromTop (3);
    auto row = side.removeFromTop (38); const int w4 = side.getWidth() / 4; for (int i : { 0, 1, 2, 6 }) bandCtl[i]->setBounds (row.removeFromLeft (w4).reduced (2, 0)); side.removeFromTop (3); row = side.removeFromTop (juce::jmin (96, side.getHeight())); const int w7 = side.getWidth() / 7; for (int i : { 3, 4, 5, 7, 8, 9, 10 }) bandCtl[i]->setBounds (row.removeFromLeft (w7).reduced (1, 0));
    if (cover[0]) { const auto all = eq->getBounds().withRight (getWidth() - 6); cover[0]->setBounds (cover[0]->g.active ? all : all.withHeight (56)); cover[0]->toFront (false); } if (cover[1]) for (auto* m : modules) if (m->getName() == "Compressor") { cover[1]->setBounds (m->getBounds()); cover[1]->toFront (false); }
}
void StripEditor::loadPreset (const juce::var& v) { ParamSet p (sp::layout()); varToParams (v, p); target->begin (-1); for (int i = 0; i < p.size(); ++i) if (i != sp::phase && i != sp::trim) target->set (i, p.get (i)); target->end (-1); }
void StripEditor::presetMenu()
{
    juce::PopupMenu m; m.addItem (1, "Save strip as preset..."); m.addItem (2, "Copy strip"); m.addItem (3, "Paste strip", juce::SystemClipboard::getTextFromClipboard().contains ("comp_ratio")); m.addItem (4, "Reset strip"); m.addSeparator(); auto files = presetDir().findChildFiles (juce::File::findFiles, false, "*.fcmstrip"); files.sort(); for (int i = 0; i < files.size(); ++i) m.addItem (100 + i, files[i].getFileNameWithoutExtension()); if (files.isEmpty()) m.addItem (99, "(no saved presets yet)", false);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presets), [safe = juce::Component::SafePointer<StripEditor> (this), files] (int r) { if (! safe || r == 0) return; auto& e = *safe; if (r == 1) { e.chooser = std::make_unique<juce::FileChooser> ("Save strip preset", presetDir().getChildFile ("My strip.fcmstrip"), "*.fcmstrip"); e.chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [safe] (const juce::FileChooser& c) { if (safe && c.getResult() != juce::File()) c.getResult().withFileExtension ("fcmstrip").replaceWithText (juce::JSON::toString (paramsToVar (safe->target->params()))); }); }
        else if (r == 2) juce::SystemClipboard::copyTextToClipboard (juce::JSON::toString (paramsToVar (e.target->params()))); else if (r == 3) e.loadPreset (juce::JSON::parse (juce::SystemClipboard::getTextFromClipboard())); else if (r == 4) e.loadPreset (juce::var()); else if (r >= 100) e.loadPreset (juce::JSON::parse (files[r - 100].loadFileAsString())); });
}
}
