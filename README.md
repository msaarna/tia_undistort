# TIA Undistort

**TIA Undistort** is a command-line utility designed for Atari 2600 homebrew developers. It pre-processes audio samples to compensate for the non-linear mixing characteristics of the TIA (Television Interface Adapter) chip.

By "undistorting" the audio data before it reaches the hardware, you can achieve significantly clearer PCM playback on the Atari 2600.

## 📉 The Problem

The Atari 2600 TIA chip does not mix audio channels linearly. When combining volumes from two channels (or driving a single channel against the chip's impedance), the output volume follows a specific curve rather than a straight line.

The mixing formula is approximately:

$$ V_{out} = \frac{V_{in}}{M} \times \frac{30 + M}{30 + V_{in}} $$

Where:
*   $V_{out}$ is the resulting output volume (0.0 to 1.0).
*   $V_{in}$ is the combined value written to the volume registers (0 to $M$).
*   $M$ is the maximum theoretical volume (typically 15 for one channel, or 30 for combined channels).

If you play linear PCM samples directly through the TIA, the non-linear response compresses louder sounds and distorts the waveform.

## 🚀 The Solution

**TIA Undistort** analyzes your source audio and applies the **inverse** of the TIA's mixing function. It calculates exactly what value must be written to the TIA registers ($x$) to achieve the desired linear output ($y$).

$$ x = \frac{30 \cdot M \cdot y}{30 + M - (M \cdot y)} $$

The result is a pre-distorted sample that, when run through the TIA's non-linear hardware, sounds linear to the human ear.

## ✨ Features

*   **Inverse Curve Mapping:** Mathematically perfect inversion of the TIA mixing circuit.
*   **High-Quality Resampling:** Uses `libsamplerate` (Secret Rabbit Code) to resample audio to your target frequency (e.g., 15.720 kHz) with proper anti-aliasing filters.
*   **Automatic Normalization:** Normalizes input to 0dB to utilize the full bit-depth resolution of the TIA registers.
*   **Flexible Output:**
    *   **RAW:** Unsigned 8-bit (0-255), ready for inclusion in ASM projects.
    *   **WAV:** 32-bit Float WAV, preserving the pre-distorted curve for further processing chains.
*   **Configurable Max Volume:** Supports single-channel (Max 15) or combined-channel (Max 30) playback routines.

## 🛠️ Building & Installation

### Dependencies
This tool relies on standard audio libraries:
*   `libsndfile` (for reading/writing audio files)
*   `libsamplerate` (for high-quality resampling)

**Ubuntu/Debian:**
```bash
sudo apt-get install libsndfile1-dev libsamplerate0-dev
```

**macOS (Homebrew):**
```bash
brew install libsndfile libsamplerate
```

### Compilation
You can compile the tool using `gcc`:

```bash
gcc -o tia_undistort tia_undistort.c -lsndfile -lsamplerate -lm
```

## 📖 Usage

```bash
./tia_undistort -i <input_file> -o <output_file> [options]
```

### Options

| Flag | Description |
| :--- | :--- |
| `-i` | **Input file.** Supports WAV, OGG, FLAC, etc. |
| `-o` | **Output file.** |
| `-r` | **Target Sample Rate (Hz).** Resamples input using high-quality sinc interpolation. Useful for matching scanline frequencies (e.g., `15720`). |
| `-m` | **Max Volume (15 or 30).** Default is `30`. Use `15` if your playback routine only uses `AUDV0`. Use `30` if you sum `AUDV0 + AUDV1`. |
| `-f` | **Output Format (`raw` or `wav`).** Default is `raw`. |

### Examples

**1. Prepare a sample for a 1-line kernel (approx 15.7kHz) using combined voices:**

```bash
./tia_undistort -i music.wav -o music_tia.raw -r 15720 -m 30
```
*Produces an unsigned 8-bit RAW file.*

**2. Prepare a sample for a single voice (Max Vol 15):**

```bash
./tia_undistort -i sfx.wav -o sfx_tia.raw -m 15
```

**3. Output a WAV file for visual inspection:**

```bash
./tia_undistort -i kick.wav -o kick_distorted.wav -f wav
```

## 📦 Output Formats

*   **RAW (`-f raw`):** The output is **Unsigned 8-bit PCM (0-255)**.
    *   0 = Minimum TIA Volume
    *   255 = Maximum TIA Volume
    *   *Note: This maps linearly to the TIA volume register range (0-15 or 0-30).*

*   **WAV (`-f wav`):** The output is **32-bit Floating Point WAV**.
    *   -1.0 to 1.0 range.
    *   Useful if you need to pass the data to another tool (like a packer or compressor) that expects standard audio files.

## 📜 License

Open Source. Feel free to use this in your own Atari 2600 development toolchains.

