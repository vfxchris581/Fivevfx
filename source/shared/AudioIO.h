// FIVE CLICK MIX — audio file import/export and session files (JUCE side)
#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include "../mixing/AutoMixer.h"

namespace fcm
{
struct ImportResult { std::shared_ptr<AudioData> audio; double fileRate = 0; juce::String error; };
/** Reads any supported file, folds >2 channels to the first two, converts to the session rate with
    the 120 dB sinc resampler. Long files are stored in a memory-mapped float cache instead of RAM. */
ImportResult importAudio (const juce::File& f, double sessionRate);
/** Sample rate of a file without decoding it, 0 if unreadable. */
double probeSampleRate (const juce::File& f);
bool isAudioFile (const juce::File& f);
/** Removes cache files left behind by a crash. Live ones delete themselves; other instances are not disturbed. */
void clearAudioCache();
juce::File newCacheFile();
/** Maps raw float cache files (right may be none = mono). The result deletes them when released. */
std::shared_ptr<AudioData> mapCache (const juce::File& left, const juce::File& right, int64_t length, double rate);

enum class ExportFormat { wav16, wav24, wav32f, aiff24, flac24 };
struct ExportSettings { ExportFormat format = ExportFormat::wav24; double sampleRate = 0; };        // 0 = session rate
juce::String extensionFor (ExportFormat f);
juce::Result writeAudio (const juce::File& f, const std::vector<float>& l, const std::vector<float>& r, double rate, const ExportSettings& s);

juce::var paramsToVar (const ParamSet& p);
void varToParams (const juce::var& v, ParamSet& p); // unknown ids are ignored, missing ones get defaults: old sessions keep loading

struct AppState { Direction direction = Direction::balanced; double targetLufs = -12; int stepsDone = 0; double hostStart = 0; juce::String eqPlugin, compPlugin; /* Mix with: plug-in descriptions, empty = built-in */ };
juce::Result saveSession (const Session& s, const AppState& a, const MixReport& r, const juce::File& f);
juce::String sessionToText (const Session& s, const AppState& a, const MixReport& r, const juce::File& folder);
struct LoadedSession { std::shared_ptr<Session> session; AppState app; MixReport report; juce::StringArray missing; juce::Result result = juce::Result::ok(); };
/** rate > 0 loads the audio at that sample rate instead of the saved one. */
LoadedSession sessionFromText (const juce::String& text, const juce::File& folder, const std::function<void (double, juce::String)>& progress = {}, double rate = 0);
LoadedSession loadSession (const juce::File& f, const std::function<void (double, juce::String)>& progress = {});
}
