#include "Controller.h"
#include "../mixing/Dialer.h"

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

Controller::Controller (Mode m) : Thread ("FiveClickMix steps"), mode (m)
{
    clearAudioCache(); installSession (std::make_shared<Session>()); if (mode == Mode::device) { const auto err = devices.initialiseWithDefaultDevices (0, 2); juce::ignoreUnused (err); devices.addAudioCallback (this); deviceOpen = true; } startTimerHz (30);
}
Controller::~Controller() { cancelled = true; daw = nullptr; stopTimer(); if (deviceOpen) devices.removeAudioCallback (this); stopThread (20000); toucher.reset(); std::unique_ptr<LiveCapture> oldCapture; { const juce::SpinLock::ScopedLockType l (audioLock); std::swap (engine, dying); std::swap (capture, oldCapture); } dying.reset(); session.reset(); prefetch.clear(); }
int Controller::helpers() const { return juce::jlimit (0, hosted() ? 3 : 7, juce::SystemStats::getNumPhysicalCpus() - 1); }

void Controller::installSession (std::shared_ptr<Session> s)
{
    // the new engine is complete before the audio thread can see it; the callback only ever tries the lock
    parked.clear(); parkedSteps = 0; pendingInserts = false; for (auto& t : s->tracks) for (auto& i : t->inserts) if (! i.saved.empty()) pendingInserts = true; for (auto& b : s->buses) for (auto& i : b->inserts) if (! i.saved.empty()) pendingInserts = true; for (auto* c : { s->master.get(), s->reverbReturn.get(), s->delayReturn.get() }) for (auto& i : c->inserts) if (! i.saved.empty()) pendingInserts = true; failedInserts.clear();
    toucher.reset(); auto e = std::make_unique<MixEngine> (s); e->prepare (s->sampleRate, helpers()); { const juce::SpinLock::ScopedLockType l (audioLock); std::swap (engine, e); std::swap (session, s); inCount = 0; nextSeconds = -1; } e.reset();
    { const juce::ScopedLock l (prefetchLock); prefetch.clear(); for (auto& t : session->tracks) prefetch.push_back (t->audio); } toucher = std::make_unique<PageToucher> (*engine, prefetch, prefetchLock); undo.clear(); selectedId = session->tracks.empty() ? -1 : session->tracks.front()->id; if (toldLatency != latency()) { toldLatency = latency(); if (onLatencyChanged) onLatencyChanged(); }
}
void Controller::structureChanged() { hasLiveInputs = hasLive(); session->updateBusUse(); { const juce::ScopedLock l (prefetchLock); prefetch.clear(); for (auto& t : session->tracks) prefetch.push_back (t->audio); } engine->rebuild(); dirty = true; if (toldLatency != latency()) { toldLatency = latency(); if (onLatencyChanged) onLatencyChanged(); } sendChangeMessage(); }
void Controller::timerCallback() { if (engine) engine->collect(); serviceInserts(); if (hosted()) serviceHost(); }

