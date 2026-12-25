#include "Controller.h"

namespace fcm::app
{
/** Touches memory-mapped audio a few seconds ahead of the playhead so the audio thread never waits for the disk. */
class PageToucher : public juce::Thread
{
public:
    PageToucher (MixEngine& e, std::vector<std::shared_ptr<const AudioData>>& a, juce::CriticalSection& l) : Thread ("read-ahead"), engine (e), audio (a), lock (l) { startThread (juce::Thread::Priority::high); } ~PageToucher() override { stopThread (2000); }
    void run() override { volatile float sink = 0; while (! threadShouldExit()) { std::vector<std::shared_ptr<const AudioData>> v; { const juce::ScopedLock l (lock); v = audio; } const int64_t p = engine.position.load(); for (auto& a : v) if (a && a->holder) for (int c = 0; c < a->channels; ++c) for (int64_t i = juce::jmax<int64_t> (0, p - 1024); i < juce::jmin<int64_t> (a->length, p + (int64_t) (a->sampleRate * 4)); i += 1024) sink = sink + a->ch[c][i]; wait (150); } }
    MixEngine& engine; std::vector<std::shared_ptr<const AudioData>>& audio; juce::CriticalSection& lock;
};

Controller::Controller (bool openDevice) : Thread ("FiveClickMix steps")
{
    clearAudioCache(); installSession (std::make_shared<Session>()); if (openDevice) { const auto err = devices.initialiseWithDefaultDevices (0, 2); juce::ignoreUnused (err); devices.addAudioCallback (this); deviceOpen = true; } startTimerHz (30);
}
Controller::~Controller() { cancelled = true; stopTimer(); if (deviceOpen) devices.removeAudioCallback (this); stopThread (20000); toucher.reset(); engine.reset(); session.reset(); prefetch.clear(); clearAudioCache(); }
int Controller::helpers() const { return juce::jlimit (0, 7, juce::SystemStats::getNumPhysicalCpus() - 1); }

void Controller::installSession (std::shared_ptr<Session> s)
{
    if (deviceOpen) devices.removeAudioCallback (this); toucher.reset(); engine.reset(); session = std::move (s); engine = std::make_unique<MixEngine> (session); prepareEngine(); toucher = std::make_unique<PageToucher> (*engine, prefetch, prefetchLock); { const juce::ScopedLock l (prefetchLock); prefetch.clear(); for (auto& t : session->tracks) prefetch.push_back (t->audio); } undo.clear(); selectedId = session->tracks.empty() ? -1 : session->tracks.front()->id; if (deviceOpen) devices.addAudioCallback (this);
}
void Controller::prepareEngine() { engine->prepare (session->sampleRate, helpers()); }
void Controller::structureChanged() { session->updateBusUse(); { const juce::ScopedLock l (prefetchLock); prefetch.clear(); for (auto& t : session->tracks) prefetch.push_back (t->audio); } engine->rebuild(); dirty = true; sendChangeMessage(); }
void Controller::timerCallback() { if (engine) engine->collect(); }

// ------------------------------------------------------------------ audio device
void Controller::audioDeviceAboutToStart (juce::AudioIODevice* d) { devRate = d->getCurrentSampleRate(); const size_t n = 65536; for (auto* v : { &tmpL, &tmpR, &inL, &inR }) v->assign (n, 0.0f); inCount = 0; irL.reset(); irR.reset(); }
void Controller::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int nOut, int n, const juce::AudioIODeviceCallbackContext&)
{
    for (int c = 0; c < nOut; ++c) if (out[c]) juce::FloatVectorOperations::clear (out[c], n); if (! engine || n > 8192) return; const double ratio = engine->session->sampleRate / devRate;
    if (std::abs (ratio - 1) < 1e-6) engine->process (tmpL.data(), tmpR.data(), n);
    else // the interface runs at another rate: monitor through a windowed-sinc converter (exports are never resampled this way)
    {
        const int need = (int) std::ceil (n * ratio) + 4; if (need > 60000) return; if (inCount < need) { engine->process (inL.data() + inCount, inR.data() + inCount, need - inCount); inCount = need; }
        const int used = irL.process (ratio, inL.data(), tmpL.data(), n); irR.process (ratio, inR.data(), tmpR.data(), n); inCount -= used; std::memmove (inL.data(), inL.data() + used, (size_t) inCount * 4); std::memmove (inR.data(), inR.data() + used, (size_t) inCount * 4);
    }
    masterTap.push (tmpL.data(), tmpR.data(), n); if (nOut == 1) { if (out[0]) for (int i = 0; i < n; ++i) out[0][i] = 0.5f * (tmpL[(size_t) i] + tmpR[(size_t) i]); } else { if (out[0]) juce::FloatVectorOperations::copy (out[0], tmpL.data(), n); if (nOut > 1 && out[1]) juce::FloatVectorOperations::copy (out[1], tmpR.data(), n); }
}
void Controller::togglePlay() { engine->playing = ! engine->playing.load(); }

