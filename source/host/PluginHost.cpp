#include "PluginHost.h"
#include <map>
#if JUCE_WINDOWS
 #include <process.h>
 extern "C" __declspec (dllimport) void* __stdcall OpenProcess (unsigned long, int, unsigned long);
 extern "C" __declspec (dllimport) int __stdcall CloseHandle (void*);
#else
 #include <csignal>
 #include <cerrno>
 #include <unistd.h>
#endif

namespace fcm::host
{
static juce::VST3PluginFormat& format() { static juce::VST3PluginFormat f; return f; }
juce::File hostFolder() { return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("FIVE CLICK MIX"); }

// ---- crash memory: a note is on disk while a plug-in loads; a note whose process is gone means that load ended in a crash ----
static int pid() {
   #if JUCE_WINDOWS
    return _getpid();
   #else
    return (int) getpid();
   #endif
}
static bool alive (int p) {
   #if JUCE_WINDOWS
    if (auto* h = OpenProcess (0x1000, 0, (unsigned long) p)) { CloseHandle (h); return true; } return false;
   #else
    return kill (p, 0) == 0 || errno == EPERM;
   #endif
}
static juce::File crashList() { return hostFolder().getChildFile ("crashed-plugins.txt"); }
static juce::StringArray crashed()
{
    juce::StringArray a; crashList().readLines (a); a.removeEmptyStrings(); bool add = false;
    for (auto& f : hostFolder().findChildFiles (juce::File::findFiles, false, "loading-*.txt")) if (const int p = f.getFileNameWithoutExtension().fromLastOccurrenceOf ("-", false, false).getIntValue(); p != pid() && ! alive (p)) { a.addIfNotAlreadyThere (f.loadFileAsString().trim()); f.deleteFile(); add = true; }
    if (add) crashList().replaceWithText (a.joinIntoString ("\n")); return a;
}
struct LoadNote
{
    LoadNote (const juce::String& id) : file (hostFolder().getChildFile ("loading-" + juce::String (pid()) + ".txt")) { hostFolder().createDirectory(); crashed(); file.replaceWithText (id); }
    ~LoadNote() { file.deleteFile(); } juce::File file;
};
static void forgiveCrash (const juce::String& id) { auto a = crashed(); if (a.contains (id)) { a.removeString (id); crashList().replaceWithText (a.joinIntoString ("\n")); } }

// ---- finding ----
juce::StringArray installedPlugins()
{
    auto a = format().searchPathsForPlugins (format().getDefaultLocationsToSearch(), true, false); a.removeDuplicates (false);
    for (int i = a.size(); --i >= 0;) if (juce::File::createFileWithoutCheckingPath (a[i]).getFileNameWithoutExtension() == "FIVE CLICK MIX") a.remove (i); // not itself
    std::sort (a.begin(), a.end(), [] (const juce::String& x, const juce::String& y) { return juce::File::createFileWithoutCheckingPath (x).getFileName().compareNatural (juce::File::createFileWithoutCheckingPath (y).getFileName()) < 0; }); return a;
}
std::vector<juce::PluginDescription> typesIn (const juce::String& file, juce::String& error)
{
    juce::OwnedArray<juce::PluginDescription> d; { LoadNote note (file); format().findAllTypesForFile (d, file); } std::vector<juce::PluginDescription> v; bool instrument = false; for (auto* x : d) if (x->isInstrument) instrument = true; else v.push_back (*x);
    if (v.empty()) error = instrument ? "This is an instrument. The slots take effects, such as EQs and compressors." : "This plug-in could not be read. It may be damaged, not activated, or made for another type of processor (for example Intel only).";
    return v;
}
std::shared_ptr<HostedPlugin> create (const juce::PluginDescription& d, double rate, std::shared_ptr<Transport> t, juce::String& error, bool offline)
{
    JUCE_ASSERT_MESSAGE_THREAD
    std::unique_ptr<juce::AudioPluginInstance> p; { LoadNote note (d.fileOrIdentifier); p = format().createInstanceFromDescription (d, rate, 256, error);
        if (p) { p->setNonRealtime (offline); auto lay = p->getBusesLayout(); for (auto* bs : { &lay.inputBuses, &lay.outputBuses }) for (int i = 0; i < bs->size(); ++i) bs->getReference (i) = i == 0 ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::disabled(); if (! p->setBusesLayout (lay)) p->disableNonMainBuses(); } }
    if (! p) { if (error.isEmpty()) error = "The plug-in could not be started."; return {}; }
    if (p->getMainBusNumInputChannels() < 1 || p->getMainBusNumOutputChannels() < 1) { error = "This plug-in has no audio input and output, so it cannot process a channel."; return {}; }
    auto h = std::make_shared<HostedPlugin> (std::move (p), d, std::move (t), offline); h->prepare (rate, 256); return h;
}

// ---- saving ----
std::string HostedPlugin::save()
{
    juce::MemoryBlock m; inst->getStateInformation (m); auto* o = new juce::DynamicObject(); o->setProperty ("name", desc.name); o->setProperty ("vendor", desc.manufacturerName); o->setProperty ("description", desc.createXml()->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader())); o->setProperty ("on", on.load()); o->setProperty ("state", m.toBase64Encoding()); return juce::JSON::toString (juce::var (o), true).toStdString();
}
static juce::var parse (const std::string& s) { return juce::JSON::parse (juce::String::fromUTF8 (s.c_str())); }
juce::String savedName (const std::string& s) { return parse (s)["name"].toString(); }
std::shared_ptr<HostedPlugin> restore (const std::string& saved, double rate, std::shared_ptr<Transport> t, juce::String& error, bool automatic)
{
    const auto v = parse (saved); juce::PluginDescription d; auto x = juce::parseXML (v["description"].toString()); if (! x || ! d.loadFromXml (*x)) { error = "The saved plug-in entry is unreadable."; return {}; }
    if (! juce::File::createFileWithoutCheckingPath (d.fileOrIdentifier).exists()) // another computer or folder: same file name
    {
        const auto want = d.fileOrIdentifier.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false); juce::String at; for (auto& f : installedPlugins()) if (juce::File::createFileWithoutCheckingPath (f).getFileName().equalsIgnoreCase (want)) { at = f; break; }
        if (at.isEmpty()) { error = "It is not installed on this computer."; return {}; } d.fileOrIdentifier = at;
    }
    if (automatic && crashed().contains (d.fileOrIdentifier)) { error = "It crashed the last time it was loaded, so it was left out. Click its slot to try again."; return {}; }
    auto h = create (d, rate, std::move (t), error); if (! h) return {}; forgiveCrash (d.fileOrIdentifier); juce::MemoryBlock m; if (m.fromBase64Encoding (v["state"].toString()) && m.getSize() > 0) h->instance().setStateInformation (m.getData(), (int) m.getSize()); h->on = (bool) v.getProperty ("on", true); if (h->latencyChanged()) h->refresh(); return h;
}

