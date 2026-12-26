// FIVE CLICK MIX — full channel-strip editor: EQ graph with live spectrum + module panels.
// The same component edits app channels and the plug-in; ParamTarget hides the difference.
#pragma once
#include "Theme.h"
#include "../analysis/Analysis.h"
#include <complex>

namespace fcm::ui
{
struct ParamTarget
{
    virtual ~ParamTarget() = default;
    virtual const ParamSet& params() const = 0;
    virtual void begin (int id) = 0; virtual void set (int id, float v) = 0; virtual void end (int id) = 0;
    void click (int id, float v) { begin (id); set (id, v); end (id); }
};

/** Knob, switch or menu bound to one parameter; refreshes itself when the value changes elsewhere. */
class ParamControl : public juce::Component, private juce::Timer
{
public:
    ParamControl (ParamTarget& t, int id, juce::String label = {}); ~ParamControl() override;
    void rebind (int newId); void resized() override; void paint (juce::Graphics&) override; int id() const { return pid; }
private:
    void timerCallback() override; void build(); void refresh (bool force);
    ParamTarget& target; int pid; juce::String name; std::unique_ptr<juce::Slider> knob; std::unique_ptr<juce::ToggleButton> toggle; std::unique_ptr<juce::ComboBox> combo; float shown = -1e9f; bool editing = false;
};

/** Lock-free tap of recent audio for the analyser display. */
class SpectrumTap
{
public:
    void push (const float* l, const float* r, int n) noexcept { int w = pos.load (std::memory_order_relaxed); for (int i = 0; i < n; ++i) { buf[(size_t) w].store (0.5f * (l[i] + r[i]), std::memory_order_relaxed); w = (w + 1) & 8191; } pos.store (w, std::memory_order_release); }
    void copy (float* d, int n) const noexcept { int w = (pos.load (std::memory_order_acquire) - n) & 8191; for (int i = 0; i < n; ++i) { d[i] = buf[(size_t) w].load (std::memory_order_relaxed); w = (w + 1) & 8191; } }
private: std::array<std::atomic<float>, 8192> buf {}; std::atomic<int> pos { 0 };
};

class EqGraph : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    EqGraph (ParamTarget& t, double sampleRate); std::function<void (int)> onSelect; int selected = 0; SpectrumTap* tap = nullptr; const BandArray* average = nullptr; double fs;
    void paint (juce::Graphics&) override; void mouseDown (const juce::MouseEvent&) override; void mouseDrag (const juce::MouseEvent&) override; void mouseUp (const juce::MouseEvent&) override; void mouseDoubleClick (const juce::MouseEvent&) override; void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
private:
    void timerCallback() override; float xOf (double f) const; double fOf (float x) const; float yOf (double db) const; double dbOf (float y) const; int hit (juce::Point<float>) const;
    ParamTarget& target; int drag = -1; uint32_t seen = 0; std::vector<float> spec; std::vector<std::complex<double>> fb;
};

class StripEditor : public juce::Component, private juce::Timer
{
public:
    StripEditor (std::unique_ptr<ParamTarget> t, double sampleRate, StripMeters* m, juce::Colour accent, juce::String title, std::vector<std::pair<std::unique_ptr<ParamTarget>, juce::String>> extras = {}, bool extrasFirst = true); ~StripEditor() override;
    EqGraph& graph() { return *eq; } void resized() override; void paint (juce::Graphics&) override;
    static juce::File presetDir();
    /** Covers the EQ (0) or compressor (1) with the user's own plug-in. active: it does the job; otherwise a notice above the built-in tool that still works. */
    struct Guest { juce::String name, text; bool active = false; std::function<void()> open, insist; bool operator== (const Guest& o) const { return name == o.name && text == o.text && active == o.active; } };
    void setGuest (int which, const Guest&);
private:
    class Cover; std::unique_ptr<Cover> cover[2]; class Module; void timerCallback() override; void presetMenu(); void loadPreset (const juce::var&); void selectBand (int b);
    std::unique_ptr<ParamTarget> target; std::vector<std::pair<std::unique_ptr<ParamTarget>, juce::String>> extra; StripMeters* meters; juce::Colour accent; juce::String title; std::unique_ptr<EqGraph> eq; juce::OwnedArray<ParamControl> bandCtl; std::unique_ptr<juce::ToggleButton> eqOn; juce::Viewport view; juce::Component holder; juce::OwnedArray<Module> modules; juce::TextButton presets { "Presets" }; juce::OwnedArray<ParamControl> io; juce::OwnedArray<juce::TextButton> bandBtn; std::unique_ptr<juce::FileChooser> chooser;
};
}