// ------------------------------------------------------------------ the user's own plug-ins
std::vector<std::shared_ptr<Channel>> Controller::allChannels() const { std::vector<std::shared_ptr<Channel>> v; for (auto& t : session->tracks) v.push_back (t); for (auto& b : session->buses) v.push_back (b); v.push_back (session->reverbReturn); v.push_back (session->delayReturn); v.push_back (session->master); return v; }
void Controller::closePluginWindows() { for (auto& c : allChannels()) for (auto& i : c->inserts) if (auto* p = dynamic_cast<host::HostedPlugin*> (i.proc.get())) p->closeWindow(); }
juce::String Controller::addInsert (int ch, int k, const juce::PluginDescription& d)
{
    auto c = channel (ch); if (! c || busy() || ! juce::isPositiveAndBelow (k, kInserts)) return "Wait for the current step to finish."; juce::String err; auto p = host::create (d, session->sampleRate, transport, err); if (! p) return err;
    if (auto* t = dynamic_cast<Track*> (c.get()); p->isMono() && ! (t && t->audio && t->audio->channels == 1)) return "This plug-in only works in mono and this channel is stereo. Choose its stereo version, or use it on a mono track.";
    const int role = c->inserts[(size_t) k].role; c->takeBack (c->inserts[(size_t) k]); c->inserts[(size_t) k] = { p, role, {} }; structureChanged(); return {};
}
void Controller::removeInsert (int ch, int k) { if (auto c = channel (ch); c && ! busy()) { if (auto* p = dynamic_cast<host::HostedPlugin*> (c->inserts[(size_t) k].proc.get())) p->closeWindow(); c->takeBack (c->inserts[(size_t) k]); c->inserts[(size_t) k] = {}; structureChanged(); } }
void Controller::moveInsert (int ch, int a, int b) { if (auto c = channel (ch); c && ! busy() && juce::isPositiveAndBelow (b, kInserts)) { std::swap (c->inserts[(size_t) a], c->inserts[(size_t) b]); structureChanged(); } }
void Controller::setInsertRole (int ch, int k, int role) { if (auto c = channel (ch); c && ! busy()) { edit ("Plugin job"); c->takeBack (c->inserts[(size_t) k]); c->inserts[(size_t) k].role = role; c->inserts[(size_t) k].placed = false; c->inserts[(size_t) k].ready = false; c->applyReplacements(); sendChangeMessage(); } }
void Controller::reloadInsert (int ch, int k) { if (auto c = channel (ch); c && ! busy()) { auto& s = c->inserts[(size_t) k]; juce::String err; if (auto p = host::restore (s.saved, session->sampleRate, transport, err, false)) { s.proc = p; s.saved.clear(); structureChanged(); } else if (onMessage) onMessage (host::savedName (s.saved), err); } }
void Controller::copyInsertToTracks (int ch, int k)
{
    auto c = channel (ch); if (! c || busy() || ! c->inserts[(size_t) k].proc) return; const auto data = c->inserts[(size_t) k].proc->save(); const auto name = c->inserts[(size_t) k].proc->displayName(); const int role = c->inserts[(size_t) k].role; int full = 0; juce::String err; edit ("Copy plugin to tracks");
    for (auto& t : session->tracks) { if (t == c || err.isNotEmpty()) continue; bool has = false; for (auto& i : t->inserts) has |= i.proc && i.proc->displayName() == name; if (has) continue; InsertSlot* free = nullptr; for (auto& i : t->inserts) if (! i.proc && i.saved.empty()) { free = &i; break; } if (! free) { ++full; continue; } if (auto p = host::restore (data, session->sampleRate, transport, err, false)) { if (p->isMono() && ! (t->audio && t->audio->channels == 1)) continue; *free = { p, role, {} }; t->applyReplacements(); } }
    structureChanged(); if (onMessage && (full > 0 || err.isNotEmpty())) onMessage (juce::String (name), err.isNotEmpty() ? "It could not be copied to every track: " + err : juce::String (full) + " track(s) have no free slot.");
}
/** 30 Hz: brings back saved plug-ins one per tick so the window stays responsive, and follows plug-ins that change their delay. */
void Controller::serviceInserts()
{
    if (! chores.empty())
    {
        auto job1 = chores.front(); prog = 1.0 - (double) chores.size() / (double) juce::jmax<size_t> (1, choreCount); { const juce::ScopedLock l (textLock); statusText = job1.first; } if (choreShown != chores.size()) { choreShown = chores.size(); return; } // one tick to paint the text, the next to work
        job1.second(); if (! chores.empty()) chores.pop_front(); if (chores.empty()) { auto f = std::move (afterChores); afterChores = nullptr; prog = 0; { const juce::ScopedLock l (textLock); statusText = {}; } if (f) f(); sendChangeMessage(); } return;
    }
    if (! session || busy()) return;
    if (pendingInserts)
    {
        for (auto& c : allChannels()) for (auto& s : c->inserts) if (! s.proc && ! s.saved.empty() && ! failedInserts.contains (juce::String (c->id) + ":" + juce::String ((int) (&s - c->inserts.data())))) { juce::String err; if (auto p = host::restore (s.saved, session->sampleRate, transport, err, true)) { s.proc = p; s.saved.clear(); } else { failedInserts.add (juce::String (c->id) + ":" + juce::String ((int) (&s - c->inserts.data()))); failedInserts.add ("!" + host::savedName (s.saved) + " on " + juce::String::fromUTF8 (c->name.c_str()) + ": " + err); } return; }
        const bool was = dirty; structureChanged(); dirty = was; pendingInserts = false; juce::StringArray bad; for (auto& f : failedInserts) if (f.startsWithChar ('!')) bad.add (f.substring (1)); if (! bad.isEmpty() && onMessage) onMessage ("Some plugins did not load", bad.joinIntoString ("\n") + "\n\nTheir settings are kept in your project."); return;
    }
    if (++healTicks % 30 == 0) for (auto& c : allChannels()) for (auto& i : c->inserts) if (auto* p = dynamic_cast<host::HostedPlugin*> (i.proc.get())) p->heal();
    bool changed = false; for (auto& c : allChannels()) for (auto& i : c->inserts) if (auto* p = dynamic_cast<host::HostedPlugin*> (i.proc.get()); p && p->latencyChanged()) { p->refresh(); changed = true; } if (changed) structureChanged();
}
void Controller::cancel() { cancelled = true; if (! chores.empty()) { chores.clear(); afterChores = nullptr; chainTo = jumpTo = -1; prog = 0; { const juce::ScopedLock l (textLock); statusText = "Cancelled"; } structureChanged(); } }
void Controller::setInsertAutomatic (int ch, int k, bool a) { if (auto c = channel (ch); c && ! busy()) { edit ("Who sets the plugin"); auto& s = c->inserts[(size_t) k]; if (s.automatic != a) { if (a) s.ready = false; s.automatic = a; if (a && s.role == replacesEq) { c->strip.set (sp::eqOn, 1); for (int b = 0; b < kEqBands; ++b) c->strip.set (sp::eq (b, sp::eOn), 1); } if (a && s.role == replacesComp) c->strip.set (sp::compOn, 1); s.note = {}; if (! a && s.proc) s.proc->enable (true); s.ready = ! a; if (! a) c->applyReplacements(); } dirty = true; sendChangeMessage(); } }
static juce::PluginDescription describe (const juce::String& xml) { juce::PluginDescription d; if (auto x = juce::parseXML (xml)) d.loadFromXml (*x); return d; }
juce::String Controller::mixWithName (int role) const { const auto& x = role == replacesEq ? app.eqPlugin : app.compPlugin; return x.isEmpty() ? juce::String() : describe (x).name; }
Controller::Choice Controller::mixWith (int role, const juce::PluginDescription* d)
{
    auto& x = role == replacesEq ? app.eqPlugin : app.compPlugin; if (! d) { x = {}; dirty = true; sendChangeMessage(); return { true, "Built-in" }; }
    juce::String err; auto p = host::create (*d, session->sampleRate, transport, err); if (! p) return { false, err }; const auto* m = p->controls(); juce::String found;
    if (role == replacesEq) { p->instance().setNonRealtime (true); ParamSet t (sp::layout()); auto band = [&t] (int b, double f, double g) { t.set (sp::eq (b, sp::eType), 0); t.set (sp::eq (b, sp::eFreq), (float) f); t.set (sp::eq (b, sp::eGain), (float) g); t.set (sp::eq (b, sp::eQ), 1); }; band (1, 350, -4); band (3, 3000, 3); const auto z = dialEq (*p, t, p->rate()); if (! z.ok) return { false, "FIVE CLICK MIX tried to set this EQ, but " + juce::String (z.text) + ". So it cannot mix with it. You can still add it to a channel under YOUR PLUGINS and set it yourself." }; found << "Tested: FIVE CLICK MIX can set this EQ (" << (int) (m->bands.empty() ? p->learned().size() : m->bands.size()) << " bands)"; if (z.color > 2.5) found << ". Note: it changes the tone by about " << juce::String (z.color, 1) << " dB even with its EQ flat, and it will do that on every track"; }
    else { p->instance().setNonRealtime (true); if (m->threshold.index < 0) return { false, "FIVE CLICK MIX could not find a single threshold, input or amount knob it can read in this plugin, so it cannot mix with it as the compressor. You can still add it to a channel under YOUR PLUGINS and set it yourself." }; const double fs = p->rate(); std::vector<double> l ((size_t) (2.5 * fs)); for (size_t i = 0; i < l.size(); ++i) { const double at = std::fmod ((double) i / fs, 0.5); l[i] = 0.7 * std::exp (-at * 7) * (std::sin (6.2831853 * 180 * at) + 0.4 * std::sin (6.2831853 * 1900 * at)) / 1.4; } const auto z = dialComp (*p, l, l, { 4, 10, 100, 4 }, fs); if (! z.ok) return { false, "FIVE CLICK MIX tried to set this compressor, but " + juce::String (z.text) + ". So it cannot mix with it. You can still add it to a channel under YOUR PLUGINS and set it yourself." }; found << "Tested: FIVE CLICK MIX can set this compressor. It uses " << juce::String (m->thresholdName); if (! m->ratio.units.empty()) found << ", ratio"; if (! m->attack.units.empty()) found << ", attack"; if (! m->release.units.empty()) found << ", release"; if (! m->output.units.empty()) found << ", output"; }
    x = d->createXml()->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader()); dirty = true; sendChangeMessage(); return { true, found };
}
/** Puts the chosen plug-in into a free slot of a channel, or removes the one from an earlier choice. */
void Controller::placeChosen (std::shared_ptr<Channel> c, int role)
{
    const auto& x = role == replacesEq ? app.eqPlugin : app.compPlugin; const auto want = describe (x); InsertSlot* mine = nullptr; for (auto& i : c->inserts) if (i.role == role && (i.proc || ! i.saved.empty())) { if (! i.placed) return; mine = &i; } // your own choice for this channel wins
    if (mine) { auto* p = dynamic_cast<host::HostedPlugin*> (mine->proc.get()); if (x.isNotEmpty() && p && p->desc.createIdentifierString() == want.createIdentifierString()) return; if (p) p->closeWindow(); c->takeBack (*mine); *mine = {}; placedAny = true; }
    if (x.isEmpty()) return; InsertSlot* free = nullptr; for (auto& i : c->inserts) if (! i.proc && i.saved.empty()) { free = &i; break; } const auto name = juce::String::fromUTF8 (c->name.c_str()); if (! free) { lostTwins.add (want.name + " on " + name + ": no free slot"); return; }
    juce::String err; auto p = host::create (want, session->sampleRate, transport, err); if (! p) { lostTwins.add (want.name + " on " + name + ": " + err); return; } if (auto* t = dynamic_cast<Track*> (c.get()); p->isMono() && ! (t && t->audio && t->audio->channels == 1)) { lostTwins.add (want.name + " on " + name + ": it only works in mono"); return; }
    *free = {}; free->proc = p; free->role = role; free->placed = true; placedAny = true;
}
/** Loads and copies plug-ins one per tick, then runs the step. */
void Controller::prepareStep (Step s)
{
    lostTwins.clear(); placedAny = false; chores.clear(); cancelled = false; auto add = [this] (juce::String t, std::function<void()> f) { chores.push_back ({ std::move (t), std::move (f) }); };
    if (s == sBuild)
    {
        auto place = [&] (std::shared_ptr<Channel> c) { for (int role : { (int) replacesEq, (int) replacesComp }) { if (role == replacesEq && dynamic_cast<Bus*> (c.get())) continue; bool has = false; for (auto& i : c->inserts) has |= i.placed && i.role == role; if (has || (role == replacesEq ? app.eqPlugin : app.compPlugin).isNotEmpty()) add ("Loading " + (mixWithName (role).isEmpty() ? juce::String ("built-in tools") : mixWithName (role)) + " on " + juce::String::fromUTF8 (c->name.c_str()), [this, c, role] { placeChosen (c, role); }); } };
        session->updateBusUse(); for (auto& t : session->tracks) if (t->audio && t->analysis && ! t->locked) place (t); for (auto k : { BusKind::drums, BusKind::vocals, BusKind::guitars }) if (session->buses[(size_t) k]->used) place (session->buses[(size_t) k]); place (session->master);
    }
    for (auto& c : allChannels()) if (std::any_of (c->inserts.begin(), c->inserts.end(), [] (auto& i) { return i.proc != nullptr; }) || s == sBuild) add ("Preparing your plugins", [this, c] { for (auto& i : c->inserts) if (auto* p = dynamic_cast<host::HostedPlugin*> (i.proc.get())) if (const auto e = p->updateTwin(); e.isNotEmpty()) lostTwins.add (p->desc.name + " on " + juce::String::fromUTF8 (c->name.c_str()) + ": " + e); });
    choreCount = chores.size(); choreShown = 0; afterChores = [this, s] { if (placedAny) { const auto lost = lostTwins; structureChanged(); lostTwins = lost; } prepared = true; runOne (s); prepared = false; }; sendChangeMessage();
}
juce::StringArray Controller::updateTwins() { juce::StringArray bad; for (auto& c : allChannels()) for (auto& i : c->inserts) if (auto* p = dynamic_cast<host::HostedPlugin*> (i.proc.get())) if (const auto e = p->updateTwin(); e.isNotEmpty()) bad.add (p->desc.name + " on " + juce::String::fromUTF8 (c->name.c_str()) + ": " + e); return bad; }

