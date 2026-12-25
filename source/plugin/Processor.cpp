#include "Editor.h"

namespace fcm::plug
{
const ParamLayout& xp::layout()
{
    static const ParamLayout l = [] { auto c = [] (const char* id, const char* n, const char* u, float a, float b, float d) { ParamInfo p; p.id = id; p.name = n; p.section = "Output FX"; p.unit = u; p.min = a; p.max = b; p.def = d; return p; }; ParamLayout v { c ("fx_rev", "Reverb Mix", "%", 0, 100, 0), c ("fx_dly", "Delay Mix", "%", 0, 100, 0), c ("fx_lim", "Limiter", "", 0, 1, 0), c ("fx_limgain", "Limiter Drive", "dB", 0, 24, 0), c ("fx_limceil", "Limiter Ceiling", "dBTP", -12, 0, -1) }; v[2].kind = PKind::toggle; return v; }();
    return l;
}

Processor::Processor() : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true).withOutput ("Output", juce::AudioChannelSet::stereo(), true).withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)), Thread ("FCM strip analysis")
{
    addParameter (bypass = new juce::AudioParameterBool ({ "bypass", 1 }, "Bypass", false));
    for (auto* s : { &strip, &rev, &dly, &ext })
    {
        Bank b; b.set = s; auto group = std::make_unique<juce::AudioProcessorParameterGroup> (s == &strip ? "strip" : s == &rev ? "reverb" : s == &dly ? "delay" : "output", s == &strip ? "Strip" : s == &rev ? "Reverb" : s == &dly ? "Delay" : "Output FX", " | ");
        for (auto& p : s->layout())
        {
            const juce::ParameterID id { p.id, 1 }; juce::String nm (p.name); if (p.section.rfind ("EQ Band", 0) != 0 && p.section != "Output FX" && ! nm.startsWithIgnoreCase (juce::String (p.section).substring (0, 4))) nm = juce::String (p.section) + " " + nm; const ParamInfo* i = &p; juce::RangedAudioParameter* q;
            if (p.kind == PKind::toggle) { auto o = std::make_unique<juce::AudioParameterBool> (id, nm, p.def > 0.5f); q = o.get(); group->addChild (std::move (o)); } else if (p.kind == PKind::choice) { juce::StringArray c; for (auto& x : p.choices) c.add (x); auto o = std::make_unique<juce::AudioParameterChoice> (id, nm, c, (int) p.def); q = o.get(); group->addChild (std::move (o)); }
            else { juce::NormalisableRange<float> r (p.min, p.max, [i] (float, float, float x) { return i->fromNorm (x); }, [i] (float, float, float v) { return i->toNorm (v); }); auto o = std::make_unique<juce::AudioParameterFloat> (id, nm, r, p.def, juce::AudioParameterFloatAttributes().withLabel (p.unit).withStringFromValueFunction ([i] (float v, int) { return ui::formatValue (*i, v); }).withValueFromStringFunction ([] (const juce::String& t) { return t.getFloatValue() * (t.containsIgnoreCase ("khz") ? 1000.0f : 1.0f); })); q = o.get(); group->addChild (std::move (o)); }
            b.p.push_back (q); b.seen.push_back (-1);
        }
        addParameterGroup (std::move (group)); banks.push_back (std::move (b));
    }
    link = std::make_unique<Link>(); startTimerHz (5);
}
Processor::~Processor() { stopTimer(); capturing = false; stopThread (20000); }
juce::RangedAudioParameter* Processor::parameter (const ParamSet& s, int i) const { for (auto& b : banks) if (b.set == &s && i >= 0) return b.p[(size_t) i]; return nullptr; }
juce::String Processor::name() const { const juce::ScopedLock l (lock); return trackName.isNotEmpty() ? trackName : juce::String (roleName (role)); }
bool Processor::isBusesLayoutSupported (const BusesLayout& l) const { const auto o = l.getMainOutputChannelSet(), i = l.getMainInputChannelSet(); if (o != i || (o != juce::AudioChannelSet::mono() && o != juce::AudioChannelSet::stereo())) return false; if (l.inputBuses.size() > 1) { const auto s = l.getChannelSet (true, 1); if (! s.isDisabled() && s != juce::AudioChannelSet::mono() && s != juce::AudioChannelSet::stereo()) return false; } return true; }

