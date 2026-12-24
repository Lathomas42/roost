# Roost

Roost records birdsong from many sound boxes at once, unattended. It listens to every microphone
channel of an audio interface, starts a file when a bird sings, and discards captures that turn out
to hold too little song. It is a C++ / [JUCE](https://juce.com) desktop app, developed on Windows.

## Features

### Recording

- **Many boxes in one window.** Add a track per box, each on any of up to 64 input channels, with its own
  name, settings, level meter and live spectrogram (three scroll speeds).
- **Song-triggered recording.** **Arm** a track and it records whenever its detector hears song. Files start
  before the song (**Pre-roll**, default 1.5 s, up to 3 s) and end after a stretch without song (**Post-roll**,
  default 2 s). Song that resumes within the post-roll extends the same file, so a bout with pauses stays
  together.
- **Automatic clean-up.** When a capture ends, it is kept only if it holds enough detected song (**Min
  song**); otherwise the file is deleted. Each track shows how many it has saved and discarded.
- **Manual trigger.** **Trigger** on an armed track starts a recording at once, pre-roll included, and holds
  it until you click again. These recordings are always kept.
- **Plain recording.** **Record** writes continuously until stopped, without the detector.
- **Linked tracks.** A track can follow another instead of using its own detector, for example an
  accelerometer channel following its microphone. Both files cover the same period and are kept or
  discarded together. Arm both tracks.
- **Arm all, Disarm all and Stop all** act on every track.

### Song detection

The detector looks at the shape of a sound, not only its loudness, so hops, wing flaps and other cage
noise are less likely to trigger it. Every 5 ms it checks two things:

- **Bird ratio:** is there more energy per Hz at 1.5-8 kHz than below 500 Hz? (default threshold 1.0)
- **Level margin:** is the 1.5-8 kHz band far enough above this box's own background noise, which is
  tracked continuously? (default 10 dB)

Song is reported when enough of the last 0.5 s passes both. There are two capture modes:

| Mode | Records | Share of the last 0.5 s needed | Default min song |
|---|---|---|---|
| **Song** | singing only | 50% | 1 s |
| **Song + calls** | any vocalisation | 20% | 0.25 s |

The frequency bands and defaults were chosen for zebra finches. The live view plots the detector's
output, shaded yellow while a capture is still short of min song and green once it will be kept.

**Detector Defaults** sets the starting values for new tracks and can apply them to every existing track.

### History tab

- Pick a box and see its recordings from the last 48 hours (per hour) or 30 days (per day) as a histogram
  and a list. The tab refreshes itself every 30 seconds while open.
- Each clip shows its length and its seconds of song, re-measured with the box's current settings. Green
  means those settings would keep it, so you can judge a settings change against clips you already have.
- Click a clip for its spectrogram, with the detector's decision drawn over it.

### Configurations

- Settings (audio device, recording folder, tracks) are saved automatically.
- **Save config / Load config** keep separate setups in `.roost` files.
- `Roost.exe "D:\Configs\MOTU.roost"` opens straight into a config. Several copies can run at once, so each
  audio device can have its own shortcut and window.

### Unattended running

- If the audio device stops delivering data, Roost tries to restart it, and keeps retrying.
- A warning appears when the recording disk is running low.
- A log is kept in `Roost/logs/Roost.log` in the user's application data folder (`%APPDATA%` on Windows).

Tracks are not armed automatically at startup: press **Arm all** after opening Roost.

## Files it writes

Recordings are mono 24-bit WAV at the audio device's sample rate, named after the time of their first
sample:

```
<recording folder>/
  Box1/
    20261023/
      songs.csv
      07/
        Box1_20261023_071502_118.wav
```

`songs.csv` lists each kept triggered recording: file, start time, duration, seconds of song, pre-roll,
mode (`song`, `song+calls`, `manual` or `follows <track>`), bird ratio and level margin. Recordings
made with **Record** are not listed there.

## Getting started

1. **Audio Settings:** choose the audio interface and enable its input channels.
2. **Set Recording Folder:** nothing is recorded without one.
3. **Add Track** for each box, then set its name and channel.
4. **Arm all.** Open **Show Settings** on a track to tune its detector.

## Build

1. Get [JUCE](https://github.com/juce-framework/JUCE) and open `Roost.jucer` in its Projucer.
2. Set the module paths to your JUCE copy; the ones in the project file are specific to one computer.
3. Save the project to generate the Visual Studio 2026 or Linux Makefile build files, then build.

ASIO, WASAPI and DirectSound are enabled for Windows.