// ------------------------------------------------------------------ background work
bool Controller::report_ (double p, const juce::String& s) { prog = p; { const juce::ScopedLock l (textLock); statusText = s; } return ! cancelled.load(); }
void Controller::start (juce::String what, Job j) { if (working.exchange (true)) return; stopThread (5000); cancelled = false; report_ (0, what); job = std::move (j); sendChangeMessage(); startThread(); }
void Controller::run()
{
    const auto err = job.work();
    juce::MessageManager::callAsync ([w = juce::WeakReference<Controller> (this), err]
    {
        if (auto* c = w.get())
        {
            const bool ok = err.isEmpty() && ! c->cancelled; if (! ok && c->restorePoint) { c->restorePoint->apply (*c->session); c->structureChanged(); } // a cancelled step leaves no trace
            { const juce::ScopedLock l (c->textLock); c->statusText = c->cancelled ? "Cancelled - nothing was changed" : err; } c->working = false; c->prog = 0;
            if (ok && c->job.done) c->job.done(); else c->chainTo = -1; c->restorePoint.reset(); if (err.isNotEmpty() && c->onMessage) c->onMessage ("FIVE CLICK MIX", err); c->sendChangeMessage();
            if (c->chainTo >= c->app.stepsDone && ! c->busy()) c->runOne ((Step) c->app.stepsDone); else if (! c->busy()) c->chainTo = -1;
        }
    });
}
juce::Array<juce::File> Controller::expand (const juce::StringArray& paths) { juce::Array<juce::File> r; for (auto& p : paths) { juce::File f (p); if (f.isDirectory()) { auto c = f.findChildFiles (juce::File::findFiles, true); c.sort(); for (auto& x : c) if (isAudioFile (x)) r.add (x); } else if (isAudioFile (f)) r.add (f); } return r; }

void Controller::importFiles (const juce::Array<juce::File>& files)
{
    if (files.isEmpty() || busy()) return; auto out = std::make_shared<std::vector<ImportResult>> ((size_t) files.size()); const bool first = session->tracks.empty(); auto rate = std::make_shared<double> (session->sampleRate);
    start ("Importing", { [this, files, out, first, rate]() -> juce::String {
        if (first) { std::map<int, int> n; for (auto& f : files) { const int r = juce::roundToInt (probeSampleRate (f)); if (r > 0) ++n[r]; } int best = 0; for (auto& q : n) if (q.second > best || (q.second == best && q.first > *rate)) { best = q.second; *rate = q.first; } } // the song keeps its own most common rate
        std::atomic<int> done { 0 }; std::atomic<bool> stop { false }; std::thread th ([&] { parallelFor (files.size(), [&] (int i) { if (! stop) (*out)[(size_t) i] = importAudio (files[i], *rate); ++done; }, juce::jmin (4, juce::SystemStats::getNumCpus())); }); while (done < files.size()) { juce::Thread::sleep (20); if (! report_ ((double) done / files.size(), "Importing " + juce::String (done.load()) + " of " + juce::String (files.size()))) stop = true; } th.join(); return {}; },
        [this, files, out, first, rate] { juce::String bad; if (first && std::abs (session->sampleRate - *rate) > 0.5) { session->sampleRate = *rate; auto s = devices.getAudioDeviceSetup(); s.sampleRate = *rate; devices.setAudioDeviceSetup (s, false); } int added = 0; for (int i = 0; i < files.size(); ++i) { auto& r = (*out)[(size_t) i]; if (! r.audio) { bad << r.error << "\n"; continue; } auto t = session->addTrack (files[i].getFileNameWithoutExtension().toStdString(), r.audio); t->file = files[i].getFullPathName().toStdString(); bool named = false; const auto role = roleFromName (t->name, named); if (named) AutoMixer::assignRole (*t, role, false); ++added; }
            if (first && added) { session->title = files[0].getParentDirectory().getFileName().toStdString(); installSession (session); } if (added) { app.stepsDone = 1; if (selectedId < 0) selectedId = session->tracks.front()->id; } undo.clear(); structureChanged(); if (bad.isNotEmpty() && onMessage) onMessage ("Some files were not imported", bad); } });
}

