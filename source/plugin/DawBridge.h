#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "../app/DawLink.h"

namespace fcm::plug
{
struct DawBridge : app::DawLink { 
    virtual juce::VST3ClientExtensions* extensions() { return nullptr; }
    // for DAWs that cannot route tracks into the plug-in's inputs
    virtual void prepare (double) {} virtual void released() {}
    /** Audio thread, n <= 4096: fills live[2..63]. */
    virtual bool fetch (const float**, int, int64_t, bool) noexcept { return false; }
    /** Audio thread: sees the plug-in's own input; true while that input must not be heard (timing check). */
    virtual bool input (const float*, const float*, int, int64_t, bool) noexcept { return false; }
};
std::unique_ptr<DawBridge> makeSendBridge();
std::unique_ptr<DawBridge> makeDawBridge();
}
