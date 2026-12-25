#include "Link.h"

namespace fcm
{
static_assert (std::atomic<uint64_t>::is_always_lock_free && std::atomic<uint32_t>::is_always_lock_free, "shared memory needs lock-free atomics");
template <typename T> struct SeqBox // sequence lock over relaxed 32-bit words: torn reads are detected and retried
{
    static constexpr size_t W = (sizeof (T) + 3) / 4; std::atomic<uint32_t> seq; std::atomic<uint32_t> w[W];
    void write (const T& v) { uint32_t t[W] {}; std::memcpy (t, &v, sizeof (T)); const auto s = seq.load (std::memory_order_relaxed) | 1u; seq.store (s, std::memory_order_relaxed); std::atomic_thread_fence (std::memory_order_release); for (size_t i = 0; i < W; ++i) w[i].store (t[i], std::memory_order_relaxed); seq.store (s + 1, std::memory_order_release); }
    bool read (T& v) const { for (int n = 0; n < 50; ++n) { const auto a = seq.load (std::memory_order_acquire); if (a & 1) continue; uint32_t t[W]; for (size_t i = 0; i < W; ++i) t[i] = w[i].load (std::memory_order_relaxed); std::atomic_thread_fence (std::memory_order_acquire); if (seq.load (std::memory_order_relaxed) == a) { std::memcpy (&v, t, sizeof (T)); return true; } } return false; }
};
struct Link::Slot { std::atomic<uint64_t> owner; std::atomic<int64_t> beat; std::atomic<uint32_t> group, cmdLock; SeqBox<LinkRecord> rec; SeqBox<LinkCommand> cmd; };
struct Link::Shared { std::atomic<uint32_t> magic; uint32_t pad; Slot s[kSlots]; };
static constexpr uint32_t kMagic = 0xF1CE0001u + (uint32_t) (sizeof (LinkRecord) << 8) + (uint32_t) (sizeof (LinkCommand) << 16); // a changed layout never reads old memory
int64_t Link::now() { return juce::Time::currentTimeMillis(); }

Link::Link (const juce::File& f0)
{
    static std::atomic<uint32_t> n { 0 }; juce::Random r (juce::Time::getHighResolutionTicks() ^ (juce::int64) (juce::pointer_sized_int) this); me = ((uint64_t) (uint32_t) r.nextInt() << 32) | (uint64_t) (n.fetch_add (1) + 1);
    juce::File f = f0; if (f == juce::File()) { auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile (
       #if JUCE_MAC
        "Application Support/"
       #endif
        "FIVE CLICK MIX"); dir.createDirectory(); f = dir.getChildFile ("link-" + juce::String::toHexString ((int) kMagic) + ".bin"); }
    if (f.getSize() < (juce::int64) sizeof (Shared)) { juce::FileOutputStream o (f); if (! o.openedOk()) return; o.setPosition (f.getSize()); o.writeRepeatedByte (0, sizeof (Shared) - (size_t) f.getSize()); }
    map = std::make_unique<juce::MemoryMappedFile> (f, juce::MemoryMappedFile::readWrite); if (map->getData() == nullptr || map->getSize() < sizeof (Shared)) { map.reset(); return; }
    mem = static_cast<Shared*> (map->getData()); mem->magic.store (kMagic); if (! claim()) mem = nullptr;
}
Link::~Link() { if (mem && slot >= 0) { uint64_t e = me; mem->s[slot].owner.compare_exchange_strong (e, 0); } }
bool Link::claim()
{
    const auto t = now(); for (int i = 0; i < kSlots; ++i) { auto& s = mem->s[i]; uint64_t o = s.owner.load(); if (o != 0 && std::abs (t - s.beat.load()) < 10000) continue; if (s.owner.compare_exchange_strong (o, me)) { slot = i; s.group.store ((uint32_t) grp); s.beat.store (t); s.rec.seq.store ((s.rec.seq.load() + 2) & ~1u); s.rec.write ({}); LinkCommand c; if (s.cmd.read (c)) lastCmd = c.id; s.cmdLock.store (0); return true; } } return false;
}
void Link::heartbeat() { if (! mem) return; auto& s = mem->s[slot]; if (s.owner.load() != me) { slot = -1; if (! claim()) { mem = nullptr; return; } } mem->s[slot].beat.store (now()); }
void Link::setGroup (int g) { grp = g; if (mem) mem->s[slot].group.store ((uint32_t) g); }
void Link::publish (const LinkRecord& r) { heartbeat(); if (mem) mem->s[slot].rec.write (r); }
std::vector<Link::Peer> Link::peers()
{
    std::vector<Peer> v; if (! mem) return v; const auto t = now(); for (int i = 0; i < kSlots; ++i) { auto& s = mem->s[i]; if (s.owner.load() == 0 || (int) s.group.load() != grp || std::abs (t - s.beat.load()) > 5000) continue; Peer p { i, {}, i == slot }; if (s.rec.read (p.rec)) { p.rec.name[sizeof (p.rec.name) - 1] = 0; p.rec.role = juce::jlimit (0, (int) Role::count - 1, (int) p.rec.role); v.push_back (p); } } return v;
}
bool Link::send (int i, LinkCommand c)
{
    if (! mem || i < 0 || i >= kSlots) return false; auto& s = mem->s[i]; uint32_t z = 0; for (int n = 0; ! s.cmdLock.compare_exchange_strong (z, 1); ++n) { z = 0; if (n > 200) { s.cmdLock.store (0); } juce::Thread::sleep (1); } // several senders may target one slot
    LinkCommand old; c.id = (s.cmd.read (old) ? old.id : 0) + 1; s.cmd.write (c); s.cmdLock.store (0); return true;
}
bool Link::receive (LinkCommand& c) { if (! mem) return false; if (! mem->s[slot].cmd.read (c) || c.id == lastCmd) return false; lastCmd = c.id; return true; }
}
