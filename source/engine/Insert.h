// FIVE CLICK MIX — insert slots for third-party processors (framework-free interface; the VST3 host lives in source/host)
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace fcm
{
/** One knob of a third-party plug-in. units: its displayed value (Hz, dB, ms, ratio) at evenly spaced positions; empty when unreadable. mirrors: the same knob for the other channel. */
struct Control { int index = -1; std::vector<double> units; std::vector<int> mirrors; double toNorm (double value) const; double at (double norm) const; };
struct ControlMap
{
    struct Band { Control freq, gain, q, on, type; double onAt = 1; bool bandwidth = false; double fixedHz = 0; /* graphic EQ: a gain knob at one frequency, no freq control */ double typeAt[3] = { -1, -1, -1 }; std::string name; }; // typeAt: bell, low shelf, high shelf
    std::vector<Band> bands; Control threshold, ratio, attack, release, output; std::string thresholdName; int compOn = -1, master = -1;
};
struct InsertProcessor
{
    virtual ~InsertProcessor() = default;
    virtual void prepare (double sampleRate, int maxBlock) = 0;                                   // message thread; safe while process() runs
    virtual double rate() const noexcept = 0; virtual int latency() const noexcept = 0; virtual void reset() = 0;
    virtual void process (double* L, double* R, int n, int64_t songPos, bool playing) noexcept = 0; // audio or render thread
    /** An independent copy with the current settings for rendering and measuring, so the audible one is never disturbed. May block a background thread. */
    virtual std::shared_ptr<InsertProcessor> offlineTwin() = 0;
    virtual std::string save() = 0; virtual std::string displayName() const = 0;
    // ---- knobs, for the automatic mix ----
    virtual const ControlMap* controls() const { return nullptr; } virtual void setControl (int, float) {} virtual float getControl (int) const { return 0; } virtual std::vector<int> unnamedKnobs() const { return {}; } /* continuous controls worth trying when names say nothing */ virtual std::vector<ControlMap::Band> learned() const { return {}; } virtual void learn (std::vector<ControlMap::Band>) {} virtual void enable (bool) {} virtual bool enabled() const { return true; }
    virtual std::vector<float> allControls() const { return {}; } virtual void setAllControls (const std::vector<float>&) {}
};
constexpr int kInserts = 6;
enum InsertRole { adds = 0, replacesEq, replacesComp, replacesDeEsser, replacesGate, replacesSaturation, insertRoleCount };
struct InsertSlot { std::shared_ptr<InsertProcessor> proc; int role = adds; std::string saved; bool automatic = true; /* the five steps set its knobs (EQ and compressor) */ bool ready = false; /* ... and have done so: until then the built-in tool keeps working */ bool placed = false; /* put here by Mix with */ std::string note; /* what the last step did with it */ }; // saved: description + settings from the session file until the plug-in is created
using InsertRack = std::array<InsertSlot, kInserts>;
}
