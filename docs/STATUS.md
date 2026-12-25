# Status

Version 0.2, 25 December 2026. New: the whole application as a VST3 / AU plug-in; the engine now idles when stopped; reopened sessions keep manual edits when a later step is run.

## Working, with DSP, controls, saving and automated tests

- All processors in the brief: six-band parametric and dynamic EQ, multiband, compressor, de-esser, gate, transient designer, saturation, harmonic exciter, imaging, mid/side EQ, reverb, delay, clipper, true-peak limiter, frequency-selective ducking.
- Five-step workflow with undo, cancel, keep (lock) and priorities.
- Analysis, instrument recognition, masking model, frequency ownership, automatic buses.
- Mixer, strip editor, waveforms, loops, insight view, session files, export with stems.
- VST3 and AU strip with host automation, state recall, presets, sidechain and linked instances.
- Full-application plug-in: transport sync, rate conversion, latency compensation and project recall, tested against a simulated DAW.
- 44.1 to 192 kHz.

## Limits you should know

- **No listening tests yet.** Sound quality has been measured, not judged by ear. The automatic mixer has been run on one real song (four stems, 6 seconds) and one synthetic 11-track song. It needs tuning on real multitrack sessions.
- Recognition from audio alone is moderate; see [ANALYSIS](ANALYSIS.md).
- 100 tracks at 48 kHz (EQ and compressor on all, saturation on a third) used 54 to 59 % of the real-time budget on average with one helper thread on the Linux, Mac and Windows build machines, and 84 to 95 % without. The Mac build machine had single blocks at 168 %, which would be an audible dropout at a 512-sample buffer. Older dual-core Macs will manage fewer tracks.
- Saturation at 176.4 and 192 kHz runs without extra oversampling.
- Builds are not signed with an Apple or Microsoft certificate, so both systems warn on first start.
- Not tried in a real DAW yet; validated with pluginval and auval only.
- macOS 10.13 is the build target. It has not been run on a machine that old.

## Remaining work

1. Tune directions and role levels on real multitracks, by ear and against reference mixes.
2. Test in Logic, Cubase, Reaper, Ableton Live and Studio One.
3. Trained instrument classifier with an independent test set.
4. Fader automation in the application and the full plug-in.
5. Vectorised strips (SSE/AVX/NEON) for more tracks.
6. Code signing and notarisation.