// ------------------------------------------------------------------ audio device
void Controller::audioDeviceAboutToStart (juce::AudioIODevice* d) { devRate = d->getCurrentSampleRate(); const size_t n = 65536; for (auto* v : { &tmpL, &tmpR, &inL, &inR }) v->assign (n, 0.0f); inCount = 0; irL.reset(); irR.reset(); }
void Controller::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int nOut, int n, const juce::AudioIODeviceCallbackContext&)
{
    for (int c = 0; c < nOut; ++c) if (out[c]) juce::FloatVectorOperations::clear (out[c], n); if (n > 8192) return; render (tmpL.data(), tmpR.data(), n, devRate, false, 0);
    if (nOut == 1) { if (out[0]) for (int i = 0; i < n; ++i) out[0][i] = 0.5f * (tmpL[(size_t) i] + tmpR[(size_t) i]); } else { if (out[0]) juce::FloatVectorOperations::copy (out[0], tmpL.data(), n); if (nOut > 1 && out[1]) juce::FloatVectorOperations::copy (out[1], tmpR.data(), n); }
}
/** One block at outRate. Same rate as the session: straight from the engine. Otherwise a windowed-sinc
    converter is used for monitoring (exports are never resampled this way). */
void Controller::render (float* L, float* R, int n, double outRate, bool external, double songSeconds, const float* const* live) noexcept
{
    const juce::SpinLock::ScopedTryLockType l (audioLock); if (! l.isLocked() || ! engine || outRate <= 0) { std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); return; }
    const double sr = engine->session->sampleRate, ratio = sr / outRate;
    if (std::abs (ratio - 1) < 1e-6) { if (external) engine->processAt (L, R, n, (int64_t) std::llround (songSeconds * sr), live); else engine->process (L, R, n, live); }
    else
    {
        const int need = (int) std::ceil (n * ratio) + 4; if (need > (int) inL.size() - 8) { std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); return; }
        if (external && std::abs (songSeconds - nextSeconds) > 0.002) { inCount = 0; clock = (int64_t) std::llround (songSeconds * sr); } // the host jumped
        if (inCount < need) { if (external) { engine->processAt (inL.data() + inCount, inR.data() + inCount, need - inCount, clock); clock += need - inCount; } else engine->process (inL.data() + inCount, inR.data() + inCount, need - inCount); inCount = need; }
        const int used = irL.process (ratio, inL.data(), L, n); irR.process (ratio, inR.data(), R, n); inCount -= used; std::memmove (inL.data(), inL.data() + used, (size_t) inCount * 4); std::memmove (inR.data(), inR.data() + used, (size_t) inCount * 4);
    }
    nextSeconds = external ? songSeconds + n / outRate : -1; masterTap.push (L, R, n);
}

