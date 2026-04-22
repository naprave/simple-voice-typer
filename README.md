# Simple Voice Typer

Linux keyboard-activated speech-to-text utility. Press Ctrl+Super to start/stop recording, and transcribed text is sent to the active application.

## Features

- Global hotkey activation (Ctrl+Super)
- Whisper.cpp STT with HIP/ROCm GPU acceleration for AMD GPUs
- Keyboard input via wtype, ydotool, or XTest (auto-detected)
- PulseAudio or ALSA audio capture
- Wayland support via wtype/ydotool

## Dependencies

```bash
# Arch Linux
sudo pacman -S cmake git curl libx11 libxtst rocm-hip-sdk
# For PulseAudio:
sudo pacman -S libpulse
# For ALSA:
sudo pacman -S alsa-lib

# Ubuntu/Debian
sudo apt install cmake git curl libx11-dev libxtst-dev rocm-hip-runtime
# For PulseAudio:
sudo apt install libpulse-dev
# For ALSA:
sudo apt install libasound2-dev

# Fedora
sudo dnf install cmake git curl libX11-devel libXtst-devel rocm-hip-devel
# For PulseAudio:
sudo dnf install pulseaudio-libs-devel
# For ALSA:
sudo dnf install alsa-lib-devel
```

## Build

```bash
mkdir build && cd build
cmake .. -DWHISPER_HIP=ON -DUSE_PULSEAUDIO=ON -DUSE_ALSA=ON
make -j$(nproc)
```

CMake options:
- `-DWHISPER_HIP=ON/OFF` - Enable HIP/ROCm GPU acceleration (default: ON)
- `-DUSE_PULSEAUDIO=ON/OFF` - Enable PulseAudio support (default: ON)
- `-DUSE_ALSA=ON/OFF` - Enable ALSA support (default: ON)

## Usage

```bash
# Download the Whisper base.en model (~142MB)
./simple-voice-typer --download-model

# Run (uses default model path)
./simple-voice-typer

# Or specify a model
./simple-voice-typer -m /path/to/ggml-model.bin

# Specify audio device (number uses plughw:N)
./simple-voice-typer -D 2
```

Press **Ctrl+Super** (Windows key) to start recording. Press again to stop and transcribe. The text will be typed into the active window.

## Wayland Support

For Wayland, install one of these for keyboard input:
- **wtype** - Wayland native virtual keyboard (recommended)
- **ydotool** - Works via uinput, requires `uinput` group

```bash
# Arch Linux
sudo pacman -S wtype
# or
sudo pacman -S ydotool && sudo usermod -aG uinput $USER

# Ubuntu/Debian
sudo apt install wtype
# or
sudo apt install ydotool && sudo usermod -aG uinput $USER
```

The program auto-detects the best available backend.

## Models

Download models from [whisper.cpp](https://github.com/ggerganov/whisper.cpp/tree/master/models):

- `ggml-tiny.en.bin` - 75MB, fastest
- `ggml-base.en.bin` - 142MB, good balance
- `ggml-small.en.bin` - 466MB, better accuracy
- `ggml-medium.en.bin` - 1.5GB, high accuracy

Place in `~/.local/share/voice-type/` or `/usr/share/voice-type/`.

## Customization

Edit `src/main.cpp` to change:
- Hotkey is set in `main()` via `hotkey.init(XK_Super_L, ControlMask, ...)`
- `wparams.language` - transcription language (default: "en")

## License

MIT