/** Runs a step; if earlier steps have not been done yet they run first. */
void Controller::run (Step s)
{
    if (busy() || session->tracks.empty() || s == sImport) return; bool analysed = true; for (auto& t : session->tracks) if (t->audio && ! t->analysis) analysed = false;
    int first = juce::jmin ((int) s, juce::jmax (1, app.stepsDone)); if (! analysed) first = sAnalyse; if (first < s) { app.stepsDone = first; chainTo = s; } else chainTo = -1; runOne ((Step) first);
}
void Controller::runAllRemaining() { if (busy() || session->tracks.empty()) return; app.stepsDone = 1; chainTo = sFinalise; runOne (sAnalyse); }

void Controller::runOne (Step s)
{
    auto rep = std::make_shared<MixReport> (report); auto p = [this] (double v, const std::string& w) { return report_ (v, juce::String::fromUTF8 (w.c_str())); }; static const char* names[] = { "Import", "Analyze", "Build strips", "Automatic mix", "Finalize" }; const juce::String label = names[s];
    restorePoint = std::make_shared<MixSnapshot> (MixSnapshot::take (*session, label.toStdString())); const auto before = restorePoint; const auto d = app.direction; const double lufs = app.targetLufs; auto ses = session;
    start (label, { [ses, s, rep, p, d, lufs, this]() -> juce::String { bool ok = true; if (s == sAnalyse) ok = AutoMixer::analyse (*ses, *rep, p); else if (s == sBuild) ok = AutoMixer::buildStrips (*ses, d, *rep, p); else if (s == sMix) ok = AutoMixer::mix (*ses, d, *rep, p); else if (s == sFinalise) ok = AutoMixer::finalise (*ses, d, lufs, *rep, p); if (! ok) cancelled = true; return {}; },
        [this, s, rep, before] { report = *rep; undo.push (*before); app.stepsDone = juce::jmax (app.stepsDone, (int) s + 1); structureChanged(); } });
}

void Controller::exportMix (const juce::File& f, ExportSettings e, bool stems)
{
    auto ses = session; start ("Exporting", { [this, ses, f, e, stems]() -> juce::String { RenderOptions o; o.helpers = helpers(); o.tailSeconds = 2.5; o.stems = stems; o.progress = [this] (double v) { return report_ (v * 0.9, "Rendering the mix"); }; auto r = renderMix (*ses, o); if (r.cancelled) return {}; const auto res = writeAudio (f.withFileExtension (extensionFor (e.format)), r.l, r.r, ses->sampleRate, e); if (res.failed()) return res.getErrorMessage();
            if (stems) { const auto dir = f.getParentDirectory().getChildFile (f.getFileNameWithoutExtension() + " Stems"); dir.createDirectory(); for (size_t b = 0; b < r.busStems.size(); ++b) { const bool bus = b < ses->buses.size(); if (bus && ! ses->buses[b]->used) continue; std::vector<float> l, q; float pk = 0; for (size_t i = 0; i + 1 < r.busStems[b].size(); i += 2) { l.push_back (r.busStems[b][i]); q.push_back (r.busStems[b][i + 1]); pk = juce::jmax (pk, std::abs (l.back()), std::abs (q.back())); } if (pk < 1e-6f) continue; auto es = e; if (pk > 1.0f) es.format = ExportFormat::wav32f; const juce::String nm = bus ? juce::String (busName ((BusKind) b)) : b == ses->buses.size() ? "Reverb" : "Delay"; const auto w = writeAudio (dir.getChildFile (nm + extensionFor (es.format)), l, q, ses->sampleRate, es); if (w.failed()) return w.getErrorMessage(); } }
            const juce::ScopedLock l (textLock); exportInfo = juce::String (r.lufs, 1) + " LUFS, " + juce::String (r.truePeakDb, 1) + " dBTP"; return {}; },
        [this, f] { if (onMessage) onMessage ("Export finished", f.getFileNameWithoutExtension() + "\n" + exportInfo); } });
}

