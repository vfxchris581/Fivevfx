#include "Session.h"

namespace fcm
{
static const char* kRoleNames[] = { "Kick", "Snare", "Tom", "Hi-Hat", "Overheads", "Room", "Percussion", "Drum Mix", "Bass", "Rhythm Guitar", "Lead Guitar", "Acoustic Guitar", "Keys", "Synth", "Strings", "Lead Vocal", "Backing Vocal", "FX", "Other" };
static const char* kRoleIds[] = { "kick", "snare", "tom", "hihat", "overhead", "room", "percussion", "drumloop", "bass", "rhythmgtr", "leadgtr", "acoustic", "keys", "synth", "strings", "leadvox", "backvox", "fx", "other" };
const char* roleName (Role r) noexcept { return kRoleNames[(int) r]; }
const char* roleId (Role r) noexcept { return kRoleIds[(int) r]; }
Role roleFromId (const std::string& id) noexcept { for (int i = 0; i < (int) Role::count; ++i) if (id == kRoleIds[i]) return (Role) i; return Role::other; }
const char* busName (BusKind b) noexcept { static const char* n[] = { "Drums", "Bass", "Guitars", "Keys", "Vocals", "Other" }; return n[(int) b]; }
BusKind busForRole (Role r) noexcept
{
    switch (r)
    {
        case Role::kick: case Role::snare: case Role::tom: case Role::hihat: case Role::overhead: case Role::room: case Role::percussion: case Role::drumLoop: return BusKind::drums;
        case Role::bass: return BusKind::bass;
        case Role::rhythmGuitar: case Role::leadGuitar: case Role::acousticGuitar: return BusKind::guitars;
        case Role::keys: case Role::synth: case Role::strings: return BusKind::keys;
        case Role::leadVocal: case Role::backingVocal: return BusKind::vocals;
        default: return BusKind::other;
    }
}

std::shared_ptr<AudioData> AudioData::fromBuffers (std::vector<float> l, std::vector<float> r, double fs)
{
    auto a = std::make_shared<AudioData>();
    a->sampleRate = fs; a->length = (int64_t) l.size(); a->channels = r.empty() ? 1 : 2;
    r.resize (r.empty() ? 0 : l.size());
    a->ram[0] = std::move (l); a->ram[1] = std::move (r);
    a->ch[0] = a->ram[0].data(); a->ch[1] = a->channels == 2 ? a->ram[1].data() : nullptr;
    return a;
}

Session::Session()
{
    for (int i = 0; i < (int) BusKind::count; ++i) buses.push_back (std::make_shared<Bus> (1 + i, (BusKind) i));
    reverbReturn = std::make_shared<Channel> (20, "Reverb"); delayReturn = std::make_shared<Channel> (21, "Delay"); master = std::make_shared<Channel> (30, "Master");
}
std::shared_ptr<Track> Session::addTrack (std::string name, std::shared_ptr<const AudioData> a)
{
    auto t = std::make_shared<Track> (nextId++, std::move (name)); t->audio = std::move (a); tracks.push_back (t); return t;
}
std::shared_ptr<Track> Session::find (int id) const { for (auto& t : tracks) if (t->id == id) return t; return nullptr; }
int64_t Session::length() const { int64_t n = 0; for (auto& t : tracks) if (t->audio) n = std::max (n, t->offset + t->audio->length); return n; }
void Session::updateBusUse() { for (auto& b : buses) b->used = false; for (auto& t : tracks) buses[(size_t) t->bus]->used = true; }

static std::vector<Channel*> channelsOf (const Session& s) { std::vector<Channel*> v; for (auto& t : s.tracks) v.push_back (t.get()); for (auto& b : s.buses) v.push_back (b.get()); for (auto* c : { s.reverbReturn.get(), s.delayReturn.get(), s.master.get() }) v.push_back (c); return v; }
MixSnapshot MixSnapshot::take (const Session& s, std::string label)
{
    MixSnapshot m; m.label = std::move (label);
    for (auto& t : s.tracks) m.tracks.push_back ({ t->id, t->role, t->roleByUser, t->bus, t->duckKey, t->priority, t->locked, t->strip.snapshot(), t->mix.snapshot() });
    for (auto& b : s.buses) { m.busStrip.push_back (b->strip.snapshot()); m.busMix.push_back (b->mix.snapshot()); m.busKey.push_back (b->duckKeyBus); }
    m.rev = s.reverb.snapshot(); m.dly = s.delay.snapshot(); m.lim = s.limiter.snapshot(); m.mStrip = s.master->strip.snapshot(); m.mMix = s.master->mix.snapshot();
    m.rrStrip = s.reverbReturn->strip.snapshot(); m.rrMix = s.reverbReturn->mix.snapshot(); m.drStrip = s.delayReturn->strip.snapshot(); m.drMix = s.delayReturn->mix.snapshot();
    for (auto* c : channelsOf (s)) for (auto& i : c->inserts) if (i.proc) m.slots.push_back ({ i.proc, i.proc->allControls(), i.proc->enabled(), i.ready });
    return m;
}
void MixSnapshot::apply (Session& s) const
{
    for (auto& t : tracks) if (auto x = s.find (t.id)) { x->role = t.role; x->roleByUser = t.byUser; x->bus = t.bus; x->duckKey = t.key; x->priority = t.prio; x->locked = t.locked; x->strip.restore (t.strip); x->mix.restore (t.mix); }
    for (size_t i = 0; i < s.buses.size() && i < busStrip.size(); ++i) { s.buses[i]->strip.restore (busStrip[i]); s.buses[i]->mix.restore (busMix[i]); s.buses[i]->duckKeyBus = busKey[i]; }
    s.reverb.restore (rev); s.delay.restore (dly); s.limiter.restore (lim); s.master->strip.restore (mStrip); s.master->mix.restore (mMix);
    s.reverbReturn->strip.restore (rrStrip); s.reverbReturn->mix.restore (rrMix); s.delayReturn->strip.restore (drStrip); s.delayReturn->mix.restore (drMix);
    for (auto* c : channelsOf (s)) for (auto& i : c->inserts) if (i.proc) { bool known = false; for (auto& q : slots) if (q.proc.lock() == i.proc) { known = true; i.proc->setAllControls (q.knobs); i.proc->enable (q.on && (q.ready || ! i.placed)); i.ready = q.ready; } if (! known) { i.proc->enable (false); i.ready = false; } } // a plug-in added since then steps aside
    s.updateBusUse();
}
bool MixSnapshot::operator== (const MixSnapshot& o) const
{
    if (tracks.size() != o.tracks.size()) return false;
    for (size_t i = 0; i < tracks.size(); ++i) { auto &a = tracks[i], &b = o.tracks[i]; if (a.id != b.id || a.role != b.role || a.bus != b.bus || a.key != b.key || a.prio < b.prio || a.prio > b.prio || a.locked != b.locked || a.strip != b.strip || a.mix != b.mix) return false; }
    return busStrip == o.busStrip && busMix == o.busMix && busKey == o.busKey && rev == o.rev && dly == o.dly && lim == o.lim && mStrip == o.mStrip && mMix == o.mMix && rrStrip == o.rrStrip && rrMix == o.rrMix && drStrip == o.drStrip && drMix == o.drMix;
}
bool UndoHistory::undo (Session& s) { if (past.empty()) return false; auto p = past.back(); past.pop_back(); future.push_back (MixSnapshot::take (s, p.label)); p.apply (s); return true; }
bool UndoHistory::redo (Session& s) { if (future.empty()) return false; auto f = future.back(); future.pop_back(); past.push_back (MixSnapshot::take (s, f.label)); f.apply (s); return true; }
}
