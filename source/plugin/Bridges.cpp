// REAPER can route tracks into the plug-in itself; every other DAW uses FIVE CLICK MIX Send.
#include "DawBridge.h"
namespace fcm::plug
{
std::unique_ptr<DawBridge> makeReaperBridge();
namespace
{
class AutoBridge : public DawBridge
{
public:
    juce::VST3ClientExtensions* extensions() override { return r->extensions(); }
    bool available() override { return true; } juce::String dawName() const override { return cur().dawName(); } std::vector<app::LiveSource> sources() override { return cur().sources(); }
    juce::String connect (const juce::String& d) override { return cur().connect (d); } juce::String disconnect() override { return cur().disconnect(); } void play() override { cur().play(); } void stop() override { cur().stop(); } double songLength() override { return cur().songLength(); }
    juce::String takeCommand() override { return r->takeCommand(); } void publish (const juce::String& t) override { r->publish (t); } juce::String handoverDirection() override { return cur().handoverDirection(); }
    void prepare (double f) override { fs = f; if (s) s->prepare (f); } void released() override { if (s) s->released(); } bool fetch (const float** l, int n, int64_t p, bool q) noexcept override { return s && ready.load() && s->fetch (l, n, p, q); } bool input (const float* L, const float* R, int n, int64_t p, bool q) noexcept override { return s && ready.load() && s->input (L, R, n, p, q); }
    void listening (bool on) override { cur().listening (on); } void service() override { cur().service(); } juce::String notice() override { return cur().notice(); } juce::var state() const override { return s ? s->state() : saved; } void setState (const juce::var& v) override { saved = v; if (s) s->setState (v); }
private:
    DawBridge& cur() const { static const bool forced = juce::SystemStats::getEnvironmentVariable ("FCM_DAW", "") == "sends"; if (! forced && r->available()) return *r; if (! s) { s = makeSendBridge(); s->setState (saved); if (fs > 0) s->prepare (fs); ready = true; } return *s; } // forced: the automated test uses REAPER as a DAW without routing API
    std::unique_ptr<DawBridge> r = makeReaperBridge(); mutable std::unique_ptr<DawBridge> s; mutable std::atomic<bool> ready { false }; juce::var saved; double fs = 0;
};
}
std::unique_ptr<DawBridge> makeDawBridge() { return std::make_unique<AutoBridge>(); }
}
