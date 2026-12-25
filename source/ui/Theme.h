// FIVE CLICK MIX — look and feel shared by the app and the plug-in
#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "../engine/Session.h"

namespace fcm::ui
{
namespace col
{
const juce::Colour bg (0xff15171b), panel (0xff1e2127), panelHi (0xff292d35), line (0xff363b45), text (0xffe9ebef), dim (0xff949baa), accent (0xffffb020), good (0xff4fd08a), warn (0xffffb020), bad (0xffff5a4f), blue (0xff5aa9ff);
}
juce::Colour busColour (BusKind b);
juce::String formatValue (const ParamInfo& p, float v);

class Theme : public juce::LookAndFeel_V4
{
public:
    Theme();
    void drawRotarySlider (juce::Graphics&, int, int, int, int, float, float, float, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int, int, int, int, float, float, float, juce::Slider::SliderStyle, juce::Slider&) override;
    int getSliderThumbRadius (juce::Slider&) override { return 11; }
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool, bool) override;
    void drawComboBox (juce::Graphics&, int, int, bool, int, int, int, int, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::Font (juce::FontOptions (13.0f)); }
    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return juce::Font (juce::FontOptions (juce::jmin (14.0f, (float) h * 0.55f), juce::Font::bold)); }
};
inline juce::Font font (float h, bool bold = false) { return juce::Font (juce::FontOptions (h, bold ? juce::Font::bold : juce::Font::plain)); }
/** Meter ballistics + drawing helper: -60..+6 dB. */
float meterPos (float db) noexcept;
void drawMeter (juce::Graphics&, juce::Rectangle<float>, float levelDb, float holdDb);
struct MeterState { float level = -100, hold = -100; int holdCount = 0; void feed (float peakLin) noexcept; };
}