// ------------------------------------------------------------------ session handling
void Controller::newSession() { if (busy()) return; installSession (std::make_shared<Session>()); app = {}; report = {}; file = juce::File(); dirty = false; sendChangeMessage(); }
void Controller::open (const juce::File& f)
{
    if (busy()) return; auto L = std::make_shared<LoadedSession>(); start ("Opening", { [this, f, L]() -> juce::String { *L = loadSession (f, [this] (double v, juce::String n) { report_ (v, "Loading " + n); }); return L->result.getErrorMessage(); }, [this, f, L] { installSession (L->session); app = L->app; report = L->report; file = f; { auto s = devices.getAudioDeviceSetup(); s.sampleRate = session->sampleRate; devices.setAudioDeviceSetup (s, false); } structureChanged(); dirty = false; if (! L->missing.isEmpty() && onMessage) onMessage ("Missing audio files", "These tracks are silent until their files are found next to the session:\n" + L->missing.joinIntoString ("\n")); } });
}
bool Controller::save (const juce::File& f) { const auto r = saveSession (*session, app, report, f); if (r.failed()) { if (onMessage) onMessage ("Could not save", r.getErrorMessage()); return false; } file = f; dirty = false; sendChangeMessage(); return true; }
juce::String Controller::title() const { return (file != juce::File() ? file.getFileNameWithoutExtension() : juce::String::fromUTF8 (session->title.c_str())) + (dirty ? " *" : ""); }
bool Controller::doUndo() { if (busy() || ! undo.undo (*session)) return false; structureChanged(); return true; }
bool Controller::doRedo() { if (busy() || ! undo.redo (*session)) return false; structureChanged(); return true; }
std::shared_ptr<Channel> Controller::channel (int id) const { if (auto t = session->find (id)) return t; for (auto& b : session->buses) if (b->id == id) return b; for (auto& c : { session->reverbReturn, session->delayReturn, session->master }) if (c->id == id) return c; return nullptr; }
void Controller::removeTrack (int id) { if (busy()) return; auto& t = session->tracks; t.erase (std::remove_if (t.begin(), t.end(), [id] (auto& x) { return x->id == id; }), t.end()); for (auto& x : t) if (x->duckKey == id) x->duckKey = 0; undo.clear(); if (selectedId == id) selectedId = t.empty() ? -1 : t.front()->id; structureChanged(); }
void Controller::moveTrack (int id, int delta) { if (busy()) return; auto& t = session->tracks; for (int i = 0; i < (int) t.size(); ++i) if (t[(size_t) i]->id == id) { const int j = juce::jlimit (0, (int) t.size() - 1, i + delta); if (i != j) std::swap (t[(size_t) i], t[(size_t) j]); break; } structureChanged(); }
void Controller::sortByInstrument() { if (busy()) return; std::stable_sort (session->tracks.begin(), session->tracks.end(), [] (auto& a, auto& b) { return std::make_pair ((int) a->bus, (int) a->role) < std::make_pair ((int) b->bus, (int) b->role); }); structureChanged(); }
void Controller::setRole (int id, Role r) { if (busy()) return; if (auto t = session->find (id)) { edit ("Change instrument"); AutoMixer::assignRole (*t, r, true); structureChanged(); } }
void Controller::setBus (int id, BusKind b) { if (busy()) return; if (auto t = session->find (id)) { edit ("Change bus"); t->bus = b; structureChanged(); } }
void Controller::rename (int id, const juce::String& n) { if (busy()) return; if (auto t = session->find (id)) { t->name = n.trim().toStdString(); dirty = true; sendChangeMessage(); } }
}
