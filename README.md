# table-tennis-rally-cut

Automatic rally detection for untrimmed table tennis videos recorded from a **hobby/club camera
perspective**: a fixed camera on a tripod, looking **diagonally from behind the table**, typically
recording Full HD (or 4K) at 60 fps. The goal is a tool (`ttrally`) that cuts long recordings down to the
rallies.

Existing work such as spin-detector and OpenTTGames targets a **side view**. Its hand-crafted
signals do not transfer to the view from behind the table, so this project uses a learned,
purely visual model instead. Audio is **not** used for detection, because club halls are loud and
neighbouring tables are audible. Audio is used only to align videos during dataset creation.

## Status

**Early and experimental.** `align` and `annotate` are in use on real footage; `features`,
the training and `detect` are implemented, but no detector has been trained on real data yet.
Nothing here is ready for end users yet, and commands, file formats and results may change
without notice.

| Phase | Component | Status |
|---|---|---|
| 0 | Repository skeleton, build system, licensing | done |
| 1 | `align`, `devices` | done |
| 2 | `annotate` (GUI) | done |
| 3 | `features` (image features with DINOv2) | done |
| 4 | training (Python, `training/`) | done, first detector trained on 11 videos |
| 6 | `detect` | done |
| 7 | refine (`annotate --detections`) | done |
| 8 | `cut` | done |
| 9 | `highlights` (highlight videos of a game or match day) | done |
| later | `benchmark` | planned |

## Pipeline overview