// ---- running ----

class HostedPlugin::Window : public juce::DocumentWindow
{
public:
    Window (HostedPlugin& p) : DocumentWindow (p.desc.name + "  -  FIVE CLICK MIX", juce::Colour (0xff1e2127), closeButton), owner (p)
    {
        setUsingNativeTitleBar (true); auto* e = p.inst->hasEditor() ? p.inst->createEditorIfNeeded() : nullptr; if (! e) e = new juce::GenericAudioProcessorEditor (*p.inst); const bool rs = e->isResizable(); setContentOwned (e, true); setResizable (rs, false); setAlwaysOnTop (true); centreWithSize (getWidth(), getHeight()); setVisible (true); toFront (true);
    }
    ~Window() override { clearContentComponent(); }
    void closeButtonPressed() override { ++owner.edits; owner.window.reset(); }
    HostedPlugin& owner;
};
HostedPlugin::HostedPlugin (std::unique_ptr<juce::AudioPluginInstance> p, juce::PluginDescription d, std::shared_ptr<Transport> t, bool off) : desc (std::move (d)), inst (std::move (p)), offline (off) { head.tr = std::move (t); inst->setPlayHead (&head); inst->addListener (this);
    readNames(); }
/** Message thread. */
void HostedPlugin::readNames()
{
    juce::String n = desc.createIdentifierString() + desc.version; for (auto* p : inst->getParameters()) n << '|' << p->getName (64); if (map && n == names) return; names = n; static std::map<juce::String, std::shared_ptr<const ControlMap>> known; auto& m = known[juce::String::toHexString (n.hashCode64())]; if (! m) m = std::make_shared<ControlMap> (readControls (*inst)); map = m;
}
static juce::CriticalSection learnLock; static std::map<juce::String, std::vector<ControlMap::Band>> learnt;
std::vector<ControlMap::Band> HostedPlugin::learned() const { const juce::ScopedLock l (learnLock); const auto i = learnt.find (names); return i == learnt.end() ? std::vector<ControlMap::Band>() : i->second; }
void HostedPlugin::learn (std::vector<ControlMap::Band> b) { const juce::ScopedLock l (learnLock); learnt[names] = std::move (b); }
void HostedPlugin::openWindow() { if (window) window->toFront (true); else window = std::make_unique<Window> (*this); }

