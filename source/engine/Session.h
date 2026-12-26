// FIVE CLICK MIX — session model: tracks, automatically created buses, effects, master.
// Edited on the message thread; the audio engine only sees ParamSets (atomics) and an
// immutable graph that is swapped in without locks.
#pragma once
#include "../dsp/ChannelStrip.h"
#include "Insert.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fcm
{
struct TrackAnalysis;

enum class Role { kick, snare, tom, hihat, overhead, room, percussion, drumLoop, bass, rhythmGuitar, leadGuitar, acousticGuitar, keys, synth, strings, leadVocal, backingVocal, fx, other, count };
const char* roleName (Role r) noexcept;
const char* roleId (Role r) noexcept;
Role roleFromId (const std::string& id) noexcept;

enum class BusKind { drums, bass, guitars, keys, vocals, other, count };
const char* busName (BusKind b) noexcept;
BusKind busForRole (Role r) noexcept;

/** Decoded audio at session rate, 32-bit float. Either owned in RAM or a view of a
    memory-mapped cache file (kept alive by holder) so 100-track sessions fit in memory. */
struct AudioData
{
    int channels = 0; int64_t length = 0; double sampleRate = 48000;
    const float* ch[2] { nullptr, nullptr };
    std::vector<float> ram[2];
    std::shared_ptr<void> holder;
    static std::shared_ptr<AudioData> fromBuffers (std::vector<float> l, std::vector<float> r, double fs);
};

struct Channel
{
    explicit Channel (int i, std::string n) : id (i), name (std::move (n)), strip (sp::layout()), mix (mp::layout()) {}
    virtual ~Channel() = default;
    int id; std::string name;
    ParamSet strip, mix;
    StripMeters meters;
    std::atomic<float> postPeakL { 0 }, postPeakR { 0 }, postMsL { 0 }, postMsR { 0 };
    InsertRack inserts; // after the strip, before the fader
    bool replaced (int role) const { for (auto& i : inserts) if ((i.proc || ! i.saved.empty()) && i.role == role && (i.ready || ! (i.automatic && (role == replacesEq || role == replacesComp)))) return true; return false; }
    /** Built-in modules whose job a third-party insert has taken over stay switched off. */
    void applyReplacements() { static const int sw[insertRoleCount] = { -1, sp::eqOn, sp::compOn, sp::deOn, sp::gateOn, sp::satOn }; for (int r = 1; r < insertRoleCount; ++r) if (replaced (r))
    {
        bool dialled = false; for (auto& i : inserts) dialled |= i.role == r && i.automatic && i.ready; if (r != replacesEq || ! dialled) { strip.set (sw[r], 0); continue; }
        for (int b = 0; b < kEqBands; ++b) if (std::abs (strip.get (sp::eq (b, sp::eGain))) >= 0.05f && ! strip.on (sp::eq (b, sp::eDynOn))) strip.set (sp::eq (b, sp::eOn), 0); // your EQ has these; bands that react to the music stay built in
    } }
    /** The built-in tool takes its job back from a slot that is being emptied. */
    void takeBack (const InsertSlot& i) { if (! i.automatic || ! i.ready) return; if (i.role == replacesEq) { strip.set (sp::eqOn, 1); for (int b = 0; b < kEqBands; ++b) strip.set (sp::eq (b, sp::eOn), 1); } else if (i.role == replacesComp && i.proc && i.proc->enabled()) strip.set (sp::compOn, 1); }
};

struct Track : Channel
{
    using Channel::Channel;
    std::shared_ptr<const AudioData> audio; std::string file; int64_t offset = 0;
    int input = 0; std::string liveId, liveName; int64_t liveDelay = 0;  // > 0: stereo pair of a connected DAW track; audio then holds what was heard during Analyze
    Role role = Role::other; bool roleByUser = false; float roleConfidence = 0; std::string roleReason;
    float priority = 3;      // 1..5, user-adjustable instrument priority
    bool locked = false;     // the automatic mixer leaves locked tracks alone
    BusKind bus = BusKind::other;
    int duckKey = 0;         // id of the track keying this track's ducker, 0 = none
    std::shared_ptr<const TrackAnalysis> analysis;
};

struct Bus : Channel { Bus (int i, BusKind k) : Channel (i, busName (k)), kind (k) {} BusKind kind; int duckKeyBus = -1; bool used = false; };

struct Session
{
    Session();
    double sampleRate = 48000, bpm = 0; std::string title = "Untitled";
    std::vector<std::shared_ptr<Track>> tracks;
    std::vector<std::shared_ptr<Bus>> buses;             // one per BusKind, always present; "used" shows them
    std::shared_ptr<Channel> reverbReturn, delayReturn, master;
    ParamSet reverb { rp::layout() }, delay { dp::layout() }, limiter { lp::layout() };
    int nextId = 100;

    std::shared_ptr<Track> addTrack (std::string name, std::shared_ptr<const AudioData> a);
    std::shared_ptr<Track> find (int id) const;
    int64_t length() const;
    void updateBusUse();
};

/** Complete copy of every mix decision: undo/redo, A/B and "revert to my mix". */
struct MixSnapshot
{
    struct T { int id; Role role; bool byUser; BusKind bus; int key; float prio; bool locked; std::vector<float> strip, mix; };
    std::string label; std::vector<T> tracks; std::vector<std::vector<float>> busStrip, busMix; std::vector<int> busKey;
    struct Slot { std::weak_ptr<InsertProcessor> proc; std::vector<float> knobs; bool on, ready; }; std::vector<Slot> slots; // plug-in settings, not part of ==
    std::vector<float> rev, dly, lim, mStrip, mMix, rrStrip, rrMix, drStrip, drMix;
    static MixSnapshot take (const Session&, std::string label);
    void apply (Session&) const;
    bool operator== (const MixSnapshot& o) const;
};

class UndoHistory
{
public:
    /** Call BEFORE a change. */
    void push (const Session& s, std::string label) { push (MixSnapshot::take (s, std::move (label))); }
    void push (MixSnapshot before) { past.push_back (std::move (before)); future.clear(); if (past.size() > 100) past.erase (past.begin()); }
    bool undo (Session& s); bool redo (Session& s);
    bool canUndo() const { return ! past.empty(); } bool canRedo() const { return ! future.empty(); }
    std::string undoLabel() const { return past.empty() ? "" : past.back().label; }
    void clear() { past.clear(); future.clear(); }
private:
    std::vector<MixSnapshot> past, future;
};
}