// ------------------------------------------------------------------ running inside a DAW
void Controller::hostPrepare (double rate) { for (auto* v : { &inL, &inR }) v->assign (65536, 0.0f); inCount = 0; irL.reset(); irR.reset(); nextSeconds = -1; hostRate = rate; if (juce::MessageManager::existsAndIsCurrentThread()) serviceHost(); }
void Controller::hostProcess (float* L, float* R, int n, bool playing, bool hasPos, double seconds, const float* const* live) noexcept
{
    const bool was = hostPlaying.exchange (playing); hostSeconds = seconds; const bool follow = playing && hasPos; if (was && ! playing) { const juce::SpinLock::ScopedTryLockType l (audioLock); if (l.isLocked() && engine) engine->playing = false; }
    render (L, R, n, hostRate.load(), follow, seconds - startSeconds.load(), live);
    if (follow && live) { const juce::SpinLock::ScopedTryLockType l (audioLock); if (l.isLocked() && capture) capture->push (live, 0, n, (int64_t) std::llround (seconds * hostRate.load())); }
}
void Controller::setHostState (const juce::String& s) { const juce::ScopedLock l (stateLock); pendingState = s; ticks = 0; }
juce::String Controller::hostState() { if (juce::MessageManager::existsAndIsCurrentThread() && ! busy() && ! hostStateLoading()) { cachedStamp = stateStamp(); auto t = sessionToText (*session, app, report, {}); const juce::ScopedLock l (stateLock); cachedState = t; return t; } const juce::ScopedLock l (stateLock); return pendingState.isNotEmpty() ? pendingState : cachedState; } // while loading or mixing: the last settled mix
juce::uint64 Controller::stateStamp() const
{
    juce::uint64 h = (juce::uint64) session->tracks.size(); auto m = [&h] (juce::uint64 v) { h = h * 1099511628211ull + v; }; auto c = [&m] (const Channel& x) { m (x.strip.version()); m (x.mix.version()); for (auto& i : x.inserts) if (auto* p = dynamic_cast<host::HostedPlugin*> (i.proc.get())) { m ((juce::uint64) (juce::pointer_sized_int) p); m (p->edits.load() * 16ull + (juce::uint64) i.role * 2 + (p->on ? 1u : 0u)); } else m (i.saved.size()); }; m ((juce::uint64) (juce::pointer_sized_int) session.get());
    for (auto& t : session->tracks) { c (*t); m ((juce::uint64) t->id); m ((juce::uint64) t->input); m ((juce::uint64) t->role * 64 + (juce::uint64) t->bus); m ((juce::uint64) (t->priority * 10) + (t->locked ? 1000u : 0u)); m ((juce::uint64) juce::String (t->name).hashCode64()); } for (auto& b : session->buses) c (*b); c (*session->master); c (*session->reverbReturn); c (*session->delayReturn); m (session->reverb.version()); m (session->delay.version()); m (session->limiter.version()); m ((juce::uint64) app.direction); m ((juce::uint64) (app.targetLufs * -10)); m ((juce::uint64) app.stepsDone); m ((juce::uint64) (juce::int64) (app.hostStart * 1000)); return h;
}
/** Message thread, 30 Hz: loads a state handed over by the host, matches its sample rate, keeps the saved copy fresh. */
void Controller::serviceHost()
{
    ++ticks; if (capture) { serviceListening(); return; } if (busy()) return; const double rate = hostRate.load(); juce::String todo; { const juce::ScopedLock l (stateLock); todo = pendingState; }
    if (todo.isEmpty() && rate > 0 && std::abs (session->sampleRate - rate) > 0.5) { if (session->tracks.empty()) { auto s = std::make_shared<Session>(); s->sampleRate = rate; installSession (s); sendChangeMessage(); } else { todo = hostState(); const juce::ScopedLock l (stateLock); pendingState = todo; ticks = 0; } }
    if (todo.isNotEmpty())
    {
        if (rate <= 0 && ticks < 60) return; // the host normally announces its sample rate right after restoring the project
        auto L = std::make_shared<LoadedSession>(); start ("Loading the project's tracks", { [this, todo, L, rate]() -> juce::String { *L = sessionFromText (todo, {}, [this] (double v, juce::String n) { report_ (v, "Loading " + n); }, rate); return L->result.getErrorMessage(); },
            [this, L] { installSession (L->session); app = L->app; startSeconds = app.hostStart; report = L->report; structureChanged(); dirty = false; if (! L->missing.isEmpty() && onMessage) onMessage ("Missing audio files", "These tracks are silent until their files are back in place:\n" + L->missing.joinIntoString ("\n")); } });
        stateJob = true; return;
    }
    serviceDaw(); if (busy()) return;
    if (ticks % 15 == 0) if (const auto h = stateStamp(); h != cachedStamp) { const bool first = cachedStamp == 0; hostState(); if (! first && onStateChanged) onStateChanged(); }
}
/** Keeps the session's live tracks equal to the DAW's routing. A track that disappears is parked, so re-connecting it (or undo in the DAW) brings its mix settings back. */
void Controller::syncLive (const std::vector<LiveSource>& src)
{
    bool changed = false; auto& ts = session->tracks; for (size_t i = 0; i < ts.size();) { auto t = ts[i]; if (t->input > 0 && std::none_of (src.begin(), src.end(), [&] (auto& s) { return s.id == t->liveId; })) { parked[t->liveId] = t; ts.erase (ts.begin() + (std::ptrdiff_t) i); changed = true; } else ++i; } // ducker links to it stay and work again when it returns
    for (auto& s : src)
    {
        std::shared_ptr<Track> t; for (auto& x : ts) if (x->liveId == s.id && x->input > 0) t = x;
        if (! t) { changed = true; if (auto p = parked.find (s.id); p != parked.end()) { t = p->second; parked.erase (p); if (session->find (t->id)) t->id = session->nextId++; ts.push_back (t); if (parkedSteps > app.stepsDone) app.stepsDone = parkedSteps; } else { t = session->addTrack (s.name, nullptr); t->liveId = s.id; t->liveName = s.name; bool named = false; const auto r = roleFromName (s.name, named); if (named) AutoMixer::assignRole (*t, r, false); } }
        if (t->input != s.pair) { t->input = s.pair; changed = true; } if (t->liveName != s.name) { if (t->name == t->liveName) t->name = s.name; t->liveName = s.name; changed = true; }
    }
    bool moved = false; for (auto& q : src) for (auto& t : ts) if (t->liveId == q.id && t->audio && t->liveDelay != q.delay) { t->offset += q.delay - t->liveDelay; t->liveDelay = q.delay; moved = true; } // a newly measured delay also moves what was recorded with the old one
    if (! changed) { if (moved) structureChanged(); return; } undo.clear(); if (! src.empty()) { app.stepsDone = juce::jmax (1, app.stepsDone); if (session->title == "Untitled") session->title = "Connected tracks"; } if (ts.empty()) { parkedSteps = juce::jmax (parkedSteps, app.stepsDone); app.stepsDone = 0; } else parkedSteps = 0; if (! channel (selectedId)) selectedId = ts.empty() ? -1 : ts.front()->id; structureChanged();
}
void Controller::serviceDaw()
{
    if (daw == nullptr || ! daw->available() || hostRate.load() <= 0) return; daw->service(); juce::String msg = ticks % 30 == 0 ? daw->notice() : juce::String(); if (wantConnect) { wantConnect = false; msg = daw->connect (directionId (app.direction)); } if (wantDisconnect) { wantDisconnect = false; msg = daw->disconnect(); } if (msg.isNotEmpty() && onMessage) onMessage ("FIVE CLICK MIX", msg);
    if (ticks % 10 == 0)
    {
        if (const auto d = daw->handoverDirection(); d.isNotEmpty()) { app.direction = directionFromId (d.toStdString()); app.targetLufs = directionLoudness (app.direction); sendChangeMessage(); } syncLive (daw->sources());
        const auto c = daw->takeCommand(); if (c == "connect") wantConnect = true; else if (c == "disconnect") wantDisconnect = true; else if (c == "run") runAllRemaining(); else if (c == "analyze") run (sAnalyse); else if (c == "build") run (sBuild); else if (c == "mix") run (sMix); else if (c == "finalize") run (sFinalise);
        daw->publish (juce::String (session->tracks.size()) + " tracks, step " + juce::String (app.stepsDone) + (busy() ? ", working" : ", ready"));
    }
}
// ------------------------------------------------------------------ listening to live tracks
void Controller::beginListening()
{
    std::vector<int> p; for (auto& t : session->tracks) if (t->input > 0) p.push_back (t->input); auto c = std::make_unique<LiveCapture> (p, hostRate.load()); cancelled = false; sawPlay = false; listenTicks = 0; { const juce::SpinLock::ScopedLockType l (audioLock); capture = std::move (c); if (engine) engine->playing = false; } if (daw && daw->available()) { daw->listening (true); daw->play(); } report_ (0, "Listening..."); sendChangeMessage();
}
void Controller::serviceListening()
{
    ++listenTicks; if (daw && daw->available()) daw->service(); const double sec = (double) capture->recorded() / juce::jmax (1.0, hostRate.load()), len = daw && daw->available() ? daw->songLength() : 0; sawPlay = sawPlay || (hostPlaying.load() && sec > 0); const bool playing = hostPlaying.load();
    report_ (len > 0 ? juce::jlimit (0.0, 1.0, sec / len) : 0.0, ! sawPlay && listenTicks > 45 ? juce::String ("Press play in your DAW") : "Listening " + juce::String ((int) sec / 60) + ":" + juce::String ((int) sec % 60).paddedLeft ('0', 2) + " - stop playback to finish early");
    const bool stop = cancelled.load() || capture->failed() || capture->jumped() || (sawPlay && ! playing) || (len > 0 && sec >= len); if (! stop) return;
    if (daw && daw->available()) { captured = daw->sources(); daw->stop(); daw->listening (false); } std::unique_ptr<LiveCapture> c; { const juce::SpinLock::ScopedLockType l (audioLock); std::swap (c, capture); }
    auto give = [this] (const juce::String& title, const juce::String& m) { chainTo = jumpTo = -1; { const juce::ScopedLock l (textLock); statusText = title; } prog = 0; if (m.isNotEmpty() && onMessage) onMessage ("FIVE CLICK MIX", m); sendChangeMessage(); };
    if (cancelled) { give ("Cancelled - nothing was changed", {}); return; } if (c->failed()) { give ("Listening failed", "The song could not be recorded for analysis: the disk was too slow or full."); return; } if (sec < 3) { give ("Not enough heard", "Only " + juce::String (sec, 1) + " seconds were heard. Let the song play, ideally from start to end."); return; }
    const auto pos = c->startPos() - (int64_t) std::llround (startSeconds.load() * hostRate.load()); auto audio = c->finish(); size_t i = 0; for (auto& t : session->tracks) if (t->input > 0 && i < audio.size()) { t->audio = audio[i++]; t->analysis = nullptr; t->offset = juce::jmax<int64_t> (0, pos); t->liveDelay = 0; for (auto& q : captured) if (q.id == t->liveId) t->liveDelay = q.delay; } if (daw && daw->available()) syncLive (daw->sources()); structureChanged(); heardNow = true; runOne (sAnalyse);
}
void Controller::togglePlay() { if (session->tracks.empty() || (hosted() && hostPlaying.load())) return; engine->playing = ! engine->playing.load(); }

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
            { const juce::ScopedLock l (c->textLock); c->statusText = c->cancelled ? "Cancelled - nothing was changed" : err; } if (c->stateJob) { c->stateJob = false; const juce::ScopedLock l (c->stateLock); c->pendingState.clear(); } c->working = false; c->prog = 0;
            if (ok && c->job.done) c->job.done(); else c->chainTo = c->jumpTo = -1; c->restorePoint.reset(); if (err.isNotEmpty() && c->onMessage) c->onMessage ("FIVE CLICK MIX", err); c->sendChangeMessage();
            if (c->jumpTo >= 0 && ! c->busy()) { const auto j = (Step) c->jumpTo; c->jumpTo = -1; c->runOne (j); }
            else if (c->chainTo >= c->app.stepsDone && ! c->busy()) c->runOne ((Step) c->app.stepsDone); else if (! c->busy()) c->chainTo = -1;
        }
    });
}
juce::Array<juce::File> Controller::expand (const juce::StringArray& paths) { juce::Array<juce::File> r; for (auto& p : paths) { juce::File f (p); if (f.isDirectory()) { auto c = f.findChildFiles (juce::File::findFiles, true); c.sort(); for (auto& x : c) if (isAudioFile (x)) r.add (x); } else if (isAudioFile (f)) r.add (f); } return r; }

