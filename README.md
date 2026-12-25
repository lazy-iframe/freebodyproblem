<p align="center">
  <img src="screens/splash.svg" alt="Free Body Problem — ground control station" width="520"><br><br><br>
</p>


<p align="center">
  <a href="https://github.com/lazy-iframe/freebodyproblem/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/lazy-iframe/freebodyproblem/ci.yml?branch=development&style=flat-square&label=integration&labelColor=36441E" alt="integration"></a>
  <a href="https://github.com/lazy-iframe/freebodyproblem/actions/workflows/cd.yml"><img src="https://img.shields.io/github/actions/workflow/status/lazy-iframe/freebodyproblem/cd.yml?style=flat-square&label=build&labelColor=36441E" alt="build"></a>
  <a href="https://github.com/lazy-iframe/freebodyproblem/releases/latest"><img src="https://img.shields.io/github/v/release/lazy-iframe/freebodyproblem?style=flat-square&label=release&labelColor=36441E&color=ECB94E" alt="release"></a>
  <a href="https://github.com/lazy-iframe/freebodyproblem/releases"><img src="https://img.shields.io/badge/changelog-release%20notes-6E7B55?style=flat-square&labelColor=36441E" alt="changelog"></a>
  <a href="https://lazy-iframe.github.io/freebodyproblem/"><img src="https://img.shields.io/github/v/tag/lazy-iframe/freebodyproblem?style=flat-square&label=docs&labelColor=36441E&color=97EA89" alt="docs"></a>
</p>

<p align="center">
  <a href="#features"><b>Features</b></a> &nbsp;·&nbsp;
  <a href="#install"><b>Install</b></a> &nbsp;·&nbsp;
  <a href="#building-from-source"><b>Build</b></a> &nbsp;·&nbsp;
  <a href="https://lazy-iframe.github.io/freebodyproblem/"><b>Documentation</b></a><br><br>
</p>

A modern, fast ground control station for ArduPilot and PX4 autopilots. Several links and several vehicles at once, each parsed on its own thread. Built for operators who know what they're doing.

> [!WARNING]
> **This GCS is still in early development.** Expect missing features, rough edges and changes between releases. Try it in SITL or on the bench before you trust it with an aircraft in flight.

<p align="center">
  <a href="screens/cap0.png"><img src="screens/cap0.png" alt="Free Body Problem in MAP + VIDEO: the video feed above the map in 3D, flight modes on the left, attitude, telemetry tiles and event log on the right" width="100%"></a>
</p>

<p align="center">
  <a href="https://youtu.be/qUXPV3J_mcI"><img src="https://img.youtube.com/vi/qUXPV3J_mcI/maxresdefault.jpg" alt="Video: the swarm view commanding several vehicles at once" width="100%"></a><br>
  <sub>▶ <b>Swarm view</b> — watch on YouTube</sub>
</p>

<p align="center">
  <a href="screens/console.png"><img src="screens/console.png" alt="The console over the map: status reports from two vehicles, a comparison of their heights, an arm that was refused and a mode change that was accepted" width="100%"></a><br>
  <sub><b>Console</b> — type commands to one vehicle or the whole fleet</sub>
</p>

