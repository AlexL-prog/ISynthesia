# ІSynthesia

**ІSynthesia** is a native Windows desktop acoustic grand piano built in C++17 with Win32, Direct2D, DirectWrite, `sfizz`, and low-latency WASAPI/`waveOut` audio — designed for responsive everyday personal playing and anime-progression sight-reading practice using both a computer keyboard and clickable/draggable on-screen piano keys, with real-time extended chord recognition.

## Features

- **Acoustic Grand Piano Engine (`src/dsp/`)**:
  - Powered by **`sfizz`** and the original **Salamander Grand Piano V3** `.sfz` multi-velocity & release sample instrument (`assets/salamander/SalamanderGrandPianoV3.sfz`)
  - True lock-free single-producer single-consumer (SPSC) ring buffer (`SpscEventQueue`) passing `{type, note, velocity}` events from the UI thread to the real-time audio callback without locks or direct UI-thread `sfizz` calls
  - Dependency-free C++ stereo **Freeverb** room reverb mixed at **18% wet reflections** for natural acoustic room presence, pre-limiter makeup gain headroom (`3.0x`), and a soft-clipping master limiter
- **Low-Latency Windows Audio (`src/audio/`)**:
  - Event-driven WASAPI shared-mode audio (`AUDCLNT_SHAREMODE_SHARED`, `AudioCategory_Media`, `IAudioClient3` low-latency period negotiation requesting **256 frames** / ~5.3 ms at 48 kHz, with automatic `IAudioClient` and **`waveOut` 512-frame** / silent-mode fallback)
  - Full Windows OS Volume Mixer / system volume responsiveness and automatic default-device reconnect (`IMMNotificationClient`, `IAudioSessionEvents`, `IAudioEndpointVolumeCallback`)
  - Real-time `Pro Audio` MMCSS thread priority elevation via `avrt.lib`
- **Practice Training Mode (`src/practice/`, `src/gui/GrandStaffRenderer.*`, `src/gui/PracticeLayout.*`)**:
  - Scrolling Direct2D/DirectWrite grand staff (treble & bass clefs, circle-of-fifths key signatures, accidentals, ledger lines, and chord labels) above the piano keyboard where notes move right-to-left into a target hit zone, with visual hit/miss feedback and hit/missed/streak counters
  - Configurable **Mode** (`Wait` pauses at the target zone until required note(s) are played; `Flow` / Continuous scrolls continuously at BPM and counts passed unplayed notes as missed), **Tempo** (`40–200 BPM`), **Difficulty** (`Single Note + Bass`, `Chord + Voice Leading`, `Arpeggio + Voice Leading`, `Complex Jumps + Voice Leading`), **Time Signature** (`2/4`, `3/4`, `4/4`, `3/8`, `6/8`), and **Key** (`Random` listed first, followed by all 12 keys)
  - Non-random **Anime-Opening Progression Generator** (`All Anime`, `IV-V-III-IV`, `bVII Cadence`, `Just the Two of Us`, `Sunny`) with smooth voice leading adapted to the playable `C1`–`C6` range
- **Real-Time Extended Chord Recognition (`src/chord/`)**:
  - Live detection across computer keyboard and mouse inputs
  - Triads (`maj`, `m`, `dim`, `aug`, `sus2`, `sus4`, `5`), 6th (`6`, `m6`, `6/9`), 7th (`7`, `maj7`, `m7`, `m(maj7)`, `dim7`, `m7b5`, `aug7`, `maj7#5`, `7sus4`, `7sus2`), add (`add9`, `m(add9)`, `add11`), and extended/altered chords (`9`, `maj9`, `m9`, `9sus4`, `7b9`, `7#9`, `7b5`, `7#11`, `7b13`, `7alt`, `11`, `m11`, `maj11`, `maj7#11`, `13`, `maj13`, `m13`, `13sus4`)
  - Inversions (`1st`, `2nd`, `3rd Inversion`), slash chords (`X/Y`), active note badges, and alternate chord suggestions
- **Native High-DPI GUI & Input (`src/gui/`, `src/input/`, `src/app/`)**:
  - High-DPI Direct2D + DirectWrite interface with 3-octave interactive piano (glissando drag, root-note indicator dot, shortcut labels)
  - Refcounted input handling prevents stuck notes across key-repeat, octave shifts while holding notes, overlapping keys, and focus loss
  - Embedded UTF-8 `activeCodePage` application manifest (`src/app/ISynthesia.manifest`) for full Unicode path support

