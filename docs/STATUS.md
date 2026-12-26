# Status

Version 0.6, 25 December 2026. New: FIVE CLICK MIX Send connects tracks in Studio One and other DAWs. Graphic EQs and EQs with nameless knobs can be set too; your plug-ins take the place of the built-in EQ and compressor panels. New: load your own VST3 plug-ins into every channel, and let the five steps mix with your EQ and compressor.

## Working, with DSP, controls, saving and automated tests

- All processors in the brief: six-band parametric and dynamic EQ, multiband, compressor, de-esser, gate, transient designer, saturation, harmonic exciter, imaging, mid/side EQ, reverb, delay, clipper, true-peak limiter, frequency-selective ducking.
- Five-step workflow with undo, cancel, keep (lock) and priorities.
- Analysis, instrument recognition, masking model, frequency ownership, automatic buses.
- Mixer, strip editor, waveforms, loops, insight view, session files, export with stems.
- VST3 and AU strip with host automation, state recall, presets, sidechain and linked instances.
- Full-application plug-in: transport sync, rate conversion, latency compensation and project recall, tested against a simulated DAW.
- Live REAPER tracks: connect, listen, mix, save, reopen, disconnect and undo are tested in a real REAPER (Linux) on each push.
- 44.1 to 192 kHz.

- Your own VST3 plug-ins: six slots on every track, bus, return and the master. Delay is compensated everywhere and reported to the DAW; settings are saved with the project; exports and the automatic mix run through them.
- Mix with: Build, Mix and Finalize set the frequency, gain and Q of your EQ, and the threshold, ratio, attack, release and output of your compressor, on every track. Each result is measured through the plug-in. Tested with our own Strip (each push) and, on Linux, with EQs and compressors from ZamAudio and LSP.

## Limits you should know

- Mixing with a plug-in needs an EQ whose knobs other programs can see (parametric, graphic, or nameless knobs found by measuring), or a compressor with one threshold, input or amount knob. FIVE CLICK MIX tries each plug-in when you choose it and says so if it cannot. Commercial plug-ins (FabFilter, Waves, SSL, UAD...) have not been tested here.
- Only EQ and compressor are set automatically. De-essers, gates, saturation, reverbs and multiband compressors can be loaded, and you set them. EQ bands that react to the music stay with the built-in EQ.
- Hosted plug-ins run inside the DAW's process: one that crashes takes the DAW with it, and is left out the next time. Each is loaded twice (one copy for measuring and exporting), which doubles its memory.
- Intel-only plug-ins do not load in a DAW running natively on Apple Silicon. Instruments and Audio Units are not accepted in the slots.

- **No listening tests yet.** Sound quality has been measured, not judged by ear. The automatic mixer has been run on one real song (four stems, 6 seconds) and one synthetic 11-track song. It needs tuning on real multitrack sessions.
- Recognition from audio alone is moderate; see [ANALYSIS](ANALYSIS.md).
- 100 tracks at 48 kHz (EQ and compressor on all, saturation on a third) used 54 to 59 % of the real-time budget on average with one helper thread on the Linux, Mac and Windows build machines, and 84 to 95 % without. The Mac build machine had single blocks at 168 %, which would be an audible dropout at a 512-sample buffer. Older dual-core Macs will manage fewer tracks.
- Saturation at 176.4 and 192 kHz runs without extra oversampling.
- Builds are not signed with an Apple or Microsoft certificate, so both systems warn on first start.
- Studio One itself has not been run by the automated tests. The Send connection is tested in a simulated DAW (three ways of reporting time, track delays, loops, jumps, reopening) and in a real REAPER whose routing API is ignored. The REAPER tests run on Linux, not on a Mac.
- Connected tracks get about 10 ms of extra latency while monitoring through the mix.
- One instance mixes up to 31 live tracks.
- macOS 10.13 is the build target. It has not been run on a machine that old.

## Remaining work

1. Tune directions and role levels on real multitracks, by ear and against reference mixes.
2. Test in Logic, Cubase, Ableton Live and Studio One.
3. Trained instrument classifier with an independent test set.
4. Fader automation in the application and the full plug-in.
5. Vectorised strips (SSE/AVX/NEON) for more tracks.
6. Code signing and notarisation.
