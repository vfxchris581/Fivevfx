# FIVE CLICK MIX

Automatic whole-song mixing in five steps: **Import, Analyze, Build, Mix, Finalize**. A standalone application plus a VST3 / Audio Unit channel strip, sharing one C++ DSP engine.

![Mixer](docs/images/1-mixer.png)

| | |
|---|---|
| Application | macOS 10.13+ (Intel and Apple Silicon), Windows 10/11 x64 |
| Plug-ins | FIVE CLICK MIX (the whole application in your DAW) and FIVE CLICK MIX Strip (one channel): VST3 on Mac and Windows, Audio Unit on Mac |
| Status | 0.6, connects to tracks in Studio One and other DAWs, mixes with your own VST3 EQ and compressor. See [STATUS](docs/STATUS.md) for what is and is not done |

## Download

Open the newest green run under **Actions** and take `FIVE-CLICK-MIX-macOS` (DMG) or `FIVE-CLICK-MIX-Windows` (installer).

## Build

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release
```

Needs CMake 3.22 and a C++17 compiler; JUCE 8.0.9 is fetched automatically (or pass `-DFCM_JUCE_PATH=`).

## Documentation

- [User guide](docs/USER_GUIDE.md)
- [Architecture](docs/ARCHITECTURE.md)
- [How analysis and automatic mixing work](docs/ANALYSIS.md)
- [Measurements](docs/MEASUREMENTS.md)
- [Status and remaining work](docs/STATUS.md)

## Licensing

JUCE 8 is dual-licensed: AGPLv3 or a commercial JUCE licence. Distributing closed-source binaries requires the commercial one. No licence has been chosen for this repository yet.
