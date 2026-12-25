# Measurements

Output of `fcm_dsp_tests` and `fcm_engine_tests` on a 2-core Linux cloud machine, 25 December 2026. Every line is measured on the shipped code; CI repeats them on each push.

```
== fastmath
  [PASS] fast log error (< 1e-05)                                                   2.5302e-07 dB
  [PASS] fast exp error (< 1e-05)                                                   1.3894e-06 dB
== eq_response
  [PASS] 44.1 kHz: worst error vs analog EQ, 20 Hz-20 kHz [type 0 f0 16000 at 10816 Hz] (< 1)      0.92901 dB
  [PASS] 48.0 kHz: worst error vs analog EQ, 20 Hz-20 kHz [type 0 f0 16000 at 19370 Hz] (< 1)      0.70192 dB
  [PASS] 88.2 kHz: worst error vs analog EQ, 20 Hz-20 kHz [type 0 f0 16000 at 6040 Hz] (< 0.3)      0.17599 dB
  [PASS] 96.0 kHz: worst error vs analog EQ, 20 Hz-20 kHz [type 0 f0 16000 at 6040 Hz] (< 0.3)      0.14372 dB
  [PASS] 176.4 kHz: worst error vs analog EQ, 20 Hz-20 kHz [type 0 f0 10000 at 19370 Hz] (< 0.3)     0.039305 dB
  [PASS] 192.0 kHz: worst error vs analog EQ, 20 Hz-20 kHz [type 0 f0 10000 at 19370 Hz] (< 0.3)     0.033125 dB
  [PASS] bell +6 dB @1 kHz through the strip (= 6 +/- 0.01)                                  6 dB
== cut_filters
  [PASS] HP -3 dB point (= -3.01 +/- 0.05)                                             -3.0103 dB
  [PASS] HP slope per octave (= 12 +/- 0.2)                                             12.025 dB
  [PASS] LP -3 dB point (= -3.01 +/- 0.05)                                             -3.0103 dB
  [PASS] HP -3 dB point (= -3.01 +/- 0.05)                                             -3.0103 dB
  [PASS] HP slope per octave (= 12 +/- 0.2)                                             12.025 dB
  [PASS] LP -3 dB point (= -3.01 +/- 0.05)                                             -3.0103 dB
== strip_transparency
  [PASS] 44.1 kHz default strip is bit-transparent (latency 93)                              0 
  [PASS] 48.0 kHz default strip is bit-transparent (latency 93)                              0 
  [PASS] 88.2 kHz default strip is bit-transparent (latency 85)                              0 
  [PASS] 96.0 kHz default strip is bit-transparent (latency 85)                              0 
  [PASS] 176.4 kHz default strip is bit-transparent (latency 0)                              0 
  [PASS] 192.0 kHz default strip is bit-transparent (latency 0)                              0 
  [PASS] oversampled path null, aligned to the reported latency (< -100)               -126.86 dB
  [PASS] oversampled path null, aligned to the reported latency (< -100)               -128.18 dB
  [PASS] oversampled path null, aligned to the reported latency (< -100)               -141.33 dB
== oversampler_response
  [PASS] 4x up/down ripple to 20 kHz (< 0.01)                                       3.8582e-05 dB
  [PASS] 4x up/down ripple to 20 kHz (< 0.01)                                        3.944e-05 dB
== saturation_aliasing
  [PASS] tape: worst alias, 4x oversampled (< -60)                                     -140.29 dB
  [PASS] tape: oversampling gain vs 1x (< -20)                                         -123.07 dB
  [PASS] tube: worst alias, 4x oversampled (< -60)                                     -133.31 dB
  [PASS] tube: oversampling gain vs 1x (< -20)                                         -114.91 dB
  [PASS] console: worst alias, 4x oversampled (< -60)                                  -108.62 dB
  [PASS] console: oversampling gain vs 1x (< -20)                                        -91.6 dB
== saturation_character
  [PASS] tape produces 3rd harmonic                                                    -35.288 dBc
  [PASS] tape is symmetric (no 2nd)                                                       -300 dBc
  [PASS]   small-signal gain stays at unity (= 0 +/- 0.05)                         -1.0872e-05 dB
  [PASS] tube produces 3rd harmonic                                                    -24.688 dBc
  [PASS] tube produces 2nd harmonic                                                    -21.241 dBc
  [PASS]   small-signal gain stays at unity (= 0 +/- 0.05)                          0.00026071 dB
  [PASS] console produces 3rd harmonic                                                 -21.771 dBc
  [PASS] console is symmetric (no 2nd)                                                    -300 dBc
  [PASS]   small-signal gain stays at unity (= 0 +/- 0.05)                         -5.3231e-05 dB
  [PASS] exciter generates 2nd harmonic above its corner                               -20.147 dBc
== clean_path_distortion
  [PASS] THD of the EQ/filter path (< -140)                                            -271.05 dB
  [PASS] idle noise with comp + saturation on (< -200)                                    -300 dBFS
== compressor
  [PASS] 4:1 @ -20 dB static curve (= -30 +/- 0.15)                                        -30 dB
  [PASS] 4:1 @ -20 dB static curve (= -17.5 +/- 0.15)                                  -17.526 dB
  [PASS] 4:1 @ -20 dB static curve (= -15 +/- 0.15)                                    -15.026 dB
  [PASS] attack: 63 % of the gain reduction after 20 ms (= 20 +/- 1)                    19.979 ms
  [PASS] mix 0 % is dry (< 1e-12)                                                            0 
== gate
  [PASS] closed gate attenuates by its range (= -120 +/- 0.1)                             -120 dB
  [PASS] open gate is unity (= -20 +/- 0.01)                                               -20 dB
== multiband
  [PASS] 3-band crossover sums flat (< 0.02)                                        9.7698e-06 dB
  [PASS] low band compressed (< -15)                                                   -24.504 dB
  [PASS] mid band untouched by the low band (= 0 +/- 0.3)                           -0.0016927 dB
== dynamic_eq_and_ducker
  [PASS] dynamic EQ idle below threshold (= -45 +/- 0.05)                                  -45 dB
  [PASS] dynamic EQ cuts near its range when loud (= -7 +/- 1)                           -6.82 dB
  [PASS] ducker: bass untouched without kick (= 0 +/- 0.05)                        -4.0502e-14 dB
  [PASS] ducker: 60 Hz ducked while kick plays (< -5)                                  -7.1172 dB
  [PASS] ducker: 900 Hz unaffected (= 0 +/- 0.2)                                     -0.035359 dB
== deesser_transient
  [PASS] de-esser ignores a vowel (= 0 +/- 0.05)                                   -8.9682e-14 dB
  [PASS] de-esser reduces sibilance (< -6)                                              -8.939 dB
  [PASS] transient attack raises the hit                                                14.622 dB
  [PASS] sustain raises the tail                                                            15 dB
== clipper_limiter
  [PASS] clipper holds -6 dB ceiling (< -5.8)                                          -6.0023 dB
  [PASS] limiter true peak at 44.1 kHz, ceiling -1 dBTP (< -0.95)                     -0.99978 dBTP
  [PASS] limiter true peak at 48.0 kHz, ceiling -1 dBTP (< -0.95)                     -0.99982 dBTP
  [PASS] limiter true peak at 88.2 kHz, ceiling -1 dBTP (< -0.95)                     -0.99994 dBTP
  [PASS] limiter true peak at 96.0 kHz, ceiling -1 dBTP (< -0.95)                     -0.99995 dBTP
  [PASS] limiter true peak at 176.4 kHz, ceiling -1 dBTP (< -0.95)                    -0.99999 dBTP
  [PASS] limiter true peak at 192.0 kHz, ceiling -1 dBTP (< -0.95)                    -0.99999 dBTP
== truepeak_loudness_resample
  [PASS] fs/4 sine, 45 deg phase: true peak (= -6.02 +/- 0.1)                          -5.9305 dBTP
  [PASS] BS.1770: 0 dBFS 997 Hz in one channel (= -3.01 +/- 0.05)                      -3.0103 LUFS
  [PASS] resampler error (< -100)                                                      -137.58 dB
  [PASS] resampler error (< -100)                                                      -136.03 dB
  [PASS] resampler error (< -100)                                                         -145 dB
== reverb_delay
  [PASS] reverb mid-band T60 for a 2.0 s setting (= 2 +/- 0.25)                         1.9448 s
  [PASS] reverb tail L/R correlation (< 0.25)                                        0.0036236 
  [PASS] delay echo position for 250 ms (= 250 +/- 0.1)                                 250.04 ms
== parameter_clicks
  [PASS] HF splash when changing trim (< -60)                                          -96.918 dBFS
  [PASS] HF splash when changing output (< -60)                                        -86.989 dBFS
  [PASS] HF splash when changing EQ gain (< -60)                                       -116.11 dBFS
  [PASS] HF splash when changing EQ freq (< -60)                                        -137.1 dBFS
  [PASS] HF splash when changing HP switch (< -60)                                     -112.94 dBFS
  [PASS] HF splash when changing compressor switch (< -60)                             -124.07 dBFS
  [PASS] HF splash when changing saturation switch (< -60)                             -130.63 dBFS
  [PASS] HF splash when changing multiband switch (< -60)                              -88.119 dBFS
  [PASS] HF splash when changing polarity (< -60)                                      -100.39 dBFS
  [PASS] HF splash when changing EQ type (< -60)                                       -81.666 dBFS
== block_size_independence
  [PASS] 64 vs 512 sample buffers give identical audio                                       0 
== robustness
  [PASS] 960 random settings on noise: no NaN/Inf                                            0 
  [PASS] ... and no runaway level (< 120)                                               49.507 dB
== cpu
  CPU per strip (% of one core @48k): mono EQ+comp 0.27, +saturation 1.00, stereo 1.83, stereo everything on 4.29
  [PASS] worst-case strip is real-time                                                  4.2916 %
== routing_null
  [PASS] export equals source at pan-law gain, latency compensated (< -130)            -144.04 dB
  [PASS] export length equals song length                                                48000 
  [PASS] hard left: left is unity (< 1e-06)                                         7.4498e-09 
  [PASS] hard left: right is silent (< -140)                                              -300 dB
== phase_coherent_paths
  [PASS] different buses + oversampled path cancel when inverted (band-limited noise edge excluded) (< -12)      -25.686 dB
  [PASS] 3 kHz cancels across paths (sample + phase aligned) (< -100)                  -111.15 dB
== solo_mute_key
  [PASS] kick keys the bass ducker even while the kick is not audible (< -7)           -8.8851 dB
  [PASS] solo removes the other track (< -80)                                          -223.24 dB
  [PASS] all muted is silent (< -200)                                                     -300 dB
== threads_and_realtime_match
  [PASS] 1 vs 4 threads render bit-identically                                               0 
  [PASS] real-time playback (odd buffer sizes) vs export (< -60)                         -67.8 dB
== transport_clicks
  [PASS] play, stop, seek and loop: HF splash (< -60)                                  -103.59 dBFS
== undo_history
  [PASS] edit changed the mix                                                                0 
  [PASS] undo restores every parameter exactly                                               0 
  [PASS] redo restores the edit exactly                                                      0 
== stems
  [PASS] bus + effect stems sum to the mix (clean master) (< -110)                      -154.6 dB
== hundred_tracks_cpu
  100 tracks, 512 buffer, 0 helper thread(s): average 71 %, worst block 116 % of real time
  [PASS] 100-track session measured                                                     71.176 %
  100 tracks, 512 buffer, 1 helper thread(s): average 54 %, worst block 74 % of real time
  [PASS] 100-track session measured                                                     54.342 %
== helpers_wake_up
  [PASS] every job runs exactly once                                                       960 
  [PASS] sleeping helpers take part after one-job batches                                  959 
== audio_thread_never_allocates
  [PASS] 400 callbacks with live edits, seeks and graph swaps: heap calls on the audio thread            0 
  [PASS] ... and all output finite                                                           0 
```
