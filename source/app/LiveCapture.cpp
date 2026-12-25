#include "DawLink.h"

namespace fcm::app
{
LiveCapture::LiveCapture (std::vector<int> pairs, double sr) : Thread ("live capture"), fs (sr)
{
    for (int p : pairs) { auto l = std::make_unique<Lane>(); l->pair = p; for (int c = 0; c < 2; ++c) { l->file[c] = newCacheFile(); l->out[c] = std::make_unique<juce::FileOutputStream> (l->file[c], 1 << 16); if (! l->out[c]->openedOk()) diskError = true; l->ring[c].assign (kRing, 0.0f); } lanes.push_back (std::move (l)); }
    startThread();
}
LiveCapture::~LiveCapture() { stopThread (5000); for (auto& l : lanes) for (int c = 0; c < 2; ++c) if (l->file[c] != juce::File()) { l->out[c].reset(); l->file[c].deleteFile(); } }
void LiveCapture::push (const float* const* in, int offset, int n, int64_t pos) noexcept
{
    if (ended.load() || overrun.load() || diskError.load() || in == nullptr) return; const int64_t w = written.load (std::memory_order_relaxed);
    if (start.load() < 0) { start = juce::jmax<int64_t> (0, pos); expect = pos; }
    if (std::abs (pos - expect) > 64) { ended = true; return; }       // the DAW looped or jumped: the pass is over
    if (w + n - drained.load (std::memory_order_acquire) > kRing) { overrun = true; return; }
    for (auto& l : lanes) for (int c = 0; c < 2; ++c) { const float* s = in[l->pair * 2 + c]; auto* r = l->ring[c].data(); const int at = (int) (w & (kRing - 1)), k = juce::jmin (n, kRing - at); if (s) { std::memcpy (r + at, s + offset, (size_t) k * 4); std::memcpy (r, s + offset + k, (size_t) (n - k) * 4); } else { std::fill (r + at, r + at + k, 0.0f); std::fill (r, r + n - k, 0.0f); } }
    expect = pos + n; written.store (w + n, std::memory_order_release);
}
void LiveCapture::run() { while (! threadShouldExit()) { drain(); wait (60); } }
void LiveCapture::drain()
{
    const int64_t w = written.load (std::memory_order_acquire); while (readPos < w) { const int at = (int) (readPos & (kRing - 1)), k = (int) juce::jmin<int64_t> (w - readPos, kRing - at); for (auto& l : lanes) { for (int c = 0; c < 2; ++c) { auto* r = l->ring[c].data() + at; for (int i = 0; i < k; ++i) if (! std::isfinite (r[i])) r[i] = 0; if (! l->out[c]->write (r, (size_t) k * 4)) diskError = true; } if (l->same) l->same = std::memcmp (l->ring[0].data() + at, l->ring[1].data() + at, (size_t) k * 4) == 0; } readPos += k; drained.store (readPos, std::memory_order_release); }
}
std::vector<std::shared_ptr<AudioData>> LiveCapture::finish()
{
    ended = true; stopThread (5000); drain(); std::vector<std::shared_ptr<AudioData>> r; const int64_t n = readPos;
    for (auto& l : lanes) { for (auto& o : l->out) { o->flush(); if (o->getStatus().failed()) diskError = true; o.reset(); } if (l->same) { l->file[1].deleteFile(); l->file[1] = juce::File(); } r.push_back (n > 0 && ! diskError ? mapCache (l->file[0], l->file[1], n, fs) : nullptr); if (r.back()) l->file[0] = l->file[1] = juce::File(); } return r; // the AudioData now owns (and later deletes) the files
}
}