/** Host parameters -> engine values. The audio thread uses a cache so unchanged values cost one compare. */
void Processor::syncParams (bool audioThread) noexcept
{
    for (auto& b : banks) for (size_t i = 0; i < b.p.size(); ++i) { const float n = b.p[i]->getValue(); if (audioThread) { if (n >= b.seen[i] && n <= b.seen[i]) continue; b.seen[i] = n; } const auto& l = b.set->layout()[i]; b.set->set ((int) i, l.kind == PKind::choice ? std::round (n * l.max) : l.kind == PKind::toggle ? (n > 0.5f ? 1.0f : 0.0f) : l.fromNorm (n)); }
}
void Processor::prepareToPlay (double r, int) { fs = r; chans = juce::jmax (1, getMainBusNumOutputChannels()); if (capturing) stopListening(); rebuildDsp(); }
void Processor::rebuildDsp()
{
    syncParams (false); dsp.prepare (fs, chans, ! lowLatency); dsp.snap (strip); reverb.prepare (fs); delay.prepare (fs); limiter.setCeilingDb (60); limiter.prepare (fs, 2.0); limiter.reset(); const int lat = lowLatency ? 0 : dsp.latency() + limiter.getLatency(); for (auto& d : dry) { d.prepare (lat + 1); d.setDelay (lat); d.clear(); } byp.reset (fs, 0.01, ! bypass->get()); gR = gD = 0; gL = 1; for (auto* v : { &kL, &kR, &bL, &bR }) v->assign (256, 0.0); setLatencySamples (lat);
}
void Processor::setLowLatency (bool on) { if (on == lowLatency) return; suspendProcessing (true); { const juce::ScopedLock l (getCallbackLock()); lowLatency = on; rebuildDsp(); } suspendProcessing (false); }

template <typename T> void Processor::render (juce::AudioBuffer<T>& buf, bool bypassed)
{
    juce::ScopedNoDenormals nd; syncParams (true); auto io = getBusBuffer (buf, false, 0); const int n = buf.getNumSamples(), ch = juce::jmin (chans, io.getNumChannels()); if (ch < 1 || kL.empty()) return; const auto* scBus = getBusCount (true) > 1 ? getBus (true, 1) : nullptr; const bool hasKey = scBus && scBus->isEnabled() && scBus->getNumberOfChannels() > 0; juce::AudioBuffer<T> sc; if (hasKey) sc = getBusBuffer (buf, true, 1);
    if (capturing.load()) { int c = captured.load(); const int k = juce::jmin (n, (int) capL.size() - c); for (int i = 0; i < k; ++i) { capL[(size_t) (c + i)] = (float) io.getReadPointer (0)[i]; if (ch > 1) capR[(size_t) (c + i)] = (float) io.getReadPointer (1)[i]; } captured = c + k; }
    byp.setEngaged (! (bypassed || bypass->get()));
    for (int o = 0; o < n; o += 256)
    {
        const int k = juce::jmin (256, n - o); double l[256], r[256], dl[256], dr[256]; const T* il = io.getReadPointer (0, o); const T* ir = ch > 1 ? io.getReadPointer (1, o) : il; for (int i = 0; i < k; ++i) { l[i] = (double) il[i]; r[i] = (double) ir[i]; if (! std::isfinite (l[i])) l[i] = 0; if (! std::isfinite (r[i])) r[i] = 0; dl[i] = dry[0].process (l[i]); dr[i] = dry[1].process (r[i]); }
        if (hasKey) { const T* a = sc.getReadPointer (0, o); const T* b = sc.getNumChannels() > 1 ? sc.getReadPointer (1, o) : a; for (int i = 0; i < k; ++i) { kL[(size_t) i] = (double) a[i]; kR[(size_t) i] = (double) b[i]; } }
        dsp.process (l, ch > 1 ? r : nullptr, k, hasKey ? kL.data() : nullptr, hasKey ? kR.data() : nullptr, strip, &meters); if (ch == 1) std::copy (l, l + k, r);
        auto wet = [&] (auto& fx, const ParamSet& p, double tgt, double& g) { if (tgt <= 0 && g <= 0) return; std::copy (l, l + k, bL.begin()); std::copy (r, r + k, bR.begin()); fx.process (bL.data(), bR.data(), k, p); const double g0 = g; for (int i = 0; i < k; ++i) { const double w = g0 + (tgt - g0) * (i + 1) / k, d = w > 0.5 ? 2 - 2 * w : 1.0, v = w > 0.5 ? 1.0 : 2 * w; double a = bL[(size_t) i], b = bR[(size_t) i]; if (ch == 1) a = b = 0.7071 * (a + b); l[i] = l[i] * d + a * v; r[i] = r[i] * d + b * v; } g = tgt; };
        wet (delay, dly, ext.get (xp::dlyMix) * 0.01, gD); wet (reverb, rev, ext.get (xp::revMix) * 0.01, gR);
        if (! lowLatency) { const bool on = ext.on (xp::limOn); const double tg = on ? dbToGain (ext.get (xp::limGain)) : 1.0, g0 = gL; for (int i = 0; i < k; ++i) { const double g = g0 + (tg - g0) * (i + 1) / k; l[i] *= g; r[i] *= g; } gL = tg; limiter.setCeilingDb (on ? ext.get (xp::limCeil) : 60.0); limiter.process (l, r, k); atomicMax (limGr, limiter.takeGr()); }
        T* ol = io.getWritePointer (0, o); T* orr = ch > 1 ? io.getWritePointer (1, o) : nullptr; for (int i = 0; i < k; ++i) { const double w = byp.next(); ol[i] = (T) (dl[i] + w * (l[i] - dl[i])); if (orr) orr[i] = (T) (dr[i] + w * (r[i] - dr[i])); }
        float tl[256], tr[256]; for (int i = 0; i < k; ++i) { tl[i] = (float) l[i]; tr[i] = (float) r[i]; } tap.push (tl, tr, k);
    }
}
void Processor::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) { render (b, false); }
void Processor::processBlock (juce::AudioBuffer<double>& b, juce::MidiBuffer&) { render (b, false); }
void Processor::processBlockBypassed (juce::AudioBuffer<float>& b, juce::MidiBuffer&) { render (b, true); }