How to use each part of the app is covered in the **[documentation](https://lazy-iframe.github.io/freebodyproblem/)**.

## Features

- **ArduPilot and PX4**: modes, estimator health, guided targets, fence, RC and calibration protocols
- **Telemetry and HUD**: attitude, GPS, altitude, speed, battery and EKF variances, as a full-panel flight display or the classic attitude ball
- **Flight controls**: mode switching, arm/disarm with a force disarm, takeoff, RTL and motor interlock
- **Parameters**: fetch, search, edit and write, with ArduPilot/PX4 documentation per parameter and editors for enums and bitmasks; load and save `.params` files
- **Mission planning**: point-and-click waypoints, drag to edit, upload/download, in 2D or 3D
- **Geofence**: the parameter fence drawn around home, plus polygon and circle inclusion/exclusion zones drawn on the map
- **Map**: Esri, Google, Sentinel-2, NASA GIBS, OpenStreetMap or a custom tile source, trails, home pads and GO HERE guided targets
- **Offline maps**: save the imagery and terrain around a point, up to 20 km out, and fly there without a link
- **3D view and terrain**: aircraft, mission and fence over real terrain, with every leg checked for ground clearance
- **Multi-vehicle**: several links at once, several vehicles per link, a thread per vehicle and per-vehicle panel state
- **Swarm view**: a card per vehicle, and mode, takeoff, arm and interlock commands sent to several at once
- **Connections**: UDP, TCP and serial on Linux, Windows and macOS, MAVLink 2 signing and a configurable GCS system ID
- **Radio calibration**: live channel monitor, three-step calibration, stick DETECT, flight-mode slots and aux function binding
- **Joystick**: fly from a USB stick or transmitter, calibrated locally, with button actions, virtual channels and RC override
- **Sensor calibration**: accelerometer, gyroscope and compass on ArduPilot and PX4, with a coverage sphere for ArduPilot's compass
- **Video**: H.264 and H.265 over RTSP or UDP, with the UDP format detected for you, CPU or GPU decoding, automatic reconnect and a fullscreen feed
- **MAVLink inspector**: every message received and sent, decoded field by field
- **Console**: one key (`/`) away on any screen, with [SWAin SHell](https://github.com/lazy-iframe/swash) for commands, waits and conditions on any set of vehicles, and PX4's own system shell over MAVLink
- **Telemetry logs**: a `.tlog` per vehicle, readable by Mission Planner, MAVProxy, QGroundControl and pymavlink
- **Plugins**: your own shared library on a button rail, with full vehicle access, camera control and clickable video
- **AI agents (MCP)**: a built-in, token-protected MCP server for reading the fleet and, with your approval, commanding it
- **Audio cues**: synthesised tones for ACKs, link changes, the armed heartbeat and progress
- **Screen sizes**: layouts from portrait to 32:9 and 4K
- **Themes**: Tactical, Retro Amber, Matrix or your own colours, with rounded or square panels and glass or solid dialogs

## Install

Prebuilt packages are attached to each release on the
[Releases page](https://github.com/lazy-iframe/freebodyproblem/releases).
If you only want to run the application, use these — building from source is
not required.

All three packages also include `freebodyproblem-mcp`, the small adapter that lets
AI agents connect to the GCS — see [AI Agents (MCP)](https://lazy-iframe.github.io/freebodyproblem/guides/agents/). It does nothing on its own and
can be ignored if you do not use agents.

### Linux (Ubuntu)

**1. Refresh the package index.** The `.deb` does not vendor its runtime
libraries; apt pulls them from your configured repositories, and it can only do
that against a current index. On a fresh install this step is not optional:

```bash
sudo apt update
```

**2. Install the package.** Pass the path with a leading `./` so apt treats it
as a file rather than a package name:

```bash
sudo apt install ./freebodyproblem_0.1.0_amd64.deb
```

This reads the package's `Depends` and installs everything needed — GStreamer,
OpenSSL, GLib, OpenGL, and the C/C++ runtimes. There is no separate list of
libraries to install beforehand.

Do **not** use `dpkg -i`: it installs the package without resolving
dependencies and leaves it unconfigured. If you already did, recover with:

```bash
sudo apt --fix-broken install
```

**3. Run it.** The binary lands in `/usr/bin`, so it is already on your `PATH`:

```bash
freebodyproblem
```

Remove it later with `sudo apt remove freebodyproblem`.

#### Distribution compatibility

The dependency list is generated at build time from the machine that produced
the package, so it inherits that machine's library versions as a *minimum*.
Check what a given `.deb` actually requires before installing:

```bash
dpkg-deb --info freebodyproblem_0.1.0_amd64.deb | grep Depends
```

Two consequences worth knowing:

- **Older Ubuntu releases will refuse it.** Released packages are built on
  Ubuntu 24.04, so that is the oldest Ubuntu they install on. If apt reports
  something like `libc6 (>= 2.38) but 2.35-0ubuntu3.8 is to be installed`, your
  release is older than the build machine. Build from source instead — there is
  no way to satisfy a newer glibc on an older system.
- **Debian 13 and later should work; Debian 12 will not.** Debian 13 has every
  dependency at a new enough version. Debian 12's `libc6` and `libstdc++6` are
  too old, and it does not have `libssl3t64` or `libglib2.0-0t64`, names that
  came with the 64-bit `time_t` transition. Build from source on Debian 12. Other
  Debian-based systems depend on which release they follow.

#### Video streaming plugins

GStreamer loads its codecs at runtime, so they cannot be detected as hard
dependencies. They are listed under `Recommends` and apt installs them by
default. If you run apt with `--no-install-recommends`, add them yourself or
video will fail to start:

```bash
sudo apt install gstreamer1.0-plugins-{base,good,bad} gstreamer1.0-libav
```

#### Graphics driver

The UI needs an OpenGL 3.3+ core profile. Verify with `glxinfo` (from
`mesa-utils`):

```bash
glxinfo | grep "OpenGL core profile version"
```

Anything below 3.3 — common on bare VMs with no GPU passthrough — will fail at
window creation.

### Windows

**Nothing needs installing first.** The installer is self-contained: it bundles
the GStreamer runtime and its plugins, the OpenSSL libraries, and the Visual C++
runtime. Download `freebodyproblem-<version>-win64.exe` and run it.

It installs to `C:\Program Files\freebodyproblem` by default and adds a Start
Menu entry. Uninstall from **Settings → Apps**, or with the uninstaller in the
install directory.

Two things to expect:

- The installer is unsigned, so SmartScreen warns on first run. Choose
  **More info → Run anyway**.
- As on Linux, the UI needs an OpenGL 3.3+ driver. A fresh VM running on the
  Microsoft Basic Display Adapter does not provide one — install your GPU
  vendor's driver first.

### macOS

**Nothing needs installing first.** The disk image is self-contained: it bundles
GStreamer with the plugins the video view uses, and the OpenSSL libraries. It is
built for Apple Silicon (M1 and later) and macOS 11 or newer. There is no prebuilt
package for Intel Macs; they would have to [build from source](#macos-1).

**1. Install it.** Download `freebodyproblem-<version>-Darwin.dmg`, open it, and
drag **freebodyproblem** onto the **Applications** shortcut.

**2. Allow it to open.** The app is not signed with an Apple Developer ID, so
macOS blocks the first launch. Open it once and dismiss the warning, then go to
**System Settings → Privacy & Security**, scroll down, and choose **Open Anyway**
next to the message about freebodyproblem. Right-click → Open no longer gets
around this on macOS 15 and later. The same can be done from a terminal:

```bash
xattr -dr com.apple.quarantine /Applications/freebodyproblem.app
```

It opens normally from then on. Remove it by deleting the app from
**Applications**; settings and cached map tiles stay in
`~/.config/freebodyproblem` and `~/.cache/freebodyproblem` until you delete
those too.

Three things to expect:

- Serial links appear as `/dev/cu.usbserial-…` or `/dev/cu.usbmodem…`, with the
  device's USB name beside them.
- The first time the app listens on UDP, macOS may ask whether to allow incoming
  connections. Choose **Allow**, or no telemetry will arrive.
- The window has a normal title bar, unlike on Linux and Windows. It opens filling
  the space between the menu bar and the Dock; the green button or
  **Ctrl-Cmd-F** gives true full screen.

The bundle keeps only the GStreamer plugins the video view needs: H.264 and H.265 over UDP
(RTP or MPEG-TS),
and the usual H.264, H.265 and MJPEG cameras over RTSP.


---

## Contributing

Bug reports and pull requests are welcome. See [CONTRIBUTING.md](CONTRIBUTING.md).

## Building from Source

Only needed for development, or to run on a platform without a prebuilt package.

### Dependencies
- **CMake** ≥ 3.16
- **C++17 compiler** (GCC, Clang, MSVC)
- **OpenGL** 3.3+
- **GLFW** 3.4 (auto-fetched if not system-installed)
- **GStreamer** 1.0 (with gstreamer-app)
- **OpenSSL** (for HTTPS tile fetching)
- **Python 3** (build-time only, for MAVLink code generation)

### Ubuntu/Debian
```bash
sudo apt install cmake g++ libglfw3-dev libgstreamer1.0-dev \
    libgstreamer-plugins-base1.0-dev libssl-dev python3 \
    gstreamer1.0-plugins-{base,good,bad,ugly} gstreamer1.0-libav
```

### macOS
```bash
xcode-select --install
brew install cmake ninja pkg-config python
```

Then install GStreamer.framework, both the **runtime** and the **development**
`.pkg`, from [gstreamer.freedesktop.org](https://gstreamer.freedesktop.org/download/)
(CI uses 1.26). The build finds it in `/Library/Frameworks`, takes OpenSSL from it
too, and copies what it needs into the `.app` at packaging time.

Homebrew's `gstreamer` also builds, with
`-DOPENSSL_ROOT_DIR=$(brew --prefix openssl@3)`, but the result only runs on
machines with the same Homebrew libraries, so it is for development only.

### Build Steps
```bash
# Clone with submodules (includes MAVLink definitions, Dear ImGui and Swash)
git clone --recursive https://github.com/lazy-iframe/freebodyproblem.git
cd freebodyproblem

# Configure and build
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel

# Run
./build/freebodyproblem
```

On macOS the executable is inside the bundle:
`./build/freebodyproblem.app/Contents/MacOS/freebodyproblem`.

Running straight out of the build tree works: fonts are located next to the
executable, then in the installed prefix, then in the source tree.

The build also makes the example plugin, `build/plugins/examples.so`, beside its
source and `fbp_plugin.h`. The app copies that folder into your plugins folder
the first time it runs and loads plugins from there afterwards, so to try a
change to `plugins/example_plugins.cpp` straight from the build, point the app
at it: `FBP_PLUGIN_DIR=build/plugins ./build/freebodyproblem`. See
[Plugins](https://lazy-iframe.github.io/freebodyproblem/guides/plugins/).

#### Build Options
- **MAVLINK_DIALECT**: Default `ardupilotmega`. Supports all the dialects that MAVLink main repo does.
- **MAVLINK_VERSION**: Default `2.0` (MAVLink 2.0 wire protocol)

```bash
cmake -B build -DMAVLINK_DIALECT=common -DMAVLINK_VERSION=2.0
```

### Tests

```bash
ctest --test-dir build --output-on-failure
```

CI runs them on all three platforms. `--test-dir` needs CMake 3.20; with an older one, run
`ctest` inside `build/`.

### Building the Packages

Packaging is handled by CPack, which ships with CMake. The generator is selected per platform, so no `-G` argument is needed.

```bash
cmake --build build --target package
```

The result lands in `build/` — `freebodyproblem_<version>_amd64.deb` on Linux,
`freebodyproblem-<version>-win64.exe` on Windows,
`freebodyproblem-<version>-Darwin.dmg` on macOS.

Extra tooling per platform:

| Platform | Generator | Requires                                                                                         |
|----------|-----------|--------------------------------------------------------------------------------------------------|
| Linux    | `DEB`     | `dpkg-dev` (for `dpkg-shlibdeps`, which derives the dependency list)                             |
| Windows  | `NSIS`    | [NSIS](https://nsis.sourceforge.io/) (`choco install nsis`) and the GStreamer MSVC **devel** SDK |
| macOS    | `DragNDrop` | GStreamer.framework, runtime and development packages, for a self-contained bundle (see [macOS](#macos-1)) |

Inspect a built `.deb` with:

```bash
dpkg-deb --info build/freebodyproblem_0.1.0_amd64.deb      # metadata and dependencies
dpkg-deb --contents build/freebodyproblem_0.1.0_amd64.deb  # file listing
```

### Releasing

Pushing a `v*` tag publishes a
[GitHub Release](https://github.com/lazy-iframe/freebodyproblem/releases)
(`.github/workflows/cd.yml`). Nothing is built again: the three packages are the
ones CI built for the tagged commit, and a tag pushed while CI is still running
waits for it. Don't push to the branch again until then, as that cancels the run.
If CI failed, re-run its failed jobs and then the CD run. A commit that only
touches `site/` has no CI run; start one with
`gh workflow run ci.yml --ref development`.

The version in `CMakeLists.txt` is the single source of truth — CPack stamps it
into the package filenames and metadata — so it must be bumped *before* tagging:

```bash
# 1. Bump the version
#    CMakeLists.txt:  project(freebodyproblem VERSION 0.2.0 LANGUAGES CXX)
git commit -am "release 0.2.0"
git push

# 2. Tag and push
git tag v0.2.0
git push origin v0.2.0
```

The pipeline verifies the tag against `project(... VERSION ...)` before anything
else, and fails within seconds if they disagree:

```text
Tag v0.2.0 does not match project() VERSION 0.1.0 in CMakeLists.txt.
```

To recover from that, bump the version, commit, then move the tag:

```bash
git tag -d v0.2.0
git push origin :refs/tags/v0.2.0
git tag v0.2.0 && git push origin v0.2.0
```

#### Prereleases

A hyphen in the tag marks the release as a prerelease on GitHub. The suffix is
ignored when matching against `CMakeLists.txt`, so `v0.2.0-rc1` is valid while
the project version reads `0.2.0`:

```bash
git tag v0.2.0-rc1 && git push origin v0.2.0-rc1
```

This is the safest way to exercise the release pipeline end to end without
publishing a headline version.

After a release is published, CD dispatches the website's workflow so its
download buttons move to the new files. A prerelease does not move them: they
follow GitHub's *latest* release, which skips prereleases.

### Website

The project site and documentation live in `site/` — Astro with the Starlight
theme — and are published to GitHub Pages by `.github/workflows/site.yml`,
separately from CI: a change under `site/` (or to the shared `screens/`)
redeploys the site without rebuilding the application, and an application
change does not touch the site. See [`site/README.md`](site/README.md) to run
it locally. It needs Pages switched on once: **Settings → Pages → Build and
deployment → Source: GitHub Actions**.

