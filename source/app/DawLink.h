// FIVE CLICK MIX — what the plug-in can ask of its DAW, and capture of live tracks for analysis
#pragma once
#include "../shared/AudioIO.h"

namespace fcm::app
{
constexpr int kLivePairs = 31; // stereo input pairs 1..31; pair 0 is the plug-in's own track

struct LiveSource { int pair; std::string id, name; int64_t delay = 0; }; // delay: samples by which the track's own song position runs ahead of the mix (measured)
/** Implemented for REAPER. Every call is made on the message thread. */
struct DawLink
{
    virtual ~DawLink() = default;
    virtual bool available() = 0; virtual juce::String dawName() const = 0;
    virtual std::vector<LiveSource> sources() = 0;                  // tracks currently routed into this instance
    virtual juce::String connect (const juce::String& direction) = 0; // returns a message for the user, empty = nothing to say
    virtual juce::String disconnect() = 0;
    virtual void play() = 0; virtual void stop() = 0; virtual double songLength() = 0;
    virtual juce::String takeCommand() { return {}; } virtual void publish (const juce::String&) {} virtual juce::String handoverDirection() { return {}; }
    virtual void listening (bool) {} virtual void service() {} /* 30 Hz */ virtual juce::String notice() { return {}; } virtual juce::var state() const { return {}; } virtual void setState (const juce::var&) {}
};

/** Records the connected tracks while the DAW plays. The audio thread only copies into a ring;
    a writer thread moves it to cache files that are then memory-mapped like imported audio. */
class LiveCapture : private juce::Thread
{
public:
    LiveCapture (std::vector<int> pairs, double sampleRate); ~LiveCapture() override;
    void push (const float* const* in, int offset, int n, int64_t songPos) noexcept; // audio thread
    int64_t recorded() const noexcept { return written.load(); } int64_t startPos() const noexcept { return start.load(); } bool jumped() const noexcept { return ended.load(); } bool failed() const noexcept { return overrun.load() || diskError.load(); }
    /** Stops and returns one AudioData per pair (null where the file could not be read). */
    std::vector<std::shared_ptr<AudioData>> finish();
private:
    void run() override; void drain(); struct Lane { int pair; juce::File file[2]; std::unique_ptr<juce::FileOutputStream> out[2]; bool same = true; std::vector<float> ring[2]; };
    static constexpr int kRing = 1 << 18; std::vector<std::unique_ptr<Lane>> lanes; double fs; std::atomic<int64_t> written { 0 }, start { -1 }; int64_t readPos = 0, expect = 0; std::atomic<bool> ended { false }, overrun { false }, diskError { false };  std::atomic<int64_t> drained { 0 };
};
}
