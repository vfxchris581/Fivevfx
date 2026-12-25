#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "../app/DawLink.h"

namespace fcm::plug
{
struct DawBridge : app::DawLink { virtual juce::VST3ClientExtensions* extensions() { return nullptr; } };
std::unique_ptr<DawBridge> makeDawBridge();
}