// ------------------------------------------------------------------ listen / build / measure
void Processor::startListening() { if (capturing || isThreadRunning()) return; const size_t n = (size_t) (fs * 45); capL.assign (n, 0.0f); capR.assign (chans > 1 ? n : 0, 0.0f); captured = 0; capturing = true; }
void Processor::stopListening() { if (! capturing.exchange (false)) return; if (! isThreadRunning()) { task = Task::analyse; startThread(); } }
void Processor::buildStrip() { if (isThreadRunning() || ! audio || ! analysis || analysis->silent) return; task = Task::build; startThread(); }
void Processor::run()
{
    if (task == Task::analyse)
    {
        wait (60); // let a block that was already running finish writing
        const size_t n = (size_t) captured.load(); std::vector<float> l (capL.begin(), capL.begin() + (std::ptrdiff_t) n), r; if (! capR.empty()) r.assign (capR.begin(), capR.begin() + (std::ptrdiff_t) n); if (r == l) r.clear(); auto a = AudioData::fromBuffers (std::move (l), std::move (r), fs); auto t = std::make_shared<TrackAnalysis> (analyseTrack (*a, 0, [this] { return threadShouldExit(); }));
        const juce::ScopedLock k (lock); audio = a; analysis = t; notes.clear(); if (t->silent) notes.push_back ("No signal heard - press play in your DAW, then Listen"); else { const auto g = classify (*t, trackName.toStdString()); if (! roleByUser) role = g.role; notes.push_back ("Heard " + juce::String ((double) n / fs, 0) + " s: " + roleName (g.role) + ", " + juce::String (juce::roundToInt (g.confidence * 100)) + " % sure"); notes.push_back (juce::String::fromUTF8 (g.reason.c_str())); }
    }
    else if (task == Task::build) { ParamSet p (sp::layout()); std::vector<std::string> why; AutoMixer::buildStrip (p, *audio, *analysis, role, direction, why); const juce::ScopedLock k (lock); pendingStrip = p.snapshot(); notes.clear(); for (auto& w : why) notes.push_back (juce::String::fromUTF8 (w.c_str())); }
    if (audio && analysis && ! analysis->silent && task != Task::build) { ParamSet p (sp::layout()); p.restore (strip.snapshot()); p.set (sp::outGain, 0); const auto m = measureStrip (*audio, *analysis, p); const juce::ScopedLock k (lock); measured = m; } done = true;
}
void Processor::timerCallback()
{
    if (capturing && captured.load() >= (int) capL.size()) stopListening();
    if (done.exchange (false)) { stopThread (2000); std::vector<float> p; { const juce::ScopedLock l (lock); p.swap (pendingStrip); } if (! p.empty()) { for (int i = 0; i < (int) p.size(); ++i) if (i != sp::outGain) if (auto* q = parameter (strip, i)) { q->beginChangeGesture(); q->setValueNotifyingHost (q->convertTo0to1 (p[(size_t) i])); q->endChangeGesture(); } } syncParams (false); measuredVersion = p.empty() ? strip.version() : 0; idleTicks = 0; publish(); }
    else if (audio && analysis && ! analysis->silent && ! isThreadRunning() && ! capturing) { if (strip.version() != measuredVersion) { if (++idleTicks > 6) { idleTicks = 0; measuredVersion = strip.version(); task = Task::measure; startThread (juce::Thread::Priority::low); } } }
    if (link) { publish(); LinkCommand c; if (link->receive (c)) applyCommand (c); }
}
void Processor::publish()
{
    if (! link || ! link->ok()) return; LinkRecord r; name().copyToUTF8 (r.name, sizeof (r.name)); r.role = (int) role; r.priority = priority; r.outGain = strip.get (sp::outGain); const juce::ScopedLock l (lock); r.analysed = analysis && ! analysis->silent && measured.activeLufs > -150; if (r.analysed) { r.lufs = (float) measured.activeLufs; r.peakDb = (float) measured.peakDb; r.lowPeakHz = (float) analysis->lowPeakHz; for (int b = 0; b < kBands; ++b) r.bands[b] = measured.ltas[(size_t) b]; } link->publish (r);
}
void Processor::balanceGroup()
{
    if (! link || ! link->ok()) return; publish(); std::vector<Link::Peer> p; for (auto& q : link->peers()) if (q.rec.analysed) p.push_back (q); if (p.empty()) return; std::map<int, int> cnt; for (auto& q : p) ++cnt[q.rec.role]; std::vector<double> tgt; double ref = 0; for (auto& q : p) { tgt.push_back (AutoMixer::roleLevel ((Role) q.rec.role, direction) + (q.rec.priority - 3) * 1.5 - 10 * std::log10 ((double) cnt[q.rec.role])); ref += q.rec.lufs + q.rec.outGain - tgt.back(); } ref /= (double) p.size(); // the overall level stays where it is
    std::vector<MaskSource> src; std::vector<std::vector<float>> maps (p.size()); std::vector<LinkCommand> cmd (p.size()); for (size_t i = 0; i < p.size(); ++i) { cmd[i].flags = 1; cmd[i].outGain = (float) clampv (ref + tgt[i] - p[i].rec.lufs, -30.0, 24.0); for (float b : p[i].rec.bands) maps[i].push_back ((float) std::pow (10.0, 0.1 * (b + cmd[i].outGain))); MaskSource s; s.frames = 1; s.map = maps[i].data(); s.gain.fill (1); src.push_back (s); }
    const auto m = computeMasking (src); const auto& bl = bandLayout(); size_t kick = p.size(), vox = p.size(); for (size_t i = 0; i < p.size(); ++i) { if ((Role) p[i].rec.role == Role::kick && kick == p.size()) kick = i; if ((Role) p[i].rec.role == Role::leadVocal && vox == p.size()) vox = i; }
    for (size_t i = 0; i < p.size(); ++i) { const auto r = (Role) p[i].rec.role; if (r == Role::bass && kick < p.size()) { cmd[i].flags |= 2; cmd[i].duckFreq = clampv (p[kick].rec.lowPeakHz, 40.0f, 110.0f); cmd[i].duckRange = (float) -clampv (2.5 + 10 * std::max (m.pair[i][kick], m.pair[kick][i]), 2.0, 9.0); cmd[i].duckThr = clampv (p[kick].rec.peakDb + p[kick].rec.outGain - 20, -55.0f, -8.0f); }
        const auto bus = busForRole (r); if (vox < p.size() && (bus == BusKind::guitars || bus == BusKind::keys) && m.pair[vox][i] > 0.05) { int at = bandForFreq (2500); double w = 0; for (int b = 0; b < kBands; ++b) if (bl.mid[b] > 900 && bl.mid[b] < 5000) { const double v = m.bandLoss[vox][(size_t) b] * maps[i][(size_t) b]; if (v > w) { w = v; at = b; } } cmd[i].flags |= 4; cmd[i].cutFreq = (float) bl.mid[at]; cmd[i].cutGain = (float) -clampv (0.8 + 5 * m.pair[vox][i], 1.0, 3.5); } }
    for (size_t i = 0; i < p.size(); ++i) if (p[i].self) applyCommand (cmd[i]); else link->send (p[i].slot, cmd[i]);
}
void Processor::applyCommand (const LinkCommand& c)
{
    auto put = [this] (int id, float v) { if (auto* q = parameter (strip, id)) { q->beginChangeGesture(); q->setValueNotifyingHost (q->convertTo0to1 (v)); q->endChangeGesture(); } }; const juce::ScopedLock l (lock); if (c.flags & 1) { put (sp::outGain, c.outGain); notes.push_back ("Linked balance: output " + juce::String (c.outGain, 1) + " dB"); }
    if (c.flags & 2) { put (sp::duckOn, 1); put (sp::duckFreq, c.duckFreq); put (sp::duckRange, c.duckRange); put (sp::duckThr, c.duckThr); notes.push_back ("Ducker set to " + juce::String (juce::roundToInt (c.duckFreq)) + " Hz, " + juce::String (c.duckRange, 1) + " dB: route the kick to this plug-in's sidechain input"); }
    if (c.flags & 4) { int b = -1; for (int i : { 3, 4, 2 }) if (b < 0 && std::abs (strip.get (sp::eq (i, sp::eGain))) < 0.05f && ! strip.on (sp::eq (i, sp::eDynOn))) b = i; if (b >= 0) { put (sp::eq (b, sp::eType), 0); put (sp::eq (b, sp::eFreq), c.cutFreq); put (sp::eq (b, sp::eQ), 0.8f); put (sp::eq (b, sp::eGain), c.cutGain); notes.push_back ("Made room for the lead vocal: " + juce::String (c.cutGain, 1) + " dB at " + juce::String (c.cutFreq / 1000, 1) + " kHz"); } } syncParams (false);
}

