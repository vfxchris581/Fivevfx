#include "AudioIO.h"
#include "../dsp/Dither.h"
#include "../dsp/Resampler.h"

namespace fcm
{
static juce::File cacheDir(); 
juce::File newCacheFile() { cacheDir().createDirectory(); return cacheDir().getChildFile (juce::Uuid().toString() + ".f32"); }
std::shared_ptr<AudioData> mapCache (const juce::File& l, const juce::File& r, int64_t n, double rate)
{
    struct Holder { std::unique_ptr<juce::MemoryMappedFile> m[2]; juce::File f[2]; ~Holder() { for (int c = 0; c < 2; ++c) { m[c].reset(); if (f[c] != juce::File()) f[c].deleteFile(); } } };
    auto h = std::make_shared<Holder>(); auto a = std::make_shared<AudioData>(); a->sampleRate = rate; a->length = n; a->channels = r == juce::File() ? 1 : 2; h->f[0] = l; h->f[1] = r;
    for (int c = 0; c < a->channels; ++c) { h->m[c] = std::make_unique<juce::MemoryMappedFile> (h->f[c], juce::MemoryMappedFile::readOnly); if (h->m[c]->getData() == nullptr || (int64_t) h->m[c]->getSize() < n * 4) return nullptr; a->ch[c] = static_cast<const float*> (h->m[c]->getData()); } a->holder = h; return a;
}
static juce::AudioFormatManager& formats() { static juce::AudioFormatManager m; static const bool once = [] { m.registerBasicFormats(); return true; }(); juce::ignoreUnused (once); return m; }
static juce::File cacheDir() { return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("FiveClickMixCache"); }
void clearAudioCache() { for (auto& f : cacheDir().findChildFiles (juce::File::findFiles, false, "*.f32")) if (f.getLastModificationTime() < juce::Time::getCurrentTime() - juce::RelativeTime::days (3)) f.deleteFile(); }
bool isAudioFile (const juce::File& f) { return f.existsAsFile() && f.hasFileExtension ("wav;wave;bwf;aif;aiff;aifc;flac;ogg;mp3;caf;m4a") && ! f.getFileName().startsWith ("._"); }
double probeSampleRate (const juce::File& f) { std::unique_ptr<juce::AudioFormatReader> r (formats().createReaderFor (f)); return r ? r->sampleRate : 0; }

ImportResult importAudio (const juce::File& f, double rate)
{
    ImportResult res; std::unique_ptr<juce::AudioFormatReader> rd (formats().createReaderFor (f)); if (! rd || rd->lengthInSamples <= 0 || rd->numChannels < 1) { res.error = "Unsupported or empty file: " + f.getFileName(); return res; }
    res.fileRate = rd->sampleRate; const int ch = (int) juce::jmin (2u, rd->numChannels); const juce::int64 n = rd->lengthInSamples; if (n > (juce::int64) 1 << 30) { res.error = "File too long: " + f.getFileName(); return res; }
    std::vector<float> v[2]; for (int c = 0; c < ch; ++c) v[c].resize ((size_t) n);
    for (juce::int64 p = 0; p < n; p += 65536) { const int k = (int) juce::jmin<juce::int64> (65536, n - p); float* d[2] { v[0].data() + p, ch > 1 ? v[1].data() + p : nullptr }; if (! rd->read (d, ch, p, k)) { res.error = "Read error in " + f.getFileName(); return res; } }
    for (int c = 0; c < ch; ++c) for (auto& x : v[c]) if (! std::isfinite (x)) x = 0;
    if (std::abs (rate - rd->sampleRate) > 0.5) { const SincResampler rs (rd->sampleRate, rate); for (int c = 0; c < ch; ++c) { std::vector<double> in (v[c].begin(), v[c].end()); const auto o = rs.process (in.data(), in.size()); v[c].assign (o.begin(), o.end()); } }
    if (ch == 2 && v[0] == v[1]) v[1].clear();                              // a "stereo" file that is really mono is treated as mono
    const size_t bytes = (v[0].size() + v[1].size()) * sizeof (float);
    if (bytes > 24u * 1024 * 1024)
    {
        cacheDir().createDirectory(); const auto cf = cacheDir().getChildFile (juce::Uuid().toString() + ".f32"); bool ok = false; { juce::FileOutputStream os (cf); if (os.openedOk()) { ok = true; for (auto& x : v) if (! x.empty()) ok = ok && os.write (x.data(), x.size() * sizeof (float)); os.flush(); ok = ok && os.getStatus().wasOk(); } }
        if (ok) { struct Holder { std::unique_ptr<juce::MemoryMappedFile> m; juce::File file; ~Holder() { m.reset(); file.deleteFile(); } }; auto h = std::make_shared<Holder>(); h->file = cf; h->m = std::make_unique<juce::MemoryMappedFile> (cf, juce::MemoryMappedFile::readOnly);
            if (h->m->getData() != nullptr && h->m->getSize() == bytes) { auto a = std::make_shared<AudioData>(); a->sampleRate = rate; a->length = (int64_t) v[0].size(); a->channels = v[1].empty() ? 1 : 2; a->ch[0] = static_cast<const float*> (h->m->getData()); a->ch[1] = a->channels == 2 ? a->ch[0] + v[0].size() : nullptr; a->holder = h; res.audio = a; return res; } }
        else cf.deleteFile();
    }
    res.audio = AudioData::fromBuffers (std::move (v[0]), std::move (v[1]), rate); return res;
}

juce::String extensionFor (ExportFormat f) { return f == ExportFormat::aiff24 ? ".aiff" : f == ExportFormat::flac24 ? ".flac" : ".wav"; }
juce::Result writeAudio (const juce::File& f, const std::vector<float>& l0, const std::vector<float>& r0, double rate, const ExportSettings& s)
{
    std::vector<float> l = l0, r = r0; const double out = s.sampleRate > 0 ? s.sampleRate : rate;
    if (std::abs (out - rate) > 0.5) { const SincResampler rs (rate, out); for (auto* v : { &l, &r }) { std::vector<double> in (v->begin(), v->end()); const auto o = rs.process (in.data(), in.size()); v->assign (o.begin(), o.end()); }
        // conversion can raise inter-sample peaks by a few hundredths of a dB: never exceed the original true peak
        TruePeakDetector a[2], b[2]; double pa = 0, pb = 0; for (int c = 0; c < 2; ++c) { a[c].prepare (rate); b[c].prepare (out); for (float x : (c ? r0 : l0)) pa = std::max (pa, a[c].process (x)); for (float x : (c ? r : l)) pb = std::max (pb, b[c].process (x)); } if (pb > pa && pb > 0) { const float g = (float) (pa / pb); for (auto* v : { &l, &r }) for (auto& x : *v) x *= g; } }
    const int bits = s.format == ExportFormat::wav16 ? 16 : s.format == ExportFormat::wav32f ? 32 : 24; if (bits < 32) { Dither d (bits); for (size_t i = 0; i < l.size(); ++i) { l[i] = (float) d.process (l[i], 0); r[i] = (float) d.process (r[i], 1); } }
    std::unique_ptr<juce::AudioFormat> fmt; if (s.format == ExportFormat::aiff24) fmt = std::make_unique<juce::AiffAudioFormat>(); else if (s.format == ExportFormat::flac24) fmt = std::make_unique<juce::FlacAudioFormat>(); else fmt = std::make_unique<juce::WavAudioFormat>();
    juce::TemporaryFile tmp (f); { auto os = std::make_unique<juce::FileOutputStream> (tmp.getFile()); if (! os->openedOk()) return juce::Result::fail ("Cannot write to " + f.getFullPathName()); std::unique_ptr<juce::AudioFormatWriter> w (fmt->createWriterFor (os.get(), out, 2, bits, {}, 0)); if (! w) return juce::Result::fail ("This format does not support " + juce::String (out) + " Hz"); os.release();
        for (size_t p = 0; p < l.size(); p += 65536) { const int k = (int) std::min<size_t> (65536, l.size() - p); const float* d[2] { l.data() + p, r.data() + p }; if (! w->writeFromFloatArrays (d, 2, k)) return juce::Result::fail ("Disk full or write error"); } }
    return tmp.overwriteTargetFileWithTemporary() ? juce::Result::ok() : juce::Result::fail ("Could not replace " + f.getFullPathName());
}

juce::var paramsToVar (const ParamSet& p) { auto* o = new juce::DynamicObject(); for (int i = 0; i < p.size(); ++i) o->setProperty (juce::Identifier (p.layout()[(size_t) i].id), (double) p.get (i)); return o; }
void varToParams (const juce::var& v, ParamSet& p) { for (int i = 0; i < p.size(); ++i) { const auto& l = p.layout()[(size_t) i]; const auto x = v.getProperty (juce::Identifier (l.id), l.def); p.set (i, x.isDouble() || x.isInt() || x.isInt64() || x.isBool() ? (float) (double) x : l.def); } }

static juce::var chan (const Channel& c) { auto* o = new juce::DynamicObject(); o->setProperty ("id", c.id); o->setProperty ("name", juce::String::fromUTF8 (c.name.c_str())); o->setProperty ("strip", paramsToVar (c.strip)); o->setProperty ("mix", paramsToVar (c.mix));
    juce::Array<juce::var> ins; bool any = false; for (auto& i : c.inserts) { const auto data = i.proc ? i.proc->save() : i.saved; if (data.empty()) { ins.add (juce::var()); continue; } any = true; auto* q = new juce::DynamicObject(); q->setProperty ("role", i.role); q->setProperty ("automatic", i.automatic); q->setProperty ("ready", i.ready); q->setProperty ("placed", i.placed); q->setProperty ("note", juce::String::fromUTF8 (i.note.c_str())); q->setProperty ("plugin", juce::JSON::parse (juce::String::fromUTF8 (data.c_str()))); ins.add (q); } if (any) o->setProperty ("inserts", ins); return o; }
static void chanFrom (const juce::var& v, Channel& c) { if (! v.isObject()) return; varToParams (v["strip"], c.strip); varToParams (v["mix"], c.mix); if (auto* a = v["inserts"].getArray()) for (int i = 0; i < juce::jmin (kInserts, a->size()); ++i) if (const auto& q = a->getReference (i); q.isObject()) { c.inserts[(size_t) i].role = juce::jlimit (0, (int) insertRoleCount - 1, (int) q["role"]); { auto& w = c.inserts[(size_t) i]; w.automatic = q["automatic"]; w.ready = q["ready"]; w.placed = q["placed"]; w.note = q["note"].toString().toStdString(); } c.inserts[(size_t) i].saved = juce::JSON::toString (q["plugin"], true).toStdString(); } }

juce::String sessionToText (const Session& s, const AppState& a, const MixReport& r, const juce::File& folder)
{
    auto* o = new juce::DynamicObject(); juce::var root (o); o->setProperty ("app", "FIVE CLICK MIX"); o->setProperty ("version", 1); o->setProperty ("title", juce::String::fromUTF8 (s.title.c_str())); o->setProperty ("sampleRate", s.sampleRate); o->setProperty ("bpm", s.bpm);
    o->setProperty ("direction", directionId (a.direction)); o->setProperty ("targetLufs", a.targetLufs); o->setProperty ("stepsDone", a.stepsDone); o->setProperty ("hostStart", a.hostStart); if (a.eqPlugin.isNotEmpty()) o->setProperty ("eqPlugin", a.eqPlugin); if (a.compPlugin.isNotEmpty()) o->setProperty ("compPlugin", a.compPlugin); juce::Array<juce::var> ts, bs, ds;
    for (auto& t : s.tracks) { auto v = chan (*t); auto* q = v.getDynamicObject(); const juce::File af (juce::String::fromUTF8 (t->file.c_str())); q->setProperty ("file", af.getFullPathName()); q->setProperty ("relative", folder == juce::File() ? af.getFileName() : af.getRelativePathFrom (folder)); q->setProperty ("offset", (juce::int64) t->offset); if (t->input > 0) { q->setProperty ("input", t->input); q->setProperty ("liveId", juce::String::fromUTF8 (t->liveId.c_str())); q->setProperty ("liveName", juce::String::fromUTF8 (t->liveName.c_str())); q->setProperty ("file", ""); } q->setProperty ("role", roleId (t->role)); q->setProperty ("roleByUser", t->roleByUser); q->setProperty ("roleConfidence", t->roleConfidence); q->setProperty ("roleReason", juce::String::fromUTF8 (t->roleReason.c_str())); q->setProperty ("priority", t->priority); q->setProperty ("locked", t->locked); q->setProperty ("bus", (int) t->bus); q->setProperty ("duckKey", t->duckKey); ts.add (v); }
    for (auto& b : s.buses) { auto v = chan (*b); v.getDynamicObject()->setProperty ("duckKeyBus", b->duckKeyBus); bs.add (v); } o->setProperty ("tracks", ts); o->setProperty ("buses", bs); o->setProperty ("reverbReturn", chan (*s.reverbReturn)); o->setProperty ("delayReturn", chan (*s.delayReturn)); o->setProperty ("master", chan (*s.master)); o->setProperty ("reverb", paramsToVar (s.reverb)); o->setProperty ("delay", paramsToVar (s.delay)); o->setProperty ("limiter", paramsToVar (s.limiter));
    for (auto& d : r.decisions) { juce::Array<juce::var> p; p.add (juce::String::fromUTF8 (d.scope.c_str())); p.add (juce::String::fromUTF8 (d.text.c_str())); ds.add (p); } o->setProperty ("decisions", ds);
    return juce::JSON::toString (root);
}
juce::Result saveSession (const Session& s, const AppState& a, const MixReport& r, const juce::File& f)
{
    return f.replaceWithText (sessionToText (s, a, r, f.getParentDirectory())) ? juce::Result::ok() : juce::Result::fail ("Could not write " + f.getFullPathName());
}

LoadedSession loadSession (const juce::File& f, const std::function<void (double, juce::String)>& prog) { return sessionFromText (f.loadFileAsString(), f.getParentDirectory(), prog); }
LoadedSession sessionFromText (const juce::String& text, const juce::File& folder, const std::function<void (double, juce::String)>& prog, double rate)
{
    LoadedSession L; juce::var v; L.result = juce::JSON::parse (text, v); if (L.result.failed()) return L; if (v["app"].toString() != "FIVE CLICK MIX") { L.result = juce::Result::fail ("Not a FIVE CLICK MIX session"); return L; } if ((int) v["version"] > 1) { L.result = juce::Result::fail ("This session was saved by a newer version"); return L; }
    auto s = std::make_shared<Session>(); s->title = v["title"].toString().toStdString(); s->sampleRate = juce::jlimit (22050.0, 384000.0, (double) v.getProperty ("sampleRate", 48000.0)); s->bpm = v["bpm"]; const double savedRate = s->sampleRate; if (rate > 0) s->sampleRate = rate; L.app.direction = directionFromId (v["direction"].toString().toStdString()); L.app.targetLufs = v.getProperty ("targetLufs", -12.0); L.app.stepsDone = v["stepsDone"]; L.app.hostStart = v["hostStart"]; L.app.eqPlugin = v["eqPlugin"].toString(); L.app.compPlugin = v["compPlugin"].toString();
    if (auto* ts = v["tracks"].getArray()) for (int i = 0; i < ts->size(); ++i)
    {
        const auto& q = ts->getReference (i); if (prog) prog ((double) i / ts->size(), q["name"].toString()); auto t = std::make_shared<Track> ((int) q["id"], q["name"].toString().toStdString()); juce::File af = juce::File::isAbsolutePath (q["file"].toString()) ? juce::File (q["file"].toString()) : juce::File(); if (! af.existsAsFile() && folder != juce::File()) af = folder.getChildFile (q["relative"].toString()); if (! af.existsAsFile() && folder != juce::File()) af = folder.getChildFile (af.getFileName());
        t->input = juce::jlimit (0, 31, (int) q["input"]); t->liveId = q["liveId"].toString().toStdString(); t->liveName = q["liveName"].toString().toStdString(); auto im = t->input > 0 ? ImportResult() : importAudio (af, s->sampleRate); if (! im.audio && t->input == 0) L.missing.add (q["name"].toString()); t->audio = im.audio; t->file = (af.existsAsFile() ? af.getFullPathName() : q["file"].toString()).toStdString(); t->offset = (int64_t) std::llround ((double) (juce::int64) q["offset"] * s->sampleRate / savedRate); t->role = roleFromId (q["role"].toString().toStdString()); t->roleByUser = q["roleByUser"]; t->roleConfidence = (float) (double) q["roleConfidence"]; t->roleReason = q["roleReason"].toString().toStdString(); t->priority = juce::jlimit (1.0f, 5.0f, (float) (double) q.getProperty ("priority", 3.0)); t->locked = q["locked"]; t->bus = (BusKind) juce::jlimit (0, (int) BusKind::count - 1, (int) q["bus"]); t->duckKey = q["duckKey"]; chanFrom (q, *t); s->nextId = juce::jmax (s->nextId, t->id + 1); s->tracks.push_back (t);
    }
    if (auto* bs = v["buses"].getArray()) for (int i = 0; i < bs->size() && i < (int) s->buses.size(); ++i) { chanFrom (bs->getReference (i), *s->buses[(size_t) i]); s->buses[(size_t) i]->duckKeyBus = bs->getReference (i).getProperty ("duckKeyBus", -1); }
    chanFrom (v["reverbReturn"], *s->reverbReturn); chanFrom (v["delayReturn"], *s->delayReturn); chanFrom (v["master"], *s->master); varToParams (v["reverb"], s->reverb); varToParams (v["delay"], s->delay); varToParams (v["limiter"], s->limiter); if (auto* ds = v["decisions"].getArray()) for (auto& d : *ds) L.report.add (d[0].toString().toStdString(), d[1].toString().toStdString()); s->updateBusUse(); L.session = s; return L;
}
}