1. **External pre-cut:** the untrimmed video is uploaded to [Liimba](https://liimba.com), which
   cuts it to rallies (with padding, Full HD). This happens outside this project.
2. **`align`:** aligns the Liimba cut against the original via audio cross-correlation. The
   result is a list of segments with times and frame indices in the original, which serve as
   annotation candidates.
3. **`annotate`:** a small GUI that jumps to each candidate in the original. The user sets the
   exact start and end frame and quickly reviews the gaps between segments for missed rallies.
4. **`features`:** the original is sampled at 10 fps, downscaled, and turned into per-frame
   embeddings with a pretrained image model via ONNX Runtime. The embeddings are cached.
5. **Training (Python, `training/`):** an MS-TCN is trained on the embeddings with per-frame
   labels "rally / no rally" and exported to ONNX.
6. **`detect`:** C++ inference of the ONNX model and decoding into rally segments.
7. **Refine (optional):** the detected rallies are corrected in the annotation window
   (`annotate --detections`): edges dragged, split rallies merged, missed rallies added.
8. **`cut`:** cuts the original video according to the resulting cut list, with a chosen margin
   before and after each rally.
9. **`highlights` (optional):** the best rallies of a game or of a whole match day, chosen in the
   launcher, as one video with cross-fades and the players' names.

Videos that someone else already cut to their rallies can join a match day only for the
highlights: their rallies are found from their hard cuts (`shots`), see
[Videos already cut by others](#videos-already-cut-by-others).

Everything that touches video runs in C++. Python is only needed to **train** models, never to
**use** the tool. Because the C++ tool also produces the training features, preprocessing is
identical between training and inference.

## Build and installation

Building `ttrally` takes three steps on every platform:

1. install the system prerequisites for your operating system,
2. set up [vcpkg](https://github.com/microsoft/vcpkg), the C++ package manager that provides
   CLI11, pocketfft and Catch2 (and FFmpeg on Windows),
3. configure and build with a CMake preset.

vcpkg runs in manifest mode: the dependencies are declared in `vcpkg.json` and are downloaded and
built automatically the first time you configure the project. vcpkg is located through the
environment variable `VCPKG_ROOT`, which must point to the vcpkg directory.

### Step 1: System prerequisites

#### Fedora

Fedora's default `ffmpeg-free` packages and Mesa VA drivers do not include H.264/HEVC for patent
reasons. Camera footage and VAAPI hardware decoding therefore require the
[RPM Fusion](https://rpmfusion.org/) packages:

```sh
# Enable RPM Fusion (free)
sudo dnf install https://mirrors.rpmfusion.org/free/fedora/rpmfusion-free-release-$(rpm -E %fedora).noarch.rpm

# FFmpeg with H.264/HEVC, development headers, and VAAPI drivers with H.264/HEVC
sudo dnf swap ffmpeg-free ffmpeg --allowerasing
sudo dnf install ffmpeg-devel
sudo dnf swap mesa-va-drivers mesa-va-drivers-freeworld

# Compiler, build tools, and the tools vcpkg needs (autotools for the GUI dependencies)
sudo dnf install gcc-c++ cmake ninja-build pkgconf-pkg-config git git-lfs curl zip unzip tar \
    autoconf autoconf-archive automake libtool
```

#### Debian / Ubuntu

```sh
# Compiler, build tools, and the tools vcpkg needs (autotools for the GUI dependencies)
sudo apt install build-essential cmake ninja-build pkg-config git git-lfs curl zip unzip tar \
    autoconf autoconf-archive automake libtool

# FFmpeg development headers and VAAPI drivers
sudo apt install libavformat-dev libavcodec-dev libavfilter-dev libavutil-dev libswscale-dev \
    libswresample-dev mesa-va-drivers vainfo
```

A C++20 compiler and CMake ≥ 3.25 are required. Debian 12 (bookworm) and Ubuntu 24.04 or newer
ship suitable versions.

#### Arch Linux

```sh
sudo pacman -S --needed base-devel cmake ninja git git-lfs curl zip unzip tar ffmpeg libva-utils \
    autoconf-archive
```

On Arch, the FFmpeg package includes the development headers, and the VAAPI driver for AMD and
Intel GPUs is part of Mesa.

#### Linux: all distributions

Enable Git LFS once for your user (needed to download trained model weights):

```sh
git lfs install
```

You can check VAAPI hardware decoding with `vainfo`; it should list H.264 and HEVC profiles.

#### Windows

1. Install **Visual Studio 2022 or newer** with the workload "Desktop development with C++". It
   includes the MSVC compiler, CMake and Ninja. The free Community edition is sufficient.
2. Install **Git for Windows**; it includes Git LFS.

Both can be installed with `winget`:

```powershell
winget install --id Microsoft.VisualStudio.2022.Community -e --override "--add Microsoft.VisualStudio.Workload.NativeDesktop --includeRecommended --passive"
winget install --id Git.Git -e
git lfs install
```

FFmpeg does not need to be installed on Windows; vcpkg builds it as shared libraries without
GPL/nonfree components.

### Step 2: Set up vcpkg

vcpkg is installed once per machine, outside this repository.

**Linux:**

```sh
git clone https://github.com/microsoft/vcpkg ~/vcpkg
~/vcpkg/bootstrap-vcpkg.sh -disableMetrics

# Make VCPKG_ROOT permanent (bash; adapt for other shells)
echo 'export VCPKG_ROOT="$HOME/vcpkg"' >> ~/.bashrc
echo 'export PATH="$VCPKG_ROOT:$PATH"' >> ~/.bashrc
source ~/.bashrc
```

**Windows** (PowerShell):

```powershell
git clone https://github.com/microsoft/vcpkg C:\vcpkg
C:\vcpkg\bootstrap-vcpkg.bat -disableMetrics

# Make VCPKG_ROOT permanent, then open a new terminal
setx VCPKG_ROOT C:\vcpkg
```

Visual Studio also ships its own copy of vcpkg. Using a separate clone as shown above keeps
command-line builds independent of the Visual Studio installation.

### Step 3: Build

**Linux:**

```sh
cmake --preset linux-release
cmake --build --preset linux-release
ctest --preset linux-release
```

The executable is then at `build/linux-release/src/ttrally`.

Available presets: `linux-release`, `linux-debug`, `linux-debug-sanitize` (ASan/UBSan) and
`ci-linux` (release with warnings as errors).

The windows (`ttrally gui` and `ttrally annotate`, Dear ImGui + SDL3) are built by default. On Linux, vcpkg compiles SDL3 with
D-Bus and parts of systemd from source the first time, which takes a few minutes and needs the
autotools listed above. To build without the GUI (e.g. on a server), add
`-DTTRALLY_BUILD_GUI=OFF -DVCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON -DVCPKG_MANIFEST_FEATURES=tests`
to the configure command. On Fedora, the sanitizer preset additionally needs
`sudo dnf install libasan libubsan`.

**Windows:** open a **Developer PowerShell for VS** (from the Start menu) in the repository
directory and run:

```powershell
cmake --preset windows-release
cmake --build --preset windows-release
ctest --preset windows-release
```

The executable is then at `build\windows-release\src\ttrally.exe`. The first configuration
takes a while because vcpkg builds FFmpeg.

Available presets: `windows-release`, `windows-debug` and `ci-windows`.

> **FFmpeg licensing:** `ttrally` links to FFmpeg dynamically and needs only its LGPL parts.
> Linux distribution FFmpeg packages are often built with `--enable-gpl`. That is fine for
> building and using `ttrally` locally. Anyone who **redistributes** `ttrally` binaries must use
> an LGPL-only FFmpeg build. See [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

### Step 4: ONNX Runtime (for `features`)

`ttrally features` runs the image model with [ONNX Runtime](https://onnxruntime.ai/), which is
not installed by vcpkg but provided as a prebuilt directory. CMake looks for it in
`TTRALLY_ORT_ROOT` (`-DTTRALLY_ORT_ROOT=/path/to/onnxruntime`) or, if that is not set, in
`external/onnxruntime` and then `external/onnxruntime-cpu` inside the repository (`external/` is
not versioned). Without ONNX Runtime the build succeeds, but the `features` command is missing.

**CPU only** (simplest, works everywhere): the official release.

```sh
mkdir -p external/onnxruntime-cpu
curl -L https://github.com/microsoft/onnxruntime/releases/download/v1.30.0/onnxruntime-linux-x64-1.30.0.tgz \
    | tar -xz -C external/onnxruntime-cpu --strip-components=1
```

On Windows, use `onnxruntime-win-x64-1.30.0.zip` from the same release page.

**GPU via WebGPU** (AMD and Intel GPUs without ROCm, e.g. the RX 7800 XT): there is no official
Linux build with WebGPU, so ONNX Runtime is built from source. This takes a long time (about an
hour) and needs `patch` (`sudo dnf install patch` / `sudo apt install patch`) in addition to the
build tools above; the build downloads Dawn (Google's WebGPU implementation) by itself.

```sh
git clone --depth 1 --branch v1.30.0 --recurse-submodules --shallow-submodules \
    https://github.com/microsoft/onnxruntime.git external/onnxruntime-src
cd external/onnxruntime-src
python3 tools/ci_build/build.py --build_dir ../onnxruntime-build --config Release \
    --build_shared_lib --parallel 12 --use_webgpu --skip_tests --skip_submodule_sync \
    --cmake_generator Ninja --compile_no_warning_as_error \
    --cmake_extra_defines CMAKE_INSTALL_PREFIX=$PWD/../onnxruntime onnxruntime_BUILD_UNIT_TESTS=OFF
cmake --install ../onnxruntime-build/Release
```

Reduce `--parallel` if the machine runs out of memory. After a new ONNX Runtime has been put in
place, configure again (`cmake --preset ...`). `ttrally devices` shows which execution providers
the ONNX Runtime in use offers.

### Training environment (optional)

Needed to export the image model for `features` and for training. Requires Python 3.11–3.13 and
[uv](https://docs.astral.sh/uv/).

| OS | Install uv |
|---|---|
| Fedora | `sudo dnf install uv` |
| Arch Linux | `sudo pacman -S uv` |
| Debian / Ubuntu | `curl -LsSf https://astral.sh/uv/install.sh \| sh` |
| Windows | `winget install --id astral-sh.uv -e` |

Then:

```sh
cd training
uv sync
```

Training uses the GPU if PyTorch sees one, else the CPU. On Linux x86_64 `uv sync` installs the
ROCm build of PyTorch (AMD GPUs, e.g. the RX 7800 XT; about 2.7 times as fast as the CPU), elsewhere
the CPU build. ROCm on Fedora is best-effort, because Fedora is not an officially supported ROCm
distribution.
`training/README.md` describes the export of the image model and the training of the rally
detector (`uv run python -m ttrally_training.train`); only videos whose review in `annotate` is
complete are used.

## GPU support

GPU acceleration is used automatically when available, with a CPU fallback. Every selection can
be overridden on the command line.

**Video decoding** (FFmpeg hwaccel), probed in this order; the first one that works is used:

| Platform | Order |
|---|---|
| Linux | VAAPI (AMD/Intel) → CUDA/NVDEC (NVIDIA) → Vulkan video → software |
| Windows | D3D12VA → D3D11VA → CUDA/NVDEC → software |

Override: `--decode-backend auto|vaapi|cuda|d3d11va|d3d12va|vulkan|cpu`

With hardware decoding, frames that are needed much smaller than recorded are first halved on
the GPU (FFmpeg filters such as `scale_vaapi`) and only then copied to system memory; the rest of
the scaling happens on the CPU, because GPU scalers alias visibly at larger factors.

Exception: while the image model of `features` runs on a GPU, `auto` decodes on the CPU (with all
cores). Hardware decoding would compete with the model for the GPU and slow both down, while the
CPU would sit idle; on an RX 7800 XT this makes `features` about 1.6 times faster.

**Neural network inference** (ONNX Runtime execution providers):

1. CUDA / TensorRT (NVIDIA)
2. MIGraphX (AMD, Linux only, requires ROCm; optional)
3. WebGPU (default for everyone else: Vulkan on Linux, D3D12 on Windows; no ROCm needed)
4. CPU

Override: `--ep auto|cuda|tensorrt|migraphx|webgpu|cpu`

AMD Radeon cards such as the **RX 7800 XT** are supported through **VAAPI** for decoding and
**WebGPU** for inference, with no ROCm installation required. Only providers compiled into the
ONNX Runtime in use are available: the official CPU release offers just the CPU, WebGPU needs the
own build described in [Step 4](#step-4-onnx-runtime-for-features).

**Drivers:**

| OS | AMD / Intel | NVIDIA |
|---|---|---|
| Linux | Mesa (installed by default; VAAPI drivers see [Step 1](#step-1-system-prerequisites)) | proprietary NVIDIA driver (for NVDEC and CUDA) |
| Windows | current GPU driver from AMD/Intel | current GPU driver from NVIDIA |

Without a supported GPU, decoding and inference run on the CPU.

`ttrally devices` lists the detected backends and shows which one `auto` would pick.

## Usage

The examples write `ttrally` for the built program (`build/linux-release/src/ttrally` on Linux,
`build\windows-release\src\ttrally.exe` on Windows). Run it from the repository directory.
The command-line examples below use the default paths under `data/`; the `gui` works on a
video library instead and fills in the paths in it.

### Video library

The videos can lie anywhere, e.g. on an external disk, in one folder per match day:

```
<library>/
  2026-10-03-Club-Away/              one folder per match day
    Weiss-Heinemeier_FHD.MP4         the untrimmed originals
    Liimba-Videos/                   any subfolder with "liimba" in its name
      4808_Weiss-Heinemeier_FHD.MP4  pre-cut versions (a number prefix or a suffix such as
                                     _cut_33_rallies is recognised)
    ttrally-data/                    created by the tool: everything it computes for this day
      align/  annotations/  features/  detections/  proxy/  refined/  cuts/  highlights/  cache/
      scenes.csv  pre-cuts.csv
  ttrally-data/                      shared by all match days
    models/                          image models and trained rally detectors
    title-shapes/                    your own SVG shapes for title backgrounds (optional)
  exclude/                           videos the tool ignores
```

Pre-cut videos are found by name; a pre-cut video chosen in the launcher's align form is kept in
`pre-cuts.csv` and offered first from then on (emptying the field forgets it).
A folder named `exclude` in the library is skipped. Other subfolders of a match day (e.g. photos)
are ignored. A video is named by its match day and its id, e.g.
`2026-10-03-Club-Away/weiss-heinemeier`. Caches are keyed by file name, size and modification
time, so a library can be moved or copied (keeping the modification times) without recomputing.

### Matches of several files

A match recorded in several files (e.g. a camera that starts a new file every few gigabytes) is
joined in the launcher: choose the whole match day on the left, then the **Matches** tab. Tick
the files, put them in order with the arrows (proposed by file name), name the match (proposed
from what the names have in common, e.g. `Kaether-Baumgarten-1.MP4` and `-2.MP4` →
`kaether-baumgarten`) and press "Join". "Split again" undoes it.

- **One video for every step:** the match is one entry in the list (its files listed under
  it) with one continuous timeline: align, annotate, features, detect, refine, cut and
  highlights work on it as on a single video. Nothing is copied or re-encoded: the tool reads
  the files one after another through a small part list,
  `<match day>/ttrally-data/matches/<id>.ffconcat` (FFmpeg's concat format, the files named
  relative to it, each with its duration). Every command takes this list where it takes a video.
- **Liimba:** upload each file on its own. The match's pre-cut is the list of the files'
  pre-cuts in the same order (`<id>.pre-cut.ffconcat`, written when the library is scanned), so
  align finds the segments on the match's timeline.
- **Stored** in `<match day>/ttrally-data/matches.csv` (columns `match_id,part`). Results the
  files had before (align, labels, features, ...) stay on disk but are not used; the match starts
  without. The files must share codec and picture size, as the files of one recording do.

### Videos already cut by others

A video that someone else already cut to its rallies (hard cuts, no untrimmed original) can go
into the highlights of a match day. Put it into the match day folder like the originals, select
it in the launcher and tick **Already cut (by someone else)** below its preview (stored in
`<match day>/ttrally-data/already-cut.csv`).

- **Only for the highlights:** it gets no align, labels, features, detections or cuts, is never
  trained on, and only the tabs that fit are shown: **Rallies from cuts**, Proxy, Refine,
  Highlights. Its status line shows rallies from cuts, proxy and refine.
- **Rallies from cuts** (`ttrally shots`): decodes every frame small (160x90, grey), measures per
  frame how much of the picture changed clearly from the frame before, and takes a frame as a hard
  cut where that change is large (at least 1.5 % of the picture, `--min-change`) and at least 4
  times the average of the frames within half a second around it (`--contrast`). This finds a cut
  between two cameras as well as one between two rallies of the same fixed camera, where only the
  players jump to other places. The shots between the cuts are the rallies; shots shorter than
  1 s (`--min-length`) are left out. Written in the label format to
  `<match day>/ttrally-data/shots/<video id>.csv`; the output lists every cut with its time.
  Fades between shots are not found.
- **Refine:** opens the rallies from cuts in the annotation window, as for detections: two
  halves of a wrongly found cut are merged by dragging an edge onto the neighbour, a missed cut
  is fixed by shortening the rally and adding the second one. Saved in `refined/` and used
  instead of the rallies from cuts.
- **Highlights:** the rallies are listed like those of the other games ("rallies from cuts" or
  "refined rallies from cuts"). Their clips get **no margins**, since the video was cut already
  (margins would show the neighbouring shots).
- **Pipeline and Compute all/missing:** the step **shots** (ticked by default) runs only for
  already cut videos, the other steps only for the other videos (the proxy for both).

```sh
ttrally shots CUT_VIDEO --video-id ID --out-dir <match day>/ttrally-data/shots \
    [--min-length 1] [--min-change 1.5] [--contrast 4] [--decode-backend auto]
```

### White balance

Videos recorded with automatic white balance and exposure differ in colour and brightness, also
between rallies of one video (more or less daylight). Every rally is therefore
corrected on its own towards one reference rally. In the launcher, choose the whole match day,
then the **White balance** tab:

1. **The same spot in every file:** each file (each part of a match on its own) shows a large
   picture from its middle. In the first file, drag a rectangle over a spot that should look the
   same in all files (e.g. the table, a wall, a banner). In every other file it appears with the
   same size where it is in the file before (orange) and can only be moved, onto the same spot
   (then red); "Back to the file before" undoes that.
2. **The reference rally, tuned:** choose a video and one of its rallies (from its cut list) and
   set its look with **Temperature** (warmer: more red, less blue), **Tint** (more magenta, less
   green) and **Brightness** (half to 1.5 times). "Area neutral" sets temperature and tint so
   that the spot becomes grey (a start for white or grey spots), "Reset" returns to the
   recording.
3. **Result:** a frame from each file's middle, corrected as its rallies will be.

When cutting (`cut`, `highlights`), every rally (every clip) is measured on its own: the median
of 7 of its frames (the players mostly disappear), compared with the median of 9 frames of the
tuned reference rally. The rally gets the colour tone the reference has in the spot (a factor
per colour channel, keeping its brightness); with **Also match the brightness** its whole
picture also becomes as bright on average as the reference's. Labels, features and detections
keep the colours as recorded; a fast cut cannot correct (it copies the video).

Stored in `<match day>/ttrally-data/white-balance.csv` (each file's rectangle) and
`white-balance-reference.csv` (the reference rally and its tuning); `cut` and `highlights` use
them with `--white-balance <white-balance.csv>` (the launcher passes it).

### `gui`

The easiest way to work: a window to run all commands without typing them. Start it from the
repository directory:

```sh
build/linux-release/src/ttrally gui          # Linux
build\windows-release\src\ttrally.exe gui     # Windows
```

On the first start, choose the [video library](#video-library) with "Choose..." at the top left;
the window remembers it and the video selected last (in `~/.config/ttrally/`, on Windows in
`%APPDATA%\ttrally\`). The seconds before and after each rally and the cross-fade of the
Highlights tab are remembered there too (`form-values.csv`), for every video and the next
start; emptying a field returns to the default.

- **Left:** the videos of the library by match day, with their progress: aligned, labels
  (complete or in progress), features, detected, proxy, refined, cut. Each match day folds open
  and closed with a click on its name; at the start only the match day opened last is open (a
  folder opened, a video selected or the match day chosen as a whole; chosen as a whole again
  then). This is kept with the library in the launcher's settings file (`ttrally/` in
  `$XDG_CONFIG_HOME` or `~/.config`, `%APPDATA%` on Windows); starting with `--library` for the
  same library keeps it.
  Below, a preview frame of the selected video; the slider picks another position (the frame is
  decoded in the background).
- **Right:** a tab per command (align, annotate, features, detect, proxy, rallies from cuts,
  refine, cut, highlights, train; an [already cut video](#videos-already-cut-by-others) shows
  only its own), filled in for
  the selected video: its pre-cut version, its id (suggested from the file name, e.g.
  `Weiss-Heinemeier_FHD.MP4` → `weiss-heinemeier`), the paths in the match day's
  `ttrally-data/`, and suggestions such as the image models and detectors in the library's
  `ttrally-data/models` and the detectors in `weights/`. Rarely needed options are folded away
  under "Advanced" with the commands' defaults. Fields for files have a "..." button for the file
  dialog. Every field starts with the value that would be used; an emptied field silently
  stands for that value again (shown greyed). The bit rate follows the codec (4 Mbit/s with
  H.265, 8 with H.264) until you enter your own. The tabs stay at the top while their content
  scrolls. The bar between the tabs and the output can be dragged up or down to give either
  more height (the share is kept when the window is resized; not remembered after closing).
- **Run:** the command runs as its own process; its output appears below, and it can be
  cancelled. The exact command line is shown above the button and can be copied. The list of
  videos is updated when a command has finished.
- **Whole match day:** the first entry under each match day chooses the match day as a whole.
  The tabs align, features, detect, proxy and cut then show only the settings that are the same for
  every game and **Compute all / Compute missing**: the command for every game of the match day,
  one after another, or only for those without its result yet. Settings changed there (e.g. the
  bit rate) apply to all games; paths and ids follow each game. Games without the input are
  skipped and listed in the output (align without a pre-cut video, cut without labels or
  detections); a failed game does not stop the others, and "Cancel" stops the rest. "Compute
  all" computes the features again even if they are current. Annotate and refine need a single
  game; train is the same as for a video. The **Matches** tab (first) joins the files of a match
  recorded in several parts, see [Matches of several files](#matches-of-several-files).
- **Pipeline** (only for a whole match day): ticks for the steps shots, align, features, detect,
  proxy and cut (default shots → features → detect → proxy; cut only when ticked, usually after
  refining; shots only runs for already cut videos, the others only for the other videos),
  and below them every game of the match day with a tick (run it or not; "Tick all" / "Tick
  none") and its own choice: **missing** starts the game at its first ticked step without a
  result and runs the later ones too (they would be out of date otherwise), **all** runs every
  ticked step again ("All: only missing" / "All: everything" set it for every game). Next to
  each game is what it will run; **Run** works through the ticked games, all steps of one game,
  then the next. The ticks and choices are kept while the launcher is open. The proxy only runs
  if it is missing (or with "all") and makes no other step run again. Each step uses the
  settings of its own tab. A failed step skips the rest of its game; a step without its input
  (e.g. align without a pre-cut video) is skipped by itself.
- **Train** runs the Python training with `uv` in `training/` (the uv program can be set under
  "Advanced"; a copy in `external/uv/` is found automatically). All videos with features and
  complete labels (or, without them, completely refined rallies) are listed by match day, each
  marked **aligned** (labels from annotate) or **refined** (corrected detections), with a thumbnail (a click shows the video with its preview
  on the left); the ticked ones are trained on, all others validate the model. Each video has a
  **scene** (A, B, ...: the same hall seen from the same camera position): "Detect scenes" under
  each match day (in the video list and in the Train tab) suggests them by comparing the videos' backgrounds (the median of 15 frames, which
  removes the players); the choice in the details of the selected video and next to each video in
  the Train tab corrects them. They are stored in
  `<match day>/ttrally-data/scenes.csv`. A scene with videos in both training and validation is
  pointed out, since such a validation flatters the model (see [the training](training/README.md#training-the-rally-detector)).

- **Highlights:** see [below](#highlights).

Options: `--library` (the library to open, remembered for the next start), `--project`
(project directory with `weights/` and `training/`, default the current one).

### `align`

Aligns a Liimba cut video with the original via audio cross-correlation:

```sh
ttrally align ORIGINAL CUT --out data/align/<video_id>.csv [--report data/align/<video_id>.html]
```

Outputs:

- `<video_id>.csv`: one row per segment of the cut video and its time span in the original,
  as times and as frame indices at the original's frame rate:
  ```
  segment_id,cut_start_s,cut_end_s,orig_start_s,orig_end_s,orig_start_frame,orig_end_frame,orig_fps,offset_s,confidence
  ```
- `<video_id>.gaps.csv`: the parts of the original that are not in the cut video (between
  consecutive segments, before the first and after the last one), for checking for missed
  rallies:
  ```
  gap_id,after_segment_id,orig_start_s,orig_end_s,orig_start_frame,orig_end_frame,duration_s
  ```
- Optional HTML report: a single self-contained file with a summary, warnings, file properties
  (including audio and video start times), an offset-over-time plot, the segments and the gaps.

Times are presentation times in seconds on each file's own timeline. Frame indices are 0-based,
refer to the decoded frames of the original, and `orig_end_frame` is inclusive. The original's
frame rate is read from the file; variable frame rate is detected and handled via the frame
timestamps.

Options:

| Option | Default | Meaning |
|---|---|---|
| `--report FILE` | – | Write the HTML report |
| `--cache-dir DIR` | `data/cache` | Cache for decoded audio and frame timestamps |
| `--no-cache` | – | Neither read nor write the cache |
| `--decode-backend NAME` | `auto` | Video decoding for the visual spot check (see [GPU support](#gpu-support)) |
| `--no-visual-check` | – | Skip comparing one frame from the middle of each segment in both videos |
| `--min-confidence X` | `2` | Peak ratio below which a 2 s audio window counts as uncertain |
| `--local-search S` | `120` | Seconds searched after the previous match before searching the whole original |
| `--threads N` | all cores | Worker threads |
| `-v`, `--verbose` | – | Show FFmpeg diagnostics |

The first run reads the whole original once (decoding the audio and collecting the frame
timestamps), which is limited by disk speed for long recordings. Later runs use the cache.

`align` aborts with an error if a file cannot be opened or has no audio stream, or if the audio
cannot be matched reliably, for example because of a music overlay. Visual alignment is not
implemented. Segment boundaries can be affected by fades in the cut video; they are only
candidates and are set exactly during annotation.

### `devices`

```sh
ttrally devices
```

Lists the hardware decode backends of this platform, whether they are available, and which one
`auto` selects. Example on Linux with an AMD GPU:

```
Video decode backends (probe order on this platform):
  vaapi    available
  cuda     not available (Operation not permitted)
  vulkan   available
  cpu      always available
auto -> vaapi
```

### `annotate`

Opens a window to set the exact start and end frame of every rally, starting from the
candidates found by `align`:

```sh
ttrally annotate data/original.mp4 --segments data/align/<video_id>.csv
```

The window shows the original frame by frame (hardware decoding as in `align`), a timeline of the
current segment or gap, and the list of all segments and gaps with their status.

**Without a pre-cut video** (no Liimba cut, e.g. a video from elsewhere), leave out `--segments`
and give the video id; every rally is then marked by hand:

```sh
ttrally annotate data/original.mp4 --video-id <video_id>
```

The whole video is one gap. Go through it and mark each rally; when you reach the end, press
**R** to check the gap, and the video is complete for training. Opened again later, the window
continues after the last marked rally. The launcher (`ttrally gui`) does this by itself for videos
without a recognised pre-cut version.

Annotating a rally takes three keys, anywhere in the video (inside a segment, in a gap, or
elsewhere):

1. **A** on the first frame in which the ball leaves the palm,
2. **D** on the frame in which the point is decided,
3. **Enter**: the rally is saved to `data/annotations/<video_id>.csv` and the window jumps to the
   next segment that has no rally yet (without segments it stays where it is).

**Ignored sections** leave a stretch of the video out of training, e.g. a rally whose start is
missing because the recording began late: mark it with **A** and **D** as well, then press
**I** instead of Enter. Ignored sections are no rallies; they must not overlap rallies, and a
segment containing one counts as done. Rather mark them a little too wide than too narrow.

Marks are never lost: if start and end are set, they are also saved when you switch to another
segment or close the window (as a rally, or as an ignored section if you were editing one).
Marks that are not saved yet are shown in red on the video.

**A video is finished when every segment and gap is done**, shown as `Segments n/n   Gaps m/m`
and "Complete" at the top of the list (next to the number of saved rallies, how many of them
are lets, and the number of ignored sections). Only finished videos are used for training, because an
unchecked gap may hide a missed rally that would be learned as "no rally":

- Segments that contain a saved rally are done automatically. Gaps are not: a rally reaching
  into a gap, or found in it, leaves the rest of the gap unchecked. Only a gap that rallies and
  ignored sections cover completely is done by itself.
- **X** marks a segment that contains no rally (e.g. a false match of the pre-cut).
- **R** marks a gap that you watched (e.g. at 4x speed) once all its rallies are marked, and jumps to
  the next gap that is not done yet.

The progress is saved next to the labels in `data/annotations/<video_id>.review.csv` (every
segment and gap with its frame range and status); progress kept by earlier versions in `data/annotate/` is taken over on the next start. Closing the window ends the
session; starting it again continues at the first open segment or gap. When you close the window
while segments have no rally or gaps were not checked, a dialog lists them; you can close anyway
or go back to the first of them. When refining detected rallies, not every item needs a look, so
this dialog only appears if incomplete marks would be lost.

Keyboard shortcuts (always shown below the video, together with a legend of the timeline colours):

| Keys | Action |
|---|---|
| Drag an edge | on the timeline: move the start or end of a rally, ignored section or mark; onto a neighbouring rally: merge them |
| Left / Right | one frame back / forward (Shift: 10 frames, Ctrl: 1 second) |
| Space, `[` / `]` | play / pause, slower / faster (0.1x to 4x) |
| A / D / C | mark start / end / serve hit at the current frame |
| T / L | toggle "aborted toss" / "let" |
| Enter / I | save the marks as a rally (go to the next segment) / as an ignored section |
| Esc | discard the marks |
| X | the segment contains no rally |
| R | the gap was checked and contains no rally; go to the next unchecked gap |
| O | reopen the item |
| Del | delete the saved rally or ignored section at the current frame |
| N / P | next / previous open item |
| Home / End | start / end of the current item |
| Mouse wheel | zoom into the video (drag to pan, double-click to reset) |

Options: `--gaps` (default `<segments>.gaps.csv`), `--video-id` (default: name of the segments
CSV), `--annotations-dir` (labels and review progress, default `data/annotations`),
`--decode-backend` (default `cpu`: the window needs every frame in main memory, and copying them
back from the GPU makes VAAPI about 3 times slower here), `--display-height` (default 1080) and
`--frame-memory` (MB of main memory for decoded frames, default 3072, about 16 s of Full HD
frames at 3.1 MB each; with the proxy about four times as long). The window keeps at least 2 s before and after the current frame decoded
(4 s ahead while playing), and a gap of up to 10 s as a whole once it is opened (about 1.9 GB). Going
back is as smooth as going forward, also right after jumping to a segment or gap: the frames
from the keyframe before the target are kept, and the earlier ones are decoded one keyframe
interval at a time, nearest first, while you step.

Saved rallies must follow the annotation rules below; the window refuses, for example,
overlapping rallies or an end before the start.

#### Proxy: smooth scrubbing, also with 4K

Camera videos have a keyframe only every half second or so, so showing any frame means decoding
everything from the keyframe before it; with 4K originals that is so slow that dragging on the
timeline stalls ("decoding..."), on the GPU as well. `--proxy <file>` makes the window show a
small copy of the video instead: 540p, a keyframe every 10 frames, MPEG-4 Part 2 (FFmpeg's own
encoder), so that any frame is there in a few milliseconds. Frame n of the proxy is frame n of
the original, so labels and refined rallies are the same either way; `cut` and `highlights`
always read the original.

```sh
ttrally proxy data/original.mp4 --out data/proxy/<video_id>.mp4
ttrally annotate data/original.mp4 --segments data/align/<video_id>.csv \
    --proxy data/proxy/<video_id>.mp4
```

`annotate` makes the proxy itself first if it is missing, older than the original or has another
number of frames. Making it takes one pass over the original and about 1 to 2.5 GB per hour of
video. The video is made in sections of 20 s, several at the same time: one decoder alone waits
for every frame, so `--parallel` decoders (default 6, with `--decode-backend auto` on the GPU)
each take the next free section, and if they run on the GPU, `--cpu-helpers` software decoders
(default 2) join in, since the CPU is mostly idle then. A 4 min 4K HEVC test clip (RX 7800 XT,
24 threads) took 2.3x real time with one decoder and 7.9x with the defaults, i.e. about 8 minutes
per hour of video. At the end the sections are joined into one file (packets copied, no
re-encoding). A frame the decoder cannot deliver is filled with the one before it (and
reported), so the frame numbers never shift. The proxy is written under a temporary name
(`.part`) and renamed when complete; cancelled, it leaves no files behind.

In the launcher, annotate and refine pass `<match day>/ttrally-data/proxy/<video_id>.mp4`
(under "Advanced"; tick "Show the original" or pass `--no-proxy` to do without), the **Proxy**
tab makes it on its own (decoders and CPU helpers under "Advanced"), and for a whole match day
it is a step of the pipeline (Compute missing makes the missing ones).

### `features`

Computes the image features that the rally detector is trained on and later runs on: every 0.1 s
of the video (on a regular time grid, independent of the frame rate), the frame shown at that
time is scaled to 392x224 pixels and described by the image model DINOv2 ViT-B/14. Per frame,
6 x 768 values are stored: the overall description, the average over the whole image and the
averages over its four quadrants (e.g. near and far player).

```sh
ttrally features data/original.mp4 --video-id <video_id>
```

The model is exported once with the training environment (see `training/README.md`) to
`data/models/dinov2-vitb14.onnx`. Results go to `data/features/<video_id>/`:

| File | Content |
|---|---|
| `features.npy` | float32, one row per 0.1 s, 4608 values per row |
| `times.npy` | float64, time of each row on the video's timeline (seconds) |
| `frames.npy` | int64, frame of the original used for each row |
| `manifest.json` | video, model, execution provider and settings the features were computed with |

Use the same `<video_id>` as for the labels, so that training can match features and labels. A
second run with the same video, model and settings does nothing; `--force` recomputes.

**Faster on GPUs: float16 model.** A model exported with `--precision fp16` runs about four times
faster with WebGPU (RX 7800 XT: about 9 instead of 34 ms per image) but is slower on the CPU. Its
features differ from those of the float32 model, with WebGPU by about 5 % on average. The rally
detector must therefore be trained on features from the same model variant, ideally computed on
the same execution provider, as the features it is later used with. The default is float32.

```sh
ttrally features data/original.mp4 --video-id <video_id> --model data/models/dinov2-vitb14-fp16.onnx
```

Options: `--model`, `--out-dir` (default `data/features`), `--ep` (execution provider, see
[GPU support](#gpu-support)), `--decode-backend`, `--rate` (samples per second, default 10) and
`--batch` (images per model run, default 16).

### `detect`

Finds the rallies of a video with a detector trained by `training/` (see
[`training/README.md`](training/README.md)):

```sh
ttrally detect data/original.mp4 --video-id <video_id>
```

1. **Features:** stored features in `data/features/<video_id>/` are used if they fit the
   detector; otherwise they are computed with the image model given by `--backbone` (default:
   the float16 model). The detector stores which image model, feature parts, sampling rate and
   image size it was trained with; features that differ are refused with an error, features
   computed on another execution provider give a warning (float16 values differ slightly
   between providers).
2. **Detection:** the detector computes a rally probability for every tenth of a second (on the
   CPU; it takes seconds even for long videos), and the decoding chosen during training (a
   threshold or a Viterbi decoder, stored in the model) turns them into rallies.
3. **Output** in `data/detections/`:

   | File | Content |
   |---|---|
   | `<video_id>.csv` | the rallies in the [label format](#annotation-definitions-and-label-format); notes: mean rally probability |
   | `<video_id>.probabilities.npy` | float32, rally probability of every feature row |

   Because the detections use the label format, they can be corrected in the annotation
   window, see [Refining detections](#refining-detections).
4. **Evaluation:** if the video has labels in `data/annotations/`, the detections are compared
   with them: segment F1, precision, recall and the mean boundary error in seconds (the same
   definitions as in training; ignored sections do not count). A note appears if the review of
   the labels is not complete.

Options: `--detector` (default `weights/rally-detector.onnx`), `--backbone` (default
`data/models/dinov2-vitb14-fp16.onnx`), `--video-id`, `--features-dir`, `--out-dir` (default
`data/detections`), `--labels-dir` (default `data/annotations`), `--no-evaluation`, `--ep`,
`--decode-backend`, `--batch`.

To measure how well a detector works, train it without one of the videos
(`uv run python -m ttrally_training.train --videos <the others>`) and run `detect` on the left-out
video: the evaluation shows how it does on footage it has never seen.

### Refining detections

Detected rallies are rarely perfect: a rally may be cut off in the middle, split in two, or
missed. `annotate --detections` opens them in the annotation window to correct them for `cut`:

```sh
ttrally annotate data/original.mp4 --detections data/detections/<video_id>.csv \
    --annotations-dir data/refined
```

- Every detected rally is a segment and already counts as done; the stretches between them are
  the gaps to check (**R**) for missed rallies, which are added with **A**, **D** and **Enter**
  as usual.
- **Drag** the start or end of a rally on the timeline to move it; the video follows the edge.
  Dragged onto a neighbouring rally, both become one (e.g. the two halves of a split rally).
- The result is saved in `data/refined/<video_id>.csv` with the first change or checked item
  (until then the detections are shown). It is kept apart from the labels in `data/annotations/` on purpose: corrected
  detections are good enough for cutting but usually not as exact as labels for training. Still,
  a video **without labels** (e.g. without a pre-cut for align) can be trained on with its
  refined rallies once every gap is checked; labels win where both exist. To
  start again from new detections, delete the refined file and its `.review.csv`.

In the launcher this is the **Refine** tab.

### `cut`

Cuts a video down to its rallies, with a margin before and after each, into one MP4 file:

```sh
ttrally cut data/original.mp4 --video-id <video_id>                  # annotated or detected
ttrally cut data/original.mp4 --rallies data/detections/<video_id>.csv  # a chosen cut list
ttrally cut data/original.mp4 --video-id <video_id> --before 3 --after 1.5
```

- **Cut list:** any file in the [label format](#annotation-definitions-and-label-format). By
  default the [refined detections](#refining-detections) `data/refined/<video_id>.csv` whenever
  they exist, also if refining is not finished (they are what was corrected for this video);
  otherwise the annotations `data/annotations/<video_id>.csv` if they are complete (every segment
  and gap done in `annotate`), then the detections `data/detections/<video_id>.csv` from
  `detect` (`--annotations-dir`, `--refined-dir`, `--detections-dir` change where they are
  looked for). The launcher proposes the same (annotations still in progress only if there is
  nothing else) and offers the others under "Rallies" to choose from.
  Ignored sections are not rallies and are not cut.
- **Margins:** `--before` and `--after` (seconds, default 1 before and 1.5 after). Rallies whose margins overlap
  or touch become one continuous section, so nothing is shown twice.
- **Frame-accurate (default):** every section starts and ends exactly at a frame; the video is
  re-encoded as **H.265 (HEVC)** with the GPU (VAAPI on AMD/Intel under Linux, NVENC, Quick Sync,
  AMF or Media Foundation). Without an H.265 encoder, H.264 is used (GPU, else OpenH264, else
  FFmpeg's own MPEG-4 encoder; no GPL encoders such as x264/x265). With `--codec h264` the GPU
  encoders come first (`h264_vaapi` always at constant bit rate, see below), then OpenH264 on
  the CPU (about 3x real time for Full HD at 60 fps on a 24-thread CPU, but its simple H.264
  profile gives clearly lower quality: on the same clip 43.4 dB PSNR at 8 Mbit/s, against
  45.8 dB for `h264_vaapi` at 8 Mbit/s and 45.9 dB for `hevc_vaapi` at 4 Mbit/s). Colours and value range of
  the source are kept, the audio is encoded as AAC. A 10-minute match takes about 40 s on an
  RX 7800 XT. Before encoding, the output lists the video encoders this FFmpeg supports (in the
  order they are tried), those that cannot be opened on this machine, and the one used with its
  bit rate.
- **Bit rate:** `--bitrate` in Mbit/s, from 1. The default scales with resolution and frame rate: for
  Full HD at 60 fps **4 Mbit/s with H.265** (about 30 MB per minute; at 5 Mbit/s no loss was
  visible on fast rallies) and 8 Mbit/s with H.264. Measured on fast
  rallies with the VAAPI H.265 encoder (PSNR against the original):

  | `--bitrate` | 5 | 6 | 7 | 8 | 12 | 20 |
  |---|---|---|---|---|---|---|
  | PSNR | 41.4 dB | 41.9 dB | 42.8 dB | 43.3 dB | 44.4 dB | 46.5 dB |
  | MB per minute | 39 | 47 | 54 | 62 | 92 | 151 |

  Below 5 Mbit/s the size goes down in proportion (about 7.5 MB per minute per Mbit/s, plus
  1.5 MB per minute of audio); the quality below 5 has not been measured.
- **H.265 playback:** VLC, mpv, current browsers, smartphones, Windows (with the HEVC
  extension), YouTube and Apple devices (Safari, QuickTime, iPhone/iPad) play it. The files use
  the tag `hvc1` and keep the parameter sets (picture size, profile; what a decoder needs
  first) in the file header, as Apple's players require. For maximum compatibility use
  `--codec h264`.
- **Video header:** an MP4 file keeps the parameter sets in its header (`hvcC`/`avcC`), and
  encoders may repeat them in the stream. The VAAPI encoder on Mesa (AMD) writes a header copy
  that differs from the one it actually encodes with; most players read the stream copy and do
  not notice, but Apple's players read the header and then play only the sound or nothing.
  ttrally therefore builds the header from the parameter sets in the stream. Videos made by
  earlier versions (tag `hev1`) are repaired with [`repair-mp4`](#repair-mp4).
- **`h264_vaapi` at constant bit rate:** with FFmpeg's default variable bit rate, Mesa misreads
  the stream headers FFmpeg passes it: for Full HD at 59.94 fps 2, 3, 4 and 6 Mbit/s hung, 7
  and 7.5 gave broken pictures, and the others ignored the bit rate (about 2.4 Mbit/s at "8",
  which showed as blocks in fast motion). ttrally therefore always opens it with constant bit
  rate and access unit delimiters (`rc_mode=CBR`, `aud=1`); with these, 1.5 to 40 Mbit/s all
  worked at the asked bit rate (Mesa 26.2.6, RX 7800 XT). `hevc_vaapi` is not affected.
- **Bit rates the driver gets wrong:** as a safeguard against other driver versions, every VAAPI
  encoder first encodes a short test pattern at the chosen bit rate and decodes it again;
  if that fails, the nearest bit rate that works is used (0.5 Mbit/s steps, the higher one
  first) and the output says which were skipped. Failures are remembered in
  `~/.cache/ttrally/encoder-failures.csv` (on Windows `%LOCALAPPDATA%\ttrally\`) and not tried
  again; delete the file after a driver update. A probe that hangs keeps one CPU core busy until
  the command ends. If an encoder still stops answering while encoding, the command ends after
  20 s with a message and removes the unfinished video.
- **Resolution:** `--resolution original|2160p|1440p|1080p` (default `original`): the height of
  the written video, so a 4K recording can be cut to Full HD (2160p is 4K, 3840x2160; 1440p is
  2560x1440). The picture keeps its shape, and a smaller original is not enlarged. With the
  default bit rate it follows the size (H.265 at 60 fps: 4 Mbit/s for 1080p, 7 for 1440p, 16 for
  2160p). In the launcher the bit rate is proposed for the chosen resolution and empty ("auto")
  for the original's. `--fast` cannot change the resolution.
- **`--fast`:** copies the compressed video without re-encoding (under a second), but each
  section is widened to the keyframes around it. Cameras often write a keyframe only every few
  seconds, so the cut can be much longer than asked (a 3:40 cut became 5:50 with keyframes every
  4 s).

Options: `--rallies`, `--annotations-dir` and `--detections-dir` (where the default looks,
`data/annotations` and `data/detections`), `--out` (used as given; default `<out-dir>/<video_id>-<height>p.mp4`, e.g. `match-1080p.mp4`
with the height actually written), `--out-dir` (default `data/cuts`), `--before`, `--after`,
`--fast`, `--resolution`, `--white-balance` (see [White balance](#white-balance)), `--codec`
(`h265` or `h264`), `--bitrate` (Mbit/s), `--encoder` (e.g. `hevc_vaapi`,
`libopenh264`; default: the first of the codec that works), `--cache-dir`. In the launcher the
encoder is a drop-down list under "Advanced"; hovering an entry says what it runs on and what it
needs.

### `repair-mp4`

```
ttrally repair-mp4 <match day>/ttrally-data/cuts <match day>/ttrally-data/highlights
ttrally repair-mp4 --check video.mp4
```

Repairs the video header of MP4 files made by earlier versions, so that Apple devices play
them (see "Video header" under `cut`): files tagged `hev1`, or whose header differs from the
parameter sets in the stream. Takes files or folders (their MP4 files, not subfolders). Nothing
is re-encoded: the packets are copied, the header is built from the stream's parameter sets and
H.265 is tagged `hvc1`. The copy is written next to the file and replaces it only after its
header and every video and audio packet were checked against the original; otherwise the
original is kept. Files that are fine are left unchanged. About a second per file plus the time
to copy it. `--check` only reports what is wrong.

### `highlights`

The best rallies of a game or of a whole match day as one video. They are chosen in the
launcher's **Highlights** tab, for the game of the selected video, or for all games at once when
the whole match day is chosen on the left (one long list, each game's rallies under a row with
its name, its number of rallies, the length of its game video and its marks; the games are
collapsed at first, a click on a game's row opens or closes its rallies):

- **The rallies** of the game, numbered, with start and length: by default those `cut` would
  use (the refined detections if any, also partly refined, else complete labels, else the
  detections). "Rallies from" above a game's list (in the match day list: right click on the
  game's row) takes them from another cut list of the game instead (complete or unfinished
  labels, detections, refined detections); the marks move to the overlapping rallies. The
  choice is kept per game and used for its highlight videos.
- **Two marks per rally:** *Game* (in the game's highlight video) and *Day* (in the match day's
  highlight video). A match day highlight is also a game highlight; ticking *Day* ticks *Game*,
  not the other way round. "Match day marks the game too" switches this coupling off for a game.
- **Stars:** each rally can be rated with 1 to 5 stars in the *Stars* column (click a star;
  clicking the highest lit star again removes the rating). Like every column, a click on its
  header sorts the list by it (best first; in the match day list within each game). Stars are
  only a rating for choosing; they do not change which rallies go into a video. They are kept
  with the marks and move with them to changed rallies.
- **Preselection:** the first time a match day is opened, the longest rallies of every game
  (5 by default) are ticked as game and match day highlights. "This game" and "All games"
  preselect again with the chosen number, "Clear" removes every mark of the game (for the whole
  match day: "of every game" and "Clear all"). Marks survive
  new detections or refining: they move to the rally that overlaps the marked one.
- **Match day video of a given length** (whole match day): "Match day video at most" takes a
  length (`mm:ss`, `h:mm:ss` or seconds, default 03:00); "Same number from every game" marks
  the longest rallies of each game for the match day, as many from every game as fit with the
  margins and cross-fade. Time left over is not filled with further rallies of single games;
  every game has the same number (a game with fewer rallies gives all it has). Game marks stay.
  The result can then be changed by hand.
- **Average rally length** of each game (all its rallies, marked or not): in the row of each game
  in the match day list ("12, avg 5.1 s": 12 rallies) and above a game's list.
- **Share of each game in the match day video:** the column *In day video* of the match day
  list shows in each game's row how long the game is in the match day video, with the margins
  and slow motions, and its percentage. Each cross-fade counts half for either clip, so the
  games add up exactly to the match day video's length. The list scrolls sideways when it is
  narrower than its columns (the game names stay); the divider to the player can be dragged.
- **Length:** directly above the list, how long the game video and the match day video are
  with the current marks (hh:mm:ss, with the number of rallies and clips): each marked rally
  with the margins, rallies whose margins overlap as one clip, minus the cross-fades between
  clips, as `highlights` makes them. Only a clip at the very end of a recording may come out
  slightly shorter. Updated with every tick and every change of margins or cross-fade.
- **Slow motion:** below the player, for the rally played last: "After rally n" gives it a slow
  motion, shown right after the rally's clip in the game and the match day video, without
  titles. Its part is set like in annotate: pause the player at a frame and press "Start here"
  or "End here" ("Watch the part" plays it); by default the first 1.5 s of the rally. "Slower"
  2x, 3x or 4x shows every frame that many times; the sound is silence or stretched to the
  slower pace at the same pitch. "Draw the section on the picture" lets you drag a section in
  the picture's shape over the player: the slow motion shows only that part, cut from the
  full-size original and then fitted to the output (from a 4K video into a 1080p one, the
  section keeps the 4K detail). "Whole picture" undoes it. "Preview" makes the slow motion
  alone as it will be in the highlight video (slowed, with its sound and section, nothing
  around it) into `<match day>/ttrally-data/cache/slow-motion-preview.mp4` and opens it in the
  system's video player (`ttrally highlights --video-id <game> --slow-motion-of <rally's first
  frame>`). The white balance of its video
  applies. Cross-fades join it like any clip, so a very short slow motion is mostly fade. `ttrally
  highlights --no-slow-motion` (in the launcher "Without slow motions") leaves them out.
- **Order of the video:** by default the games in the order they were recorded (the videos'
  creation time from their metadata, else the file's time; a match of several files by its first
  file), each game's rallies by time. "Order..." next to a video's length opens a window with
  its marked rallies (for the match day video only the match day highlights); drag a row onto
  another to move it there, ">" plays it, "By time" returns to the default. Rallies marked later
  are placed after the rally before them by time. Rallies of one game that follow each other in
  time share a clip where their margins overlap; out of time order each gets its own clip.
  Stored in `rally-order.csv` in the highlights folder.
- **Order of the games in the match day video:** the "Order..." window of the match day video
  also lists its games; drag a game onto another to move it there with all its rallies. A
  chosen order of the rallies is kept within each game and regrouped game by game. Games marked
  later are placed after the game before them by recording time; "By time" returns to the
  default for games and rallies. The match day list shows the games in this order. Stored in
  `game-order.csv` in the highlights folder.
- **Sorting:** a click on a column header sorts the list by it (e.g. by length, longest
  first), a second click reverses the order; the number stays the rally's number in the game.
  In the match day list the rallies are sorted within each game; the games keep their order.
- **Watching:** ">" plays the rally with the margins before and after (without sound) next to
  the list, with the title as it will appear. The player reads the frames at 540, 720 or 1080
  lines, whichever is the smallest at least as high as the picture is shown (also in the
  enlarged window), so that it is not blown up more than needed; when the shown size needs
  another height for half a second, the video is read again at it (the frames kept are fewer
  at larger sizes, about 450 MB at most). The row of the rally played last stays
  highlighted while and after it plays. When the tab is opened, the bar above the output is
  placed so that the list is exactly as high as the player. Dragged down, the list reaches to
  the bottom of the visible area and the player stays at the bottom of its column; the player
  grows with the width of its column (the border between list and player can be dragged).
- **Match:** a second title over every clip of the game videos and the match day video, the
  same for all games of the match day: the teams from the folder name
  (`2026-11-14-WolmirstedtII-Bismark` → "WolmirstedtII - Bismark"; "From the folder name" fills
  it in again), editable and with several lines (e.g. the final score), by default top centre, 6 % of the
  picture height, white on a black torn band (70 % opaque).
- **Players:** the players from the file name (`Weiss-Ohrstedt.MP4` → "Weiss - Ohrstedt"; nothing
  for camera names such as `2X6A4730.MP4`). Doubles start with `Doppel` or `Doubles` (any case),
  the two players of a pair joined by `_`: `Doppel-Weiss_Becker-Mueller_Schmidt.MP4` →
  "Weiss/Becker - Mueller/Schmidt". The title is proposed when a game's highlights are opened
  the first time; a title saved before stays as it is. Editable and with several lines, "Swap players".
  Size, position (top or bottom; left, centre or right; by default bottom centre at 4 % of the
  picture height on a black torn band, 70 % opaque), the colour of the letters (white by default) and an optional border in a colour of its own (off by
  default; the same for the match) are set per game for its game video,
  and once for the match day video, where every game's title looks the same. The game video
  shows the title all the time; the match day video only with "Players on each rally", then
  each clip shows its game's title. "Preview as" shows either layout in the player.
- **Background:** the row below each layout puts a shape behind the title, in a colour and an
  opacity (in percent) of its own: rounded box, pill, cloud, four banners (torn ends, paper
  strip, tape, two layers), brush stroke, speech bubble (its tip points to the nearer edge of the
  picture), ribbon and sport bar. "Per line" gives each line its own shape instead of one around
  all lines. Shapes drawn by chance (cloud, banners, brush stroke) keep their look in every frame
  and every video; "Reroll" draws another one of the same kind. "Effects..." sets the padding
  around the text, the corner radius of the rounded box, a soft edge, an opaque line along the
  edge, a shadow (behind the background, or behind the letters without one; colour, opacity,
  offset, blur) and a glow around the letters (colour, opacity, size). Lengths are given in
  percent of the line height, so they grow with the title.
- **Own shapes:** SVG files in `<library>/ttrally-data/title-shapes/` appear in the shape list
  ("Open the shapes folder..." creates and opens it). They are used as silhouettes: filled with
  the background colour and opacity. The drawing is scaled to the height of the text plus
  padding; only its middle is stretched to the text's width, its ends (a third of it each, at
  most as wide as it is high) keep their shape, so a torn banner stays torn for long names.
  Mind the licence of shapes from the web: public domain (CC0) needs no credit, CC BY needs
  the author named wherever the video is shown.
- **Font:** one for all titles of the match day, chosen from the fonts installed on the
  computer (TrueType and OpenType with the letters of German text, from the usual font folders);
  pointing at a font in the list shows it in the player. The player shows the titles in the
  chosen font as the video will; "Enlarge" shows it in a large window. Without a choice a bold
  system font is used (DejaVu Sans, Liberation Sans or Noto Sans; Segoe UI or Arial on Windows);
  `--font` overrides the choice.
- **Make game video / Make match day video** run `ttrally highlights` with the settings below:
  margins, cross-fade, bit rate and codec.

Every change is saved at once in `<match day>/ttrally-data/highlights/` (`<video id>.csv`
with the marks, `<video id>.settings.csv` with the original, the coupling and the title,
`match-day-title.csv` with the look of the players' titles in the match day video, the
match title and the font; a title's background and effects are saved with it); the
videos are written there too.

```sh
ttrally highlights --highlights-dir <day>/ttrally-data/highlights --video-id weiss-ohrstedt
ttrally highlights --highlights-dir <day>/ttrally-data/highlights --match-day --rally-titles
```

- **Clips:** each marked rally with `--before` and `--after` (default 1 and 1.5 s); rallies whose
  margins overlap become one clip, as in `cut`. The order is the one chosen in the launcher,
  else the games in the order they were recorded and each game's rallies by time.
- **Cross-fade:** `--crossfade` seconds (default 0.5, 0 for hard cuts) in which picture and sound
  of one clip fade into the next.
- **Format:** size and frame rate of the first clip's video (or smaller with `--resolution`, as
  in `cut`); clips of other videos are scaled and fitted to its frame grid. Sound is AAC stereo at 48 kHz. The video is encoded like `cut`
  (H.265 on the GPU by default, `--codec`, `--bitrate`, `--encoder`).
- **Titles** are drawn as set in the launcher (colours, border, background, shadow, glow), in
  the match day's font, else a bold system font (DejaVu Sans, Liberation Sans or Noto Sans on
  Linux, Segoe UI or Arial on Windows), or the TrueType file given with `--font`. SVG
  backgrounds are read from `--shapes-dir` (default `<library>/ttrally-data/title-shapes`, the
  library being the folder around the match day); a missing file is noted and the title drawn
  without its background.

Options: `--video-id` or `--match-day`, `--highlights-dir` (default `data/highlights`), `--out`
(default `<video id>-Highlights-<height>p.mp4` or, for the match day video, the match day
folder's name without its date, e.g. `Haldensleben_II-Bismark-Highlights-1080p.mp4`, in the
highlights directory, with the height actually written; a bare
name also goes there, and `.mp4` is added if it has no extension),
`--before`, `--after`, `--crossfade`, `--rally-titles`, `--no-slow-motion`, `--slow-motion-of`,
`--font`,
`--shapes-dir`,
`--resolution`, `--white-balance`, `--codec`,
`--bitrate`, `--encoder`, `--cache-dir`.

## Annotation definitions and label format

Labels follow these binding definitions:

- **Rally start:** the first frame in which the ball visibly leaves the palm during the service
  toss. Under ITTF rules the ball is in play from the moment it is projected, and this moment can
  be annotated consistently.
- **Rally end:** the frame in which the point is decided (second bounce on the same side, ball
  touching the floor, ball in the net with no further play, etc.).
- **Bouncing the ball before serving** is not part of the rally.
- **Aborted toss** (ball tossed and caught again): counts as a very short rally with the flag
  `aborted_toss`.
- **Let** (serve touching the net, replayed): counts as its own rally with the flag `let`. It
  starts with the toss like every rally and ends when play is stopped. A rally cannot be both an
  aborted toss and a let.
- **Serve contact** (optional): the frame of racket contact on the serve.
- **Ignored section:** a stretch of the video left out of training and evaluation, e.g. a rally
  whose start was not recorded. Not a rally; stored as a row with the flag `ignore` and an empty
  `rally_id`.
- Padding for nicer cuts is added only when cutting, never in the labels.
- Annotation is always done at the original's **native frame rate**. Lower rates, such as 10 fps
  for the model, are derived from it via timestamps.

Labels are stored in `data/annotations/<video_id>.csv`. Like the videos they belong to, they
stay local and are not part of the repository:

```
video_id,rally_id,start_frame,end_frame,fps,serve_contact_frame,flags,notes
match_a,,0,890,59.94,,ignore,recording started mid-rally
match_a,1,10234,10811,59.94,10262,,
match_a,2,12950,13104,59.94,,aborted_toss,
```

- Frames are 0-based and `end_frame` is inclusive. They refer to the decoded frames of the
  original, based on presentation timestamps.
- Rows are sorted by start frame. Ignored sections have an empty `rally_id`, so the rallies are
  numbered 1, 2, 3, ... without gaps.
- `fps` is the exact stream rate (e.g. `60000/1001` → 59.94).

## Data

**Videos are not published**, and neither are audio tracks, extracted frames, caches or the
annotations (in the library's `ttrally-data/annotations/` or `data/annotations/`), which belong to
the videos and name the players in their video ids. Only the code and trained model weights are part of this repository.

If you record your own footage: filming people requires their **consent**. Ask everyone visible
in the recording before you film, and before you share any footage.

## License

This project is **source-available**. It is **not** open source in the sense of the
[Open Source Definition](https://opensource.org/osd): you may use, modify and share it freely
for noncommercial purposes, but **commercial use is not permitted**.

| Part | License |
|---|---|
| Source code | [PolyForm Noncommercial 1.0.0](LICENSE) |
| Trained model weights (`weights/`) | [CC BY-NC 4.0](weights/LICENSE) |
| Code adapted from spin-detector | MIT, in addition to the project license (see [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)) |
| Third-party libraries | their respective licenses (see [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)) |

Copyright (c) 2026 Fabian Weiß. Contributions are welcome under the terms in
[`CONTRIBUTING.md`](CONTRIBUTING.md).

## Credits and citation

This project builds on the following work:

- **spin-detector** by Yuwei Ba: rally segmentation for side-view table tennis video. The MS-TCN
  training setup, Viterbi decoding and evaluation metrics are or will be adapted from it.
  <https://github.com/ibigbug/spin-detector>
- **MS-TCN** by Abu Farha and Gall: the temporal segmentation architecture.

```bibtex
@article{ba2026rally,
  title   = {Annotation-Free Rally Detection in Table Tennis Match Video:
             From Signal Fusion to Supervised Refinement},
  author  = {Ba, Yuwei},
  year    = {2026}
}

@inproceedings{farha2019mstcn,
  title     = {MS-TCN: Multi-Stage Temporal Convolutional Network for Action Segmentation},
  author    = {Abu Farha, Yazan and Gall, Juergen},
  booktitle = {Proceedings of the IEEE/CVF Conference on Computer Vision and Pattern Recognition (CVPR)},
  year      = {2019}
}
```

To cite this project, use the metadata in [`CITATION.cff`](CITATION.cff). GitHub shows it under
"Cite this repository".

## Liimba

This project uses videos cut by [Liimba](https://liimba.com) as an input for creating training
data. It is not affiliated with Liimba. Check Liimba's terms of service before reusing its output,
especially before using it for training data or sharing it.