void HostedPlugin::closeWindow() { window.reset(); }
HostedPlugin::~HostedPlugin()
{
    inst->removeListener (this); if (juce::MessageManager::existsAndIsCurrentThread()) { window.reset(); inst->setPlayHead (nullptr); inst->releaseResources(); return; }
    inst->setPlayHead (nullptr); juce::MessageManager::callAsync ([w = window.release(), i = inst.release()] { delete w; i->releaseResources(); delete i; }); // plug-ins may only be destroyed on the message thread
}
void HostedPlugin::prepare (double rate, int n)
{
    const juce::SpinLock::ScopedLockType l (lock); if (std::abs (rate - fs) > 0.5 || n != block) { if (fs > 0) inst->releaseResources(); fs = rate; block = n; inst->setRateAndBufferSizeDetails (fs, block); inst->prepareToPlay (fs, block); }
    ins = inst->getMainBusNumInputChannels(); outs = inst->getMainBusNumOutputChannels(); buf.setSize (juce::jmax (2, inst->getTotalNumInputChannels(), inst->getTotalNumOutputChannels()), block); buf.clear(); midi.ensureSize (2048); head.fs = fs; lat = juce::jlimit (0, (int) (fs * 4), inst->getLatencySamples()); for (auto& d : dry) { d.prepare (lat + 1); d.setDelay (lat); d.clear(); } wet = on ? 1 : 0;
}
/** Runs silence through until the plug-in has calmed down, so one render cannot leak into the next. */
void HostedPlugin::reset()
{
    double l[256], r[256]; const int least = (int) (fs / 256), most = (int) (12 * fs / 256); int quiet = 0; for (int b = 0; b < most && (b < least || quiet < (int) (0.3 * fs / 256)); ++b) { std::fill (l, l + 256, 0.0); std::fill (r, r + 256, 0.0); process (l, r, juce::jmin (256, block), 0, false); double pk = 0; for (int i = 0; i < 256; ++i) pk = juce::jmax (pk, std::abs (l[i]), std::abs (r[i])); quiet = pk < 1e-5 ? quiet + 1 : 0; }
}
juce::Optional<juce::AudioPlayHead::PositionInfo> HostedPlugin::Head::getPosition() const
{
    PositionInfo p; const auto at = pos.load(); const double bpm = tr ? tr->bpm.load() : 120.0; p.setTimeInSamples (at); p.setTimeInSeconds ((double) at / fs); p.setBpm (bpm); p.setPpqPosition ((double) at / fs * bpm / 60); p.setTimeSignature (TimeSignature { 4, 4 }); p.setIsPlaying (playing); return p;
}
void HostedPlugin::process (double* L, double* R, int n, int64_t pos, bool playing) noexcept
{
    const juce::SpinLock::ScopedTryLockType l (lock); if (! l.isLocked() || n > block) return; head.pos = pos; head.playing = playing; const int ch = buf.getNumChannels(); float* a = buf.getWritePointer (0); float* b = buf.getWritePointer (1);
    for (int i = 0; i < n; ++i) { a[i] = (float) (ins == 1 ? 0.5 * (L[i] + R[i]) : L[i]); b[i] = (float) R[i]; } for (int c = 2; c < ch; ++c) juce::FloatVectorOperations::clear (buf.getWritePointer (c), n);
    juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), ch, n); midi.clear(); { const juce::ScopedTryLock cl (inst->getCallbackLock()); if (cl.isLocked() && ! inst->isSuspended()) inst->processBlock (view, midi); }
    const double to = on.load() ? 1 : 0, step = 1 / (0.01 * fs); const float* o = outs == 1 ? a : b; bool sane = true; for (int i = 0; i < n; ++i) sane &= std::isfinite (a[i]) && std::isfinite (o[i]) && std::abs (a[i]) < 1000 && std::abs (o[i]) < 1000;
    if (! sane) { bad = true; if (offline) inst->reset(); }
    for (int i = 0; i < n; ++i)
    {
        wet += juce::jlimit (-step, step, to - wet); const double dl = dry[0].process (L[i]), dr = dry[1].process (R[i]); double x = dl, y = dr; // a plug-in that puts out garbage must not poison the mix: that block passes unprocessed
        if (sane) { x = a[i]; y = o[i]; if (outs == 1 || ins == 1) { const double side = 0.5 * (dl - dr); x += side; y -= side; } } // a mono plug-in works on the middle, the stereo sides pass
        L[i] = wet >= 1 ? x : dl + wet * (x - dl); R[i] = wet >= 1 ? y : dr + wet * (y - dr);
    }
}
juce::String HostedPlugin::updateTwin()
{
    juce::String err; if (! twin) twin = create (desc, fs, head.tr, err, true); if (! twin) return err.isEmpty() ? juce::String ("unknown error") : err; readNames(); twin->on = on.load(); juce::MemoryBlock m; inst->getStateInformation (m); if (m.getSize() > 0) twin->inst->setStateInformation (m.getData(), (int) m.getSize());
    if (std::abs (twin->fs - fs) > 0.5) twin->prepare (fs, block); else twin->refresh(); twin->readNames(); if (twin->names != names) { twin->names = names; twin->map = map; } return {};
}

