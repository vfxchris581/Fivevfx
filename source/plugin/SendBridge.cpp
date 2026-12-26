// FIVE CLICK MIX — track connection for DAWs without a routing API (Studio One and others): FIVE CLICK MIX Send on each track.
#include "DawBridge.h"
#include "Hub.h"
#include <map>
#include <set>
#include <array>

namespace fcm::plug
{
namespace
{
class SendBridge : public DawBridge
{
public:
    SendBridge() : h (hub::get()) { for (auto& b : buf) b.assign (4096, 0.0f); tape.assign (1 << 18, 0.0f); hub::burst(); take(); }
    ~SendBridge() override { if (mine()) { h.mixActive = 0; h.burstLane = -1; h.mix = 0; } }
    bool available() override { return true; }
    juce::String dawName() const override
    {
        const auto f = juce::File::getSpecialLocation (juce::File::hostApplicationPath).getFullPathName(); if (f.containsIgnoreCase ("Fender Studio") || f.containsIgnoreCase ("Studio Pro")) return "Fender Studio Pro"; const juce::PluginHostType t; if (t.type == juce::PluginHostType::StudioOne) return "Studio One"; const juce::String d (t.getHostDescription()); return d == "Unknown" || d.isEmpty() ? juce::String ("DAW") : d;
    }
    std::vector<app::LiveSource> sources() override
    {
        std::vector<app::LiveSource> v; if (! mine() || ! wanted) return v; const auto now = juce::Time::getMillisecondCounter();
        for (int i = 0; i < hub::kLanes; ++i) { auto& l = h.lanes[i]; if (l.owner.load() == 0 || l.id[0] == 0) { seen[i] = 0; continue; } if (l.active.load()) seen[i] = juce::jmax<juce::uint32> (1, now); if (seen[i] == 0 || now - seen[i] > 5000) continue; const juce::String id (juce::CharPointer_UTF8 (l.id)); if (ids[i] != id) { ids[i] = id; const auto d = known.find (id); rd[i].delay = d == known.end() ? 0 : (int64_t) std::llround (d->second * fs); measured[i] = false; } v.push_back ({ i + 1, id.toStdString(), juce::String (juce::CharPointer_UTF8 (l.name)).toStdString(), rd[i].delay.load() }); }
        return v;
    }
    juce::String connect (const juce::String&) override
    {
        if (! take()) return "Another FIVE CLICK MIX in this song is already using the Sends. Remove it, or use that one."; wanted = true; h.connected = 1; int n = 0; for (auto& l : h.lanes) n += l.owner.load() != 0 && l.active.load() != 0; if (n > 0) return {};
        return "Add the plugin \"FIVE CLICK MIX Send\" to every track you want to mix, as the last effect on the track.\n\nThe tracks then appear here by themselves. You can copy one Send to the other tracks. FIVE CLICK MIX itself stays on the main output.";
    }
    juce::String disconnect() override { wanted = false; if (mine()) h.connected = 0; return {}; }
    void play() override {} void stop() override {} double songLength() override { return 0; }

    // ---- audio ----
    void prepare (double rate) override { fs = rate; for (int i = 0; i < hub::kLanes; ++i) { rd[i].reset(); if (const auto d = known.find (ids[i]); d != known.end()) rd[i].delay = (int64_t) std::llround (d->second * fs); } if (mine()) h.mixActive = 1; }
    void released() override { if (mine()) h.mixActive = 0; }
    bool fetch (const float** live, int n, int64_t pos, bool playing) noexcept override
    {
        if (h.mix.load() != me || ! wanted.load() || n > 4096) return false; bool any = false; for (int i = 0; i < hub::kLanes; ++i) { auto& l = h.lanes[i]; if (l.owner.load() == 0 || l.active.load() == 0) { rd[i].reset(); continue; } rd[i].read (l, buf[(size_t) i * 2].data(), buf[(size_t) i * 2 + 1].data(), n, pos, playing); live[2 * i + 2] = buf[(size_t) i * 2].data(); live[2 * i + 3] = buf[(size_t) i * 2 + 1].data(); any = true; } return any;
    }
    bool input (const float* L, const float* R, int n, int64_t pos, bool playing) noexcept override
    {
        if (h.mix.load() == me) h.beat.fetch_add (1);
        if (playing) { float pk = 0; for (int i = 0; i < n; ++i) pk = juce::jmax (pk, std::abs (L[i]), std::abs (R[i])); if (! recording.load()) { if (pk > 1.0e-3f) loud = true; heard.fetch_add (n); } }
        rolling = playing; if (! recording.load (std::memory_order_acquire)) return busyCal.load(); int64_t k = tapeLen.load (std::memory_order_relaxed); if (! playing || (k > 0 && tapePos.load() + k != pos)) { broken = true; return true; } if (k == 0) tapePos = pos; const int m = (int) juce::jmin<int64_t> (n, (int64_t) tape.size() - k); for (int i = 0; i < m; ++i) tape[(size_t) (k + i)] = 0.5f * (L[i] + R[i]); tapeLen.store (k + m, std::memory_order_release); return true;
    }