void Controller::importFiles (const juce::Array<juce::File>& files)
{
    if (files.isEmpty() || busy()) return; auto out = std::make_shared<std::vector<ImportResult>> ((size_t) files.size()); const bool first = session->tracks.empty(); const bool ownRate = ! hosted(); auto rate = std::make_shared<double> (session->sampleRate);
    start ("Importing", { [this, files, out, first, rate, ownRate]() -> juce::String {
        if (first && ownRate) { std::map<int, int> n; for (auto& f : files) { const int r = juce::roundToInt (probeSampleRate (f)); if (r > 0) ++n[r]; } int best = 0; for (auto& q : n) if (q.second > best || (q.second == best && q.first > *rate)) { best = q.second; *rate = q.first; } } // the song keeps its own most common rate
        std::atomic<int> done { 0 }; std::atomic<bool> stop { false }; std::thread th ([&] { parallelFor (files.size(), [&] (int i) { if (! stop) (*out)[(size_t) i] = importAudio (files[i], *rate); ++done; }, juce::jmin (4, juce::SystemStats::getNumCpus())); }); while (done < files.size()) { juce::Thread::sleep (20); if (! report_ ((double) done / files.size(), "Importing " + juce::String (done.load()) + " of " + juce::String (files.size()))) stop = true; } th.join(); return {}; },
        [this, files, out, first, rate] { juce::String bad; if (first && std::abs (session->sampleRate - *rate) > 0.5) { session->sampleRate = *rate; if (deviceOpen) { auto s = devices.getAudioDeviceSetup(); s.sampleRate = *rate; devices.setAudioDeviceSetup (s, false); } } int added = 0; for (int i = 0; i < files.size(); ++i) { auto& r = (*out)[(size_t) i]; if (! r.audio) { bad << r.error << "\n"; continue; } auto t = session->addTrack (files[i].getFileNameWithoutExtension().toStdString(), r.audio); t->file = files[i].getFullPathName().toStdString(); bool named = false; const auto role = roleFromName (t->name, named); if (named) AutoMixer::assignRole (*t, role, false); ++added; }
            if (first && added) { session->title = files[0].getParentDirectory().getFileName().toStdString(); installSession (session); } if (added) { app.stepsDone = 1; if (selectedId < 0) selectedId = session->tracks.front()->id; } undo.clear(); structureChanged(); if (bad.isNotEmpty() && onMessage) onMessage ("Some files were not imported", bad); } });
}