// ---- knobs ----
static bool skipped (const juce::AudioProcessorParameter& p) { const auto n = p.getName (64).toLowerCase(); return ! p.isAutomatable() || n.contains ("program") || n.contains ("preset"); }
void HostedPlugin::setControl (int i, float v) { auto& a = inst->getParameters(); if (juce::isPositiveAndBelow (i, a.size())) a[i]->setValue (v); }
float HostedPlugin::getControl (int i) const { auto& a = inst->getParameters(); return juce::isPositiveAndBelow (i, a.size()) ? a[i]->getValue() : 0.0f; }
std::vector<float> HostedPlugin::allControls() const { std::vector<float> v; for (auto* p : inst->getParameters()) v.push_back (p->getValue()); return v; }
void HostedPlugin::setAllControls (const std::vector<float>& v) { auto& a = inst->getParameters(); if ((int) v.size() != a.size()) return; for (int i = 0; i < a.size(); ++i) if (std::abs (a[i]->getValue() - v[(size_t) i]) > 1e-6f && ! skipped (*a[i])) a[i]->setValueNotifyingHost (v[(size_t) i]); }

enum class Unit { hz, db, ms, ratio, plain };
static bool number (const juce::String& t, double& v) { int i = 0; const int n = t.length(); while (i < n && ! juce::CharacterFunctions::isDigit (t[i])) { if (t.substring (i).startsWithIgnoreCase ("inf") || t[i] == 0x221e) { v = i > 0 && t[i - 1] == '-' ? -120 : 1000; return true; } ++i; } if (i >= n) return false; const bool neg = i > 0 && (t[i - 1] == '-' || t[i - 1] == 0x2212 || (t[i - 1] == '.' && i > 1 && t[i - 2] == '-') || (t[i - 1] == ' ' && i > 1 && t[i - 2] == '-')); if (i > 0 && t[i - 1] == '.') --i; v = t.substring (i).replaceCharacter (',', '.').getDoubleValue(); if (neg) v = -v; return true; }
static std::vector<double> scale (juce::AudioProcessorParameter& p, Unit u)
{
    std::vector<double> v; const auto label = p.getLabel().toLowerCase(); bool named = false; constexpr int N = 128; double lo = 1e300, hi = -1e300; for (int i = 0; i <= N; ++i)
    {
        const auto t = p.getText ((float) i / N, 64).toLowerCase(); double x = 0; if (! number (t, x)) { if (u == Unit::db && (t.contains ("off") || t.contains ("flat"))) x = 0; else return {}; } const auto w = t + " " + label;
        if (u == Unit::hz) { if (w.contains ("khz") || t.trim().endsWithChar ('k')) { x *= 1000; named = true; } else if (w.contains ("hz")) named = true; } if (u == Unit::ms) { if (w.contains ("ms") || w.contains ("milli")) named = true; else if (w.contains ("us") || w.contains (juce::String::fromUTF8 ("\xc2\xb5"))) { x *= 0.001; named = true; } else if (w.contains ("s")) { x *= 1000; named = true; } }
        v.push_back (x); lo = juce::jmin (lo, x); hi = juce::jmax (hi, x);
    }
    if (hi - lo < 1e-6) return {}; if (u == Unit::hz && ! named) { if (hi <= 30 && lo < 20) for (auto& x : v) x *= 1000; else if (hi < 100) return {}; } if (u == Unit::ms && ! named) return {}; if (u == Unit::ratio && (hi < 1.5 || hi > 1000.5 || lo < 0)) return {}; if (u == Unit::db && (lo > 0.01 || hi < -0.01)) return {};
    int up = 0, down = 0; for (size_t i = 1; i < v.size(); ++i) { up += v[i] > v[i - 1]; down += v[i] < v[i - 1]; } return juce::jmin (up, down) > 2 ? std::vector<double>() : v; // a scale runs one way
}
std::vector<int> HostedPlugin::unnamedKnobs() const { std::vector<int> v; auto& a = inst->getParameters(); for (int i = 0; i < a.size() && v.size() < 160; ++i) { const int n = a[i]->getNumSteps(); const auto t = a[i]->getName (64).toLowerCase(); if (! skipped (*a[i]) && ! a[i]->isDiscrete() && (n < 2 || n > 8) && ! t.contains ("midi") && ! t.contains ("cc ") && ! t.contains ("bypass")) v.push_back (i); } return v; }
/** "80Hz", "1.5 kHz Gain", "Band 2k": the frequency in a knob's name, 0 if none. */
static double hzInName (const juce::String& name) { const auto t = name.toLowerCase(); for (int i = 0; i < t.length(); ++i) if (juce::CharacterFunctions::isDigit (t[i]) && (i == 0 || (! juce::CharacterFunctions::isDigit (t[i - 1]) && t[i - 1] != '.'))) { int e = i; while (e < t.length() && (juce::CharacterFunctions::isDigit (t[e]) || t[e] == '.')) ++e; const double v = t.substring (i, e).getDoubleValue(); const auto u = t.substring (e).trimStart(); double hz = 0; if (u.startsWith ("khz")) hz = v * 1000; else if (u.startsWith ("hz")) hz = v; else if (u.startsWithChar ('k') && (u.length() == 1 || ! juce::CharacterFunctions::isLetter (u[1]))) hz = v * 1000; if (hz >= 16 && hz <= 24000) return hz; } return 0; }
static juce::StringArray words (const juce::String& name) { juce::String s; juce::juce_wchar was = 0; for (auto c : name) { const bool d = juce::CharacterFunctions::isDigit (c), l = juce::CharacterFunctions::isLetter (c); if (! d && ! l) s << ' '; else { if ((d && juce::CharacterFunctions::isLetter (was)) || (l && juce::CharacterFunctions::isDigit (was)) || (juce::CharacterFunctions::isUpperCase (c) && juce::CharacterFunctions::isLowerCase (was))) s << ' '; s << juce::String::charToString (c).toLowerCase(); } was = c; } auto a = juce::StringArray::fromTokens (s, " ", ""); a.removeEmptyStrings(); return a; }
ControlMap readControls (juce::AudioPluginInstance& inst)
{
    ControlMap m; auto& P = inst.getParameters(); struct Raw { int f = -1, g = -1, q = -1, on = -1, type = -1; bool bw = false; }; std::map<juce::String, Raw> bands; std::vector<juce::String> order; auto any = [] (const juce::StringArray& w, std::initializer_list<const char*> l) { for (auto* x : l) if (w.contains (x)) return true; return false; };
    // ---- equaliser bands: knobs whose names differ only in "freq / gain / Q" belong together ----
    for (int i = 0; i < P.size(); ++i)
    {
        if (skipped (*P[i])) continue; auto w = words (P[i]->getName (128)); if (any (w, { "dynamic", "dyn", "threshold", "thr", "ratio", "attack", "release", "range", "sidechain", "sc", "solo", "listen", "slope", "shift", "speakers", "crossover", "mono", "cc" })) continue; int kind = -1; bool bw = false; juce::StringArray key;
        for (auto& x : w) { if (x.startsWith ("freq") || x == "frq" || x == "frequ" || x == "hz") kind = 0; else if (x == "gain" || x == "boost") kind = 1; else if (x == "q" || x == "bandwidth" || x == "bw" || x == "width") { kind = 2; bw = x != "q"; } else if (x == "on" || x == "used" || x == "enabled" || x == "enable" || x == "active") { if (kind < 0) kind = 3; } else if (x == "type" || x == "shape") { if (kind < 0) kind = 4; } else if ((x != "cut" || ! w.contains ("boost")) && x != "band" && x != "filter") key.add (x); }
        if (kind < 0 || key.isEmpty()) continue; const auto k = key.joinIntoString (" "); if (! bands.count (k)) order.push_back (k); auto& r = bands[k]; int& at = kind == 0 ? r.f : kind == 1 ? r.g : kind == 2 ? r.q : kind == 3 ? r.on : r.type; if (at < 0) { at = i; if (kind == 2) r.bw = bw; }
    }
    auto other = [&] (const juce::String& k) -> juce::String { auto a = juce::StringArray::fromTokens (k, " ", ""); if (a.size() < 2) return {}; for (auto& x : a) { if (x == "left") { x = "right"; return a.joinIntoString (" "); } if (x == "l") { x = "r"; return a.joinIntoString (" "); } } return {}; }; juce::StringArray mirrored; for (auto& k : order) if (const auto o = other (k); o.isNotEmpty() && bands.count (o)) mirrored.add (o);
    for (auto& k : order)
    {
        const auto r = bands[k]; if (r.f < 0 || r.g < 0 || mirrored.contains (k)) continue; ControlMap::Band b; b.name = k.toStdString(); b.freq = { r.f, scale (*P[r.f], Unit::hz), {} }; b.gain = { r.g, scale (*P[r.g], Unit::db), {} }; if (b.freq.units.empty() || b.gain.units.empty()) continue; if (r.q >= 0) b.q = { r.q, scale (*P[r.q], Unit::plain), {} }; b.bandwidth = r.bw; if (r.on >= 0) b.on = { r.on, {}, {} };
        if (r.type >= 0) { b.type = { r.type, {}, {} }; for (int i = 0; i <= 64; ++i) { const auto t = P[r.type]->getText (i / 64.0f, 64).toLowerCase().removeCharacters (" -_"); auto mark = [&] (int q, bool yes) { if (yes && b.typeAt[q] < 0) { int e = i; while (e < 64 && P[r.type]->getText ((e + 1) / 64.0f, 64).toLowerCase().removeCharacters (" -_") == t) ++e; b.typeAt[q] = (i + e) / 128.0; } }; mark (0, t.contains ("bell") || t.contains ("peak")); mark (1, t.contains ("loshelf") || t.contains ("lowshelf")); mark (2, t.contains ("hishelf") || t.contains ("highshelf")); } }
        if (const auto o = other (k); o.isNotEmpty() && bands.count (o)) { const auto z = bands[o]; auto mir = [] (Control& c, int i) { if (c.index >= 0 && i >= 0) c.mirrors.push_back (i); }; mir (b.freq, z.f); mir (b.gain, z.g); mir (b.q, z.q); mir (b.on, z.on); mir (b.type, z.type); } m.bands.push_back (b);
    }
    // ---- graphic EQ: gain knobs named after their frequency ----
    { std::vector<ControlMap::Band> g; auto stem = [] (const juce::String& n) { return n.initialSectionNotContaining ("0123456789"); }; juce::StringArray stems; for (auto* q : P) if (const auto n = q->getName (128); hzInName (n) > 0 && stem (n).isNotEmpty()) stems.addIfNotAlreadyThere (stem (n));
      for (int i = 0; i < P.size(); ++i) { if (skipped (*P[i])) continue; const auto n = P[i]->getName (128); double hz = hzInName (n); if (hz <= 0 && stems.contains (stem (n))) { const auto rest = n.substring (stem (n).length()); if (rest.containsOnly ("0123456789.") && rest.getDoubleValue() >= 16) hz = rest.getDoubleValue(); } // "Gain 630" next to "Gain 1K"
        if (hz <= 0 || any (words (n), { "freq", "frequency", "q", "threshold", "ratio", "attack", "release", "range", "solo", "on", "pass", "cut", "crossover" })) continue; ControlMap::Band b; b.fixedHz = hz; b.name = n.toStdString(); b.gain = { i, scale (*P[i], Unit::db), {} }; if (b.gain.units.empty()) continue; bool twice = false; for (auto& q : g) if (std::abs (q.fixedHz - hz) < 0.01 * hz) { q.gain.mirrors.push_back (i); twice = true; break; } if (! twice) g.push_back (b); } if (g.size() >= 2) for (auto& b : g) m.bands.push_back (b); }
    // ---- compressor ----
    struct Cand { int i; juce::StringArray w; }; auto find = [&] (std::initializer_list<const char*> l) { std::vector<Cand> v; for (int i = 0; i < P.size(); ++i) { if (skipped (*P[i])) continue; auto w = words (P[i]->getName (128)); if (any (w, { "gate", "expander", "expand", "exp", "limiter", "limit", "clip", "clipper", "sidechain", "sc", "key", "lookahead", "eq", "dyn", "dynamic", "duck", "ducker", "deesser", "ess", "multiband", "mb", "de", "upward", "band", "low", "mid", "high", "transient" })) continue; if (any (w, l)) v.push_back ({ i, w }); } const bool comp = std::any_of (v.begin(), v.end(), [&] (auto& c) { return any (c.w, { "comp", "compressor" }); }); if (comp) v.erase (std::remove_if (v.begin(), v.end(), [&] (auto& c) { return ! any (c.w, { "comp", "compressor" }); }), v.end()); std::stable_sort (v.begin(), v.end(), [] (auto& a, auto& b) { return a.w.size() < b.w.size(); }); return v; };
    auto take = [&] (const std::vector<Cand>& v, Unit u, Control& c) { if (v.empty()) return; c.index = v[0].i; c.units = scale (*P[c.index], u); if (v.size() == 2 && v[0].w.size() == v[1].w.size() && (any (v[0].w, { "l", "left", "a", "1" }) && any (v[1].w, { "r", "right", "b", "2" }))) c.mirrors.push_back (v[1].i); };
    auto thr = find ({ "threshold", "thresh", "thr" }); if (thr.size() > 2 && thr[0].w.size() == thr[2].w.size()) thr.clear(); // a multiband compressor: not one knob
    else if (thr.empty()) { for (int i = 0; i < P.size() && thr.empty(); ++i) { const auto n = words (P[i]->getName (128)).joinIntoString (" "); if (n == "peak reduction" || ((n == "compression" || n == "compress" || n == "comp") && P[i]->getNumSteps() != 2) || n == "input" || n == "input gain" || n == "input level" || n == "sustain" || n == "amount") thr.push_back ({ i, {} }); } if (thr.size() == 1 && m.bands.size() > 0) thr.clear(); }
    take (thr, Unit::plain, m.threshold); if (m.threshold.index >= 0) { m.thresholdName = P[m.threshold.index]->getName (40).toLowerCase().toStdString(); take (find ({ "ratio" }), Unit::ratio, m.ratio); take (find ({ "attack", "att" }), Unit::ms, m.attack); take (find ({ "release", "rel", "recovery" }), Unit::ms, m.release); auto out = find ({ "makeup", "make", "output", "out" }); if (out.empty()) out = find ({ "gain" }); if (! out.empty() && out[0].i != m.threshold.index) take (out, Unit::db, m.output); if (m.output.units.empty()) m.output = {};
        for (int i = 0; i < P.size(); ++i) { const auto n = words (P[i]->getName (128)).joinIntoString (" "); if ((P[i]->getNumSteps() == 2 && (n == "compressor" || n == "comp" || n == "compression")) || n == "compressor on" || n == "comp on" || n == "compressor enable" || n == "comp enable" || n == "compressor enabled") m.compOn = i; } }
    for (int i = 0; i < P.size(); ++i) { const auto n = words (P[i]->getName (128)).joinIntoString (" "); if ((P[i]->getNumSteps() == 2 && (n == "eq" || n == "equalizer" || n == "eq eq")) || n == "eq on" || n == "eq enable" || n == "eq enabled") m.master = i; } return m;
}
}