    // ---- message thread, 30 Hz ----
    void listening (bool on) override { if (on) { listen = true; for (auto& m : measured) m = false; } else { listen = false; for (int i = 0; i < hub::kLanes; ++i) if (fresh.count (i)) apply (i, fresh[i]); fresh.clear(); } }
    void service() override
    {
        if (! mine() && ! take()) return; if (h.connected.load() != (wanted ? 1 : 0)) h.connected = wanted ? 1 : 0; const bool roll = rolling.load();
        if (roll && ! was) { startAt = juce::Time::getMillisecondCounter(); if (quiet() && ! listen) for (auto& m : measured) m = false; loud = false; heard = 0; } was = roll; // silent input: a new check costs nothing, so changed amp sims are noticed on every play
        if (! roll) { stopCal(); return; } if (cal < 0) { if (juce::Time::getMillisecondCounter() - startAt < 200 || ! (listen || first() || quietBefore)) return; for (int i = 0; i < hub::kLanes; ++i) if (! measured[i] && h.lanes[i].owner.load() != 0 && h.lanes[i].active.load() != 0 && ids[i].isNotEmpty()) { startCal (i); return; } busyCal = false; return; }
        auto& l = h.lanes[cal]; const int reach = (int) (0.5 * fs); if (broken.load() || juce::Time::getMillisecondCounter() - calAt > 4000 || l.owner.load() == 0) { const int c = cal; stopCal(); if (++tries[c] >= 3) { measured[c] = true; lost.insert (c); } return; }
        if (l.burstDone.load (std::memory_order_acquire) != h.burstSerial.load()) return; const int64_t t0 = tapePos.load(), len = tapeLen.load (std::memory_order_acquire), at = l.burstPos.load() - t0; if (len < at + reach + hub::kBurst && len < (int64_t) tape.size()) return; recording = false;
        const auto& code = hub::burst(); double best = 0, sum = 0; int64_t where = 0, count = 0; for (int64_t q = juce::jmax<int64_t> (0, at - reach); q + hub::kBurst <= len && q <= at + reach; ++q) { double c = 0; for (int i = 0; i < hub::kBurst; ++i) c += tape[(size_t) (q + i)] * code[(size_t) i]; sum += c * c; ++count; if (std::abs (c) > std::abs (best)) { best = c; where = q - at; } }
        const double floor = std::sqrt (juce::jmax (1e-20, (sum - best * best) / (double) juce::jmax<int64_t> (1, count - 1))); const int c = cal; stopCal(); if (count > 100 && std::abs (best) > 7 * floor && std::abs (best) > 0.005) { measured[c] = true; tries[c] = 0; lost.erase (c); if (listen) fresh[c] = where; else apply (c, where); } else if (++tries[c] >= 3) { measured[c] = true; lost.insert (c); }
    }
    juce::String notice() override
    {
        juce::StringArray n; for (int i : lost) if (h.lanes[i].owner.load() != 0) n.add (juce::String (juce::CharPointer_UTF8 (h.lanes[i].name))); lost.clear(); return n.isEmpty() ? juce::String() : "The timing of these tracks could not be checked: " + n.joinIntoString (", ") + ".\n\nMake sure they are not muted, their faders are up, and they play into the main output where FIVE CLICK MIX is. Then press Analyze again.";
    }
    juce::var state() const override { auto* o = new juce::DynamicObject(); o->setProperty ("on", wanted.load()); auto* d = new juce::DynamicObject(); for (auto& k : known) d->setProperty (k.first, k.second); o->setProperty ("delays", d); return o; }
    void setState (const juce::var& v) override { if (! v.isObject()) return; wanted = (bool) v.getProperty ("on", true); if (auto* d = v["delays"].getDynamicObject()) for (auto& p : d->getProperties()) known[p.name.toString()] = p.value; for (auto& i : ids) i = {}; }
private:
    bool mine() const { return h.mix.load() == me; } bool take() { uint64_t none = 0; if (mine() || h.mix.compare_exchange_strong (none, me)) { h.connected = wanted ? 1 : 0; if (fs > 0 && ! mineOnce) { mineOnce = true; h.burstLane = -1; } if (fs > 0) h.mixActive = 1; return true; } return false; }
    bool first() const { for (int i = 0; i < hub::kLanes; ++i) if (ids[i].isNotEmpty() && ! measured[i] && known.count (ids[i]) == 0 && h.lanes[i].owner.load() != 0) return true; return false; }
    bool quiet() { if (heard.load() > (int64_t) (2 * fs)) quietBefore = ! loud.load(); return quietBefore; }
    void apply (int i, int64_t d) { rd[i].delay = d; if (ids[i].isNotEmpty()) known[ids[i]] = (double) d / fs; }
    void startCal (int i) { busyCal = true; cal = i; calAt = juce::Time::getMillisecondCounter(); tapeLen = 0; broken = false; h.burstLane = i; recording.store (true, std::memory_order_release); h.burstSerial.fetch_add (1, std::memory_order_acq_rel); }
    void stopCal() { recording = false; if (cal >= 0) h.burstLane = -1; cal = -1; if (! rolling.load()) busyCal = false; }

    hub::Hub& h; const uint64_t me = hub::newOwner(); std::atomic<bool> wanted { true }; bool mineOnce = false; double fs = 0; hub::Reader rd[hub::kLanes]; std::array<std::vector<float>, hub::kLanes * 2> buf; juce::String ids[hub::kLanes]; juce::uint32 seen[hub::kLanes] {}; std::map<juce::String, double> known; // delay in seconds by Send
    bool measured[hub::kLanes] {}; int tries[hub::kLanes] {}; std::map<int, int64_t> fresh; std::set<int> lost; int cal = -1; juce::uint32 calAt = 0, startAt = 0; bool listen = false, was = false, quietBefore = false; std::vector<float> tape; std::atomic<int64_t> tapePos { 0 }, tapeLen { 0 }, heard { 0 }; std::atomic<bool> recording { false }, broken { false }, busyCal { false }, rolling { false }, loud { false };
};
}
std::unique_ptr<DawBridge> makeSendBridge() { return std::make_unique<SendBridge>(); }
}