## Prerequisites & Setup

- Windows 10 / Windows 11 (x64)
- Visual Studio 2019 or 2022 (Build Tools or Community) with **Desktop development with C++** (`cl.exe` + Windows 10 SDK)
- PowerShell, `curl.exe`, and `tar.exe` (included in Windows 10/11)

Fetch `sfizz` (`third_party\sfizz\`) and the Salamander Grand Piano V3 sample library (`assets\salamander\`) once before building:

```bat
powershell -ExecutionPolicy Bypass -File scripts\fetch_deps.ps1
```

You can also override the `.sfz` path at runtime via the `ISYNTH_SFZ_PATH` environment variable.

## Build, Test & Run

Run all commands from the repository root (`d:\Projects\ІSynthesia`):

```bat
:: Build the desktop application (build\bin\ISynthesia.exe + sfizz.dll)
cmd /c build.bat

:: Build and run all automated test suites (`test_dsp`, `test_chord`, `test_input_gui`, `test_acceptance`, `test_practice_generator`, `test_practice_session`, `test_practice_gui`)
cmd /c test.bat

:: Run GUI + audio + Salamander .sfz smoke check (renders and shuts down cleanly)
build\bin\ISynthesia.exe --smoke-test

:: Launch interactive grand piano
cmd /c run.bat
```

## Computer Keyboard Map

Default base octave is **C3** (Lower row `Z..M` plays `C3..B3`, Upper row `Q..P` plays `C4..E5`):

### Lower Row (Base Octave)
| Key | Note | Key | Note |
| :--- | :--- | :--- | :--- |
| `Z` | C | `H` | G# |
| `S` | C# | `N` | A |
| `X` | D | `J` | A# |
| `D` | D# | `M` | B |
| `C` | E | `,` | C (+1 oct) |
| `V` | F | `L` | C# (+1 oct) |
| `G` | F# | `.` | D (+1 oct) |
| `B` | G | `;` / `/` | D# / E (+1 oct) |

### Upper Row (+1 Octave & Above)
| Key | Note | Key | Note |
| :--- | :--- | :--- | :--- |
| `Q` | C (+1) | `7` | A# (+1) |
| `2` | C# (+1) | `U` | B (+1) |
| `W` | D (+1) | `I` | C (+2) |
| `3` | D# (+1) | `9` | C# (+2) |
| `E` | E (+1) | `O` | D (+2) |
| `R` | F (+1) | `0` | D# (+2) |
| `5` | F# (+1) | `P` | E (+2) |
| `T` | G (+1) | `[` | F (+2) |
| `6` | G# (+1) | `=` | F# (+2) |
| `Y` | A (+1) | `]` | G (+2) |

### Navigation & Panic
- **Octave Down**: `Left Arrow`, `Down Arrow`, `F1`, or `Oct -` button (range `C1` – `C6`)
- **Octave Up**: `Right Arrow`, `Up Arrow`, `F2`, or `Oct +` button
- **Panic (All Notes Off)**: `Esc` or `PANIC` button

## Controls

- **Header**: Live audio backend, sample rate, and operating buffer size (`Audio: WASAPI (48000 Hz, 256f)`), `[Practice]` mode toggle, Octave range (`Oct -` / `Oct +`), and `PANIC`
- **Instrument & Master Bar**: Loaded Salamander `.sfz` status badge, Room Reverb indicator (`Room Reverb: 18% Wet`), and `Volume` (`MasterGain`, 0% – 100%) slider
- **Practice Controls (when `Practice` mode is active)**: `Wait`/`Flow` mode toggle, `BPM -/+` (`40–200`), `Difficulty`, `Time Sig`, `Key` (`Random` + 12 keys), `Progression`, `Play`/`Pause`, `Restart`, and `Volume -/+`

## Attribution

- **Salamander Grand Piano V3** samples by **Alexander Holm**, licensed under [Creative Commons Attribution 3.0 Unported (CC-BY 3.0)](https://creativecommons.org/licenses/by/3.0/).
- **`sfizz`** SFZ sampler library by the SFZTools contributors.