// ------------------------------------------------------------------ state
void Processor::getStateInformation (juce::MemoryBlock& d)
{
    juce::XmlElement x ("FiveClickMixStrip"); x.setAttribute ("version", 1); x.setAttribute ("bypass", bypass->get()); auto* ps = x.createNewChildElement ("params"); for (auto& b : banks) for (size_t i = 0; i < b.p.size(); ++i) ps->setAttribute (juce::Identifier (b.set->layout()[i].id), (double) b.p[i]->convertFrom0to1 (b.p[i]->getValue())); x.setAttribute ("role", roleId (role)); x.setAttribute ("roleByUser", roleByUser); x.setAttribute ("priority", priority); x.setAttribute ("direction", directionId (direction)); x.setAttribute ("group", linkGroup); x.setAttribute ("lowLatency", lowLatency);
    { const juce::ScopedLock l (lock); if (analysis && ! analysis->silent) { auto* a = x.createNewChildElement ("heard"); a->setAttribute ("lufs", measured.activeLufs); a->setAttribute ("peak", measured.peakDb); a->setAttribute ("low", analysis->lowPeakHz); juce::StringArray b; for (float v : measured.ltas) b.add (juce::String (v, 1)); a->setAttribute ("bands", b.joinIntoString (" ")); } } copyXmlToBinary (x, d);
}
void Processor::setStateInformation (const void* d, int n)
{
    auto x = getXmlFromBinary (d, n); if (! x || ! x->hasTagName ("FiveClickMixStrip")) return; if (auto* ps = x->getChildByName ("params")) for (auto& b : banks) for (size_t i = 0; i < b.p.size(); ++i) { const auto& l = b.set->layout()[i]; b.p[i]->setValueNotifyingHost (b.p[i]->convertTo0to1 (l.clamp ((float) ps->getDoubleAttribute (l.id, l.def)))); } *bypass = x->getBoolAttribute ("bypass"); role = roleFromId (x->getStringAttribute ("role", "other").toStdString()); roleByUser = x->getBoolAttribute ("roleByUser"); priority = juce::jlimit (1.0f, 5.0f, (float) x->getDoubleAttribute ("priority", 3)); direction = directionFromId (x->getStringAttribute ("direction").toStdString()); linkGroup = juce::jlimit (0, 7, x->getIntAttribute ("group")); if (link) link->setGroup (linkGroup);
    if (auto* a = x->getChildByName ("heard")) { auto t = std::make_shared<TrackAnalysis>(); t->silent = false; t->lowPeakHz = a->getDoubleAttribute ("low", 60); const juce::ScopedLock l (lock); measured.activeLufs = a->getDoubleAttribute ("lufs", -200); measured.peakDb = a->getDoubleAttribute ("peak", -200); auto b = juce::StringArray::fromTokens (a->getStringAttribute ("bands"), " ", ""); for (int i = 0; i < kBands && i < b.size(); ++i) measured.ltas[(size_t) i] = b[i].getFloatValue(); analysis = t; audio.reset(); } syncParams (false); setLowLatency (x->getBoolAttribute ("lowLatency"));
}
juce::AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }
}
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new fcm::plug::Processor(); }
