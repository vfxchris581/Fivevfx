#include "Theme.h"

namespace fcm::ui
{
juce::Colour busColour (BusKind b) { static const juce::uint32 c[] = { 0xfff2994a, 0xff9b7bff, 0xffff6b5e, 0xff3cc8c0, 0xffffd84d, 0xff8f98a8 }; return juce::Colour (c[(int) b]); }
juce::String formatValue (const ParamInfo& p, float v)
{
    if (p.kind == PKind::toggle) return v > 0.5f ? "On" : "Off"; if (p.kind == PKind::choice) return p.choices[(size_t) juce::jlimit (0, (int) p.choices.size() - 1, (int) v)];
    if (p.unit == "Hz") return v >= 1000 ? juce::String (v / 1000, v >= 10000 ? 1 : 2) + " kHz" : juce::String (juce::roundToInt (v)) + " Hz"; if (p.unit == "ms") return v < 10 ? juce::String (v, 2) + " ms" : juce::String (juce::roundToInt (v)) + " ms";
    if (p.unit == ":1") return juce::String (v, 1) + ":1"; if (p.unit == "%") return juce::String (juce::roundToInt (v)) + " %"; if (p.id == "fader" && v <= -89.9f) return "-inf"; if (p.id.rfind ("send", 0) == 0 && v <= -59.9f) return "off";
    if (p.id == "pan") return std::abs (v) < 0.5f ? "C" : (v < 0 ? "L" : "R") + juce::String (juce::roundToInt (std::abs (v))); return juce::String (v, p.unit.empty() ? 2 : 1) + (p.unit.empty() ? "" : " " + juce::String (p.unit));
}
Theme::Theme()
{
    auto s = getDarkColourScheme(); s.setUIColour (ColourScheme::windowBackground, col::bg); s.setUIColour (ColourScheme::widgetBackground, col::panelHi); s.setUIColour (ColourScheme::menuBackground, col::panel); s.setUIColour (ColourScheme::outline, col::line); s.setUIColour (ColourScheme::defaultText, col::text); s.setUIColour (ColourScheme::highlightedFill, col::accent.withAlpha (0.35f)); s.setUIColour (ColourScheme::defaultFill, col::accent); s.setUIColour (ColourScheme::menuText, col::text); setColourScheme (s);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack); setColour (juce::Slider::textBoxTextColourId, col::dim); setColour (juce::ResizableWindow::backgroundColourId, col::bg); setColour (juce::TextButton::buttonColourId, col::panelHi); setColour (juce::TextButton::buttonOnColourId, col::accent); setColour (juce::TextButton::textColourOnId, juce::Colours::black); setColour (juce::Label::textColourId, col::text); setColour (juce::ScrollBar::thumbColourId, col::line.brighter (0.2f)); setColour (juce::TooltipWindow::backgroundColourId, col::panelHi);
}
void Theme::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider& s)
{
    const auto r = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (3); const float d = juce::jmin (r.getWidth(), r.getHeight()), rad = d / 2 - 2; const auto c = r.getCentre(); const float an = a0 + pos * (a1 - a0); const auto acc = s.isEnabled() ? s.findColour (juce::Slider::rotarySliderFillColourId) : col::line;
    juce::Path tr; tr.addCentredArc (c.x, c.y, rad, rad, 0, a0, a1, true); g.setColour (col::line); g.strokePath (tr, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    const double mn = s.getMinimum(), mx = s.getMaximum(); const float zero = mn < 0 && mx > 0 ? (float) s.valueToProportionOfLength (0) : 0; const float z = a0 + zero * (a1 - a0); juce::Path v; v.addCentredArc (c.x, c.y, rad, rad, 0, juce::jmin (z, an), juce::jmax (z, an), true); g.setColour (acc); g.strokePath (v, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setGradientFill (juce::ColourGradient (col::panelHi.brighter (0.12f), c.x, c.y - rad, col::panelHi.darker (0.25f), c.x, c.y + rad, false)); g.fillEllipse (c.x - rad + 5, c.y - rad + 5, 2 * rad - 10, 2 * rad - 10); juce::Path p; p.addRoundedRectangle (-1.25f, -rad + 6, 2.5f, rad * 0.42f, 1.2f); g.setColour (s.isEnabled() ? col::text : col::dim); g.fillPath (p, juce::AffineTransform::rotation (an).translated (c.x, c.y));
}
void Theme::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float mn, float mx, juce::Slider::SliderStyle st, juce::Slider& s)
{
    if (st != juce::Slider::LinearVertical) { LookAndFeel_V4::drawLinearSlider (g, x, y, w, h, pos, mn, mx, st, s); return; }
    const float cx = (float) x + (float) w * 0.5f; g.setColour (juce::Colours::black.withAlpha (0.55f)); g.fillRoundedRectangle (cx - 2, (float) y, 4, (float) h, 2); g.setFont (font (9)); for (int db : { 12, 6, 0, -6, -12, -20, -30, -45 }) { const float ty = (float) s.getPositionOfValue (db); g.setColour (db == 0 ? col::dim : col::line); g.fillRect (cx - 9, ty - 0.5f, 5.0f, 1.0f); }
    const juce::Rectangle<float> k (cx - 11, pos - 11, 22, 22); g.setGradientFill (juce::ColourGradient (juce::Colour (0xffd5d9e0), cx, k.getY(), juce::Colour (0xff868d9a), cx, k.getBottom(), false)); g.fillRoundedRectangle (k, 3.5f); g.setColour (juce::Colours::black.withAlpha (0.75f)); g.fillRect (k.getX() + 2, pos - 0.75f, k.getWidth() - 4, 1.5f);
}
void Theme::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& c, bool over, bool down) { auto r = b.getLocalBounds().toFloat().reduced (0.5f); auto k = c; if (! b.isEnabled()) k = k.withMultipliedAlpha (0.45f); else if (down) k = k.darker (0.2f); else if (over) k = k.brighter (0.12f); g.setColour (k); g.fillRoundedRectangle (r, 5); if (b.hasKeyboardFocus (true)) { g.setColour (col::blue); g.drawRoundedRectangle (r, 5, 1.5f); } }
void Theme::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool) { auto r = b.getLocalBounds().toFloat(); auto sw = r.removeFromLeft (28).withSizeKeepingCentre (24, 13); const bool on = b.getToggleState(); g.setColour (on ? col::accent : col::line.brighter (over ? 0.2f : 0.0f)); g.fillRoundedRectangle (sw, 6.5f); g.setColour (on ? juce::Colours::black : col::dim); g.fillEllipse (on ? sw.getRight() - 11.5f : sw.getX() + 1.5f, sw.getY() + 1.5f, 10, 10); g.setColour (on ? col::text : col::dim); g.setFont (font (13, true)); g.drawText (b.getButtonText(), r, juce::Justification::centredLeft); }
void Theme::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& b) { g.setColour (b.isEnabled() ? col::panelHi : col::panelHi.withAlpha (0.5f)); g.fillRoundedRectangle (0.5f, 0.5f, (float) w - 1, (float) h - 1, 4); juce::Path p; const float x = (float) w - 13, y = (float) h * 0.5f; p.addTriangle (x - 4, y - 2, x + 4, y - 2, x, y + 3); g.setColour (col::dim); g.fillPath (p); }
float meterPos (float db) noexcept { return juce::jlimit (0.0f, 1.0f, db > -20 ? 0.5f + (db + 20) / 52.0f : (db + 60) / 80.0f); }
void drawMeter (juce::Graphics& g, juce::Rectangle<float> r, float db, float hold)
{
    g.setColour (juce::Colours::black.withAlpha (0.6f)); g.fillRoundedRectangle (r, 1.5f); auto b = r.reduced (1); const float h = b.getHeight() * meterPos (db); if (h > 0.5f) { juce::ColourGradient gr (col::good, 0, b.getBottom(), col::bad, 0, b.getY(), false); gr.addColour (0.62, col::good); gr.addColour (0.84, col::warn); g.setGradientFill (gr); g.fillRect (b.withTop (b.getBottom() - h)); }
    if (hold > -59) { const float y = b.getBottom() - b.getHeight() * meterPos (hold); g.setColour (hold > 0 ? col::bad : col::text.withAlpha (0.8f)); g.fillRect (b.getX(), y, b.getWidth(), 1.5f); }
}
void MeterState::feed (float p) noexcept { const float d = p > 1e-5f ? 20 * std::log10 (p) : -100.0f; level = juce::jmax (d, level - 1.6f); if (d >= hold) { hold = d; holdCount = 45; } else if (--holdCount < 0) hold = juce::jmax (-100.0f, hold - 1.2f); }
}