/** Runs a step; if earlier steps have not been done yet they run first. */
void Controller::run (Step s)
{
    if (busy() || session->tracks.empty() || s == sImport) return; bool analysed = true; for (auto& t : session->tracks) if ((t->audio || t->input > 0) && ! t->analysis) analysed = false;
    const int first = juce::jmin ((int) s, juce::jmax (1, app.stepsDone)); chainTo = first < s ? (int) s : -1;
    // a reopened session only needs its measurements back: finished steps, and your edits to them, stay
    if (! analysed && first > sAnalyse) { jumpTo = first; runOne (sAnalyse); } else runOne ((Step) first);
}
void Controller::runAllRemaining() { if (busy() || session->tracks.empty()) return; app.stepsDone = 1; chainTo = sFinalise; runOne (sAnalyse); }

void Controller::runOne (Step s)
{
    if (s == sAnalyse && ! heardNow && hasLive()) { beginListening(); return; } heardNow = false; // connected tracks are heard first, then analysed
    if (s >= sBuild && ! prepared) { bool any = s == sBuild && (app.eqPlugin.isNotEmpty() || app.compPlugin.isNotEmpty()); for (auto& c : allChannels()) for (auto& i : c->inserts) any |= i.proc != nullptr; if (any) { prepareStep (s); return; } lostTwins.clear(); }
    auto rep = std::make_shared<MixReport> (report); auto p = [this] (double v, const std::string& w) { return report_ (v, juce::String::fromUTF8 (w.c_str())); }; static const char* names[] = { "Import", "Analyze", "Build strips", "Automatic mix", "Finalize" }; const juce::String label = names[s]; const auto lost = s >= sBuild ? lostTwins : juce::StringArray();
    restorePoint = std::make_shared<MixSnapshot> (MixSnapshot::take (*session, label.toStdString())); const auto before = restorePoint; const auto d = app.direction; const double lufs = app.targetLufs; auto ses = session;
    start (label, { [ses, s, rep, p, d, lufs, this]() -> juce::String { bool ok = true; if (s == sAnalyse) ok = AutoMixer::analyse (*ses, *rep, p); else if (s == sBuild) ok = AutoMixer::buildStrips (*ses, d, *rep, p); else if (s == sMix) ok = AutoMixer::mix (*ses, d, *rep, p); else if (s == sFinalise) ok = AutoMixer::finalise (*ses, d, lufs, *rep, p); if (! ok) cancelled = true; return {}; },
        [this, s, rep, before, lost] { for (auto& n : lost) rep->add ("Your plugins", n.toStdString() + ""); for (auto& c : allChannels()) for (auto& i : c->inserts) if (auto* q = dynamic_cast<host::HostedPlugin*> (i.proc.get())) if (s >= sBuild) q->takeFromTwin(); report = *rep; undo.push (*before); app.stepsDone = juce::jmax (app.stepsDone, (int) s + 1); structureChanged(); } });
}

