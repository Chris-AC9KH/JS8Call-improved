# JS8Net

A client-server JS8 transceiver node built on pure C++ **JS8Core**, a thin C ABI hardware bridge (`miniaudio` + `Hamlib`), and a single-port Python `aiohttp` HTTP/WebSocket server serving a swappable HTML5 front end.

## Architecture

- **`JS8Core/`** — Pure C++20 JS8 modem, DSP, slot scheduler, and varicode protocol engine.
- **`bridge/`** — Shared C++ library (`libjs8bridge`) implementing `miniaudio` audio I/O, `Hamlib` CAT/PTT control, varicode frame unpacking, and an `extern "C"` ABI for Python `ctypes`.
- **`server/`** — Lightweight `aiohttp` server hosting static UI files (`--webroot`) and live JSON/WebSocket telemetry (`/ws` + `/api/config`) on a single port.
- **`clients/default/`** — WebSDR-style HTML5/Canvas waterfall, decode monitor, TX console, and browser-based Hamlib/audio configuration applet.

## Clone & Prerequisites

```zsh
git clone --recurse-submodules https://github.com/JS8Call-improved/JS8Net.git
cd JS8Net
```
*(If already cloned without `--recurse-submodules`, run `git submodule update --init --recursive`.)*

### macOS (Homebrew)
```zsh
brew install cmake pkg-config hamlib eigen
python3 -m venv .venv
.venv/bin/pip install aiohttp
```

### Raspberry Pi OS Lite / Debian
```bash
sudo apt update
sudo apt install -y build-essential cmake pkg-config libhamlib-dev libeigen3-dev python3-aiohttp curl
```

## Build & Run

```zsh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./js8net --port 8080
```

Open `http://localhost:8080` (or `http://<pi-hostname>.local:8080`) in any browser and click **Settings** to select your station callsign, Hamlib rig model, serial/network port, and audio devices. Settings persist to `~/.config/js8net/config.json`.

### Swapping Front Ends
Point `--webroot` at any directory containing an `index.html` client:
```zsh
./js8net --webroot /path/to/custom-client --port 8080
```

## Building a `.deb` Package (Raspberry Pi OS / Debian / Ubuntu)

After building `build/libjs8bridge.so` on your target Debian system:
```bash
./packaging/build-deb.sh
sudo apt install ./dist/js8net_0.1.0_\$(dpkg --print-architecture).deb
sudo systemctl enable --now js8net
```
`apt install` automatically pulls in `python3-aiohttp`, `libhamlib4`, and `libasound2`, creates a `js8net` system user in `dialout` and `audio`, and starts the web console on port `8080`.

## License

**JS8Net** is free software: you can redistribute it and/or modify it under the terms of the [GNU General Public License v3.0](LICENSE) (`GPL-3.0-or-later`).

Copyright (C) 2026 Chris Olson AC9KH

### Third-Party Components

- **JS8Core** — Licensed under the MIT License.
- **miniaudio** — Licensed under the MIT License (or Public Domain).
