// FIVE CLICK MIX — inter-plug-in communication.
//
// Participating instances share one memory-mapped file, so linking works between tracks in the
// same host process and also when the host sandboxes every plug-in in its own process. Each
// instance owns one slot (single writer) and publishes a sequence-locked record with its
// measurements; any instance can post a command to another slot's mailbox. Dead instances
// disappear by heartbeat. Only the message thread touches this memory, never the audio thread.
#pragma once
#include <juce_core/juce_core.h>
#include "../analysis/Analysis.h"

namespace fcm
{
struct LinkRecord { char name[48] {}; int32_t role = 0, analysed = 0, colour = 0; float priority = 3, lufs = -200, outGain = 0, lowPeakHz = 0, peakDb = -200; float bands[kBands] {}; }; // post-strip, before outGain
struct LinkCommand { uint32_t id = 0; int32_t flags = 0; float outGain = 0, duckFreq = 0, duckRange = 0, duckThr = 0, cutFreq = 0, cutGain = 0; }; // flags: 1 gain, 2 ducker, 4 cut

class Link
{
public:
    static constexpr int kSlots = 128;
    explicit Link (const juce::File& fileToUse = {}); ~Link();
    bool ok() const { return mem != nullptr; }
    void setGroup (int g); int group() const { return grp; }
    void publish (const LinkRecord& r);                 // also refreshes the heartbeat; call a few times per second
    void heartbeat();
    struct Peer { int slot; LinkRecord rec; bool self; };
    std::vector<Peer> peers();
    bool send (int slot, LinkCommand c);                // to another instance of the same group
    bool receive (LinkCommand& c);                      // newest command addressed to us, once
private:
    struct Slot; struct Shared; bool claim(); static int64_t now();
    std::unique_ptr<juce::MemoryMappedFile> map; Shared* mem = nullptr; int slot = -1, grp = 0; uint64_t me = 0; uint32_t lastCmd = 0;
};
}