void Controller::exportMix (const juce::File& f, ExportSettings e, bool stems)
{
    if (const auto lost = updateTwins(); ! lost.isEmpty()) { if (onMessage) onMessage ("Export not started", "Exporting needs a second copy of each of your plugins, and these would not open one:\n" + lost.joinIntoString ("\n") + "\n\nSwitch them off or remove them, or bounce through your DAW instead."); return; }
    auto ses = session; start ("Exporting", { [this, ses, f, e, stems]() -> juce::String { RenderOptions o; o.helpers = helpers(); o.tailSeconds = 2.5; o.stems = stems; o.progress = [this] (double v) { return report_ (v * 0.9, "Rendering the mix"); }; auto r = renderMix (*ses, o); if (r.cancelled) return {}; const auto res = writeAudio (f.withFileExtension (extensionFor (e.format)), r.l, r.r, ses->sampleRate, e); if (res.failed()) return res.getErrorMessage();
            if (stems) { const auto dir = f.getParentDirectory().getChildFile (f.getFileNameWithoutExtension() + " Stems"); dir.createDirectory(); for (size_t b = 0; b < r.busStems.size(); ++b) { const bool bus = b < ses->buses.size(); if (bus && ! ses->buses[b]->used) continue; std::vector<float> l, q; float pk = 0; for (size_t i = 0; i + 1 < r.busStems[b].size(); i += 2) { l.push_back (r.busStems[b][i]); q.push_back (r.busStems[b][i + 1]); pk = juce::jmax (pk, std::abs (l.back()), std::abs (q.back())); } if (pk < 1e-6f) continue; auto es = e; if (pk > 1.0f) es.format = ExportFormat::wav32f; const juce::String nm = bus ? juce::String (busName ((BusKind) b)) : b == ses->buses.size() ? "Reverb" : "Delay"; const auto w = writeAudio (dir.getChildFile (nm + extensionFor (es.format)), l, q, ses->sampleRate, es); if (w.failed()) return w.getErrorMessage(); } }
            const juce::ScopedLock l (textLock); exportInfo = juce::String (r.lufs, 1) + " LUFS, " + juce::String (r.truePeakDb, 1) + " dBTP"; return {}; },
        [this, f] { if (onMessage) onMessage ("Export finished", f.getFileNameWithoutExtension() + "\n" + exportInfo); } });
}

// ------------------------------------------------------------------ session handling
void Controller::newSession() { if (busy()) return; { auto s = std::make_shared<Session>(); if (hosted()) s->sampleRate = session->sampleRate; installSession (s); } app = {}; startSeconds = 0; report = {}; file = juce::File(); dirty = false; sendChangeMessage(); }
void Controller::open (const juce::File& f)
{
    if (busy()) return; auto L = std::make_shared<LoadedSession>(); start ("Opening", { [this, f, L]() -> juce::String { *L = sessionFromText (f.loadFileAsString(), f.getParentDirectory(), [this] (double v, juce::String n) { report_ (v, "Loading " + n); }, hosted() ? hostRate.load() : 0.0); return L->result.getErrorMessage(); }, [this, f, L] { installSession (L->session); app = L->app; startSeconds = app.hostStart; report = L->report; file = f; if (deviceOpen) { auto s = devices.getAudioDeviceSetup(); s.sampleRate = session->sampleRate; devices.setAudioDeviceSetup (s, false); } structureChanged(); dirty = false; if (! L->missing.isEmpty() && onMessage) onMessage ("Missing audio files", "These tracks are silent until their files are found next to the session:\n" + L->missing.joinIntoString ("\n")); } });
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
