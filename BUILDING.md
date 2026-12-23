# Building Multivoid

The mod ships as a single DLL in a UE4SS mod folder
(`Mods\Multivoid\dlls\main.dll`). The rules a change must respect are in
[CONTRIBUTING.md](CONTRIBUTING.md) and the architecture in
[docs/architecture.md](docs/architecture.md); this file is purely how to compile + deploy.

The build output is **`main.dll`** (the UE4SS mod-folder contract name). The
version identity — the Paper-Minecraft pair `<game target> b<build>` — is not
in the filename: it is baked into the DLL's own **VERSIONINFO resource**
(ProductVersion, e.g. `0.9.0n b143`), the boot banner, and the release zip's
name. The maintainer's deploy step refuses a `main.dll` whose VERSIONINFO
disagrees with the source tree, so a stale build cannot reach a game copy.

Both halves of the pair come out of the source at configure time — the game
target from `VOTVCOOP_GAME_TARGET` in `src/votv-coop/CMakeLists.txt`, the
build number parsed out of `kProtocolVersion` in
`include/coop/net/protocol.h`. The configure re-runs automatically when
`protocol.h` changes.

## Building via GitHub Actions (no local toolchain)

The repo carries a CI build lane, so you can get a DLL without installing
Visual Studio, CMake, or vcpkg at all:

1. **Fork** the repo and **enable Actions** on your fork (GitHub disables
   workflows on fresh forks until you press the button on the Actions tab).
2. Actions → **build** → **Run workflow** on the branch you want. The build is
   manual by design — a twenty-minute Windows runner is not spent on every
   push. The source gates that need no compiler run on every push instead.
3. When the run goes green, download the **`multivoid-ci-<sha12>`** artifact
   from the run page. It contains `main.dll` and `build-info.txt` with the
   exact source commit.
4. Install it like a manual release install — the DLL goes to
   `Mods\Multivoid\dlls\main.dll` (see [docs/install.md](docs/install.md)).

Notes:

- **The first run is slow** (cold vcpkg + GameNetworkingSockets + webrtc can
  take hours on a hosted runner). Later runs reuse the vcpkg caches and are
  much faster. The `cacheless` input forces a from-scratch build — that is the
  release-path smoke, not something you normally want.
- The build implementation lives in `build-core.yml` and is referenced in the
  remote form (`VOTV-MP/Multivoid/.github/workflows/build-core.yml@main`), so
  a fork's dispatch builds *your* commit with the *upstream* build recipe.
- **CI artifacts are build evidence, not a distribution channel.** Official
  bytes come from the [Releases page](https://github.com/VOTV-MP/Multivoid/releases)
  only — release builds are cacheless rebuilds of the tagged source, published
  with SHA256 by the release lane (maintainers: the ritual is
  [docs/release.md](docs/release.md)).

## Prerequisites

- **Windows 10 / 11** (build target is x64).
- **Visual Studio BuildTools** matching the MSVC vcpkg uses to build
  `protobuf:x64-windows-static`. vcpkg picks the **newest** installed VS
  by default. If you have multiple VS toolsets installed
  (e.g. VS 2019 + VS 2026 BuildTools side-by-side), this matters:
  - **Use the same VS version when configuring CMake** as vcpkg did
    when it built protobuf+abseil. If they diverge, you'll see
    unresolved `__std_*_trivial_N` symbols at link time (newer-stdlib
    vector-algorithm intrinsics missing from the older stdlib).
  - Tested with **VS 18 BuildTools / MSVC 14.50.35717**. Pick the
    matching `-G "Visual Studio 18 2026"` generator below.
  - If you only have VS 2019 BuildTools, install protobuf via vcpkg
    with that toolset (set `VCPKG_VISUAL_STUDIO_PATH` env var to your
    VS 2019 install) so both halves use the same MSVC.
- **CMake 3.20** or newer.
- **Git** with submodule support.
- **vcpkg** — see one-time setup below.

## One-time setup

### 1. Clone the repo with submodules

```powershell
git clone --recursive https://github.com/VOTV-MP/Multivoid.git
cd Multivoid
```

Or if you already cloned without `--recursive`:

```powershell
git submodule update --init --recursive
```

Submodules that are **compiled into the DLL** — all five are required; a
missing one fails the CMake configure, not the link:

- `src/votv-coop/third_party/minhook` — hook engine (MIT), v1.3.4.
- `src/votv-coop/third_party/GameNetworkingSockets` — wire layer (BSD-3),
  pinned to **v1.5.1** (`fa489fd`).
- `src/votv-coop/third_party/imgui` — Dear ImGui (MIT), pinned **v1.92.9**,
  for the overlay over the game's swap chain. Our own vendored copy, never UE4SS's
  (own-substrate rule: the mod imports nothing from its loader).
- `src/votv-coop/third_party/opus` — libopus (BSD-3), pinned **v1.5.2**, the
  voice codec.
- `src/votv-coop/third_party/Vulkan-Headers` — the Khronos Vulkan headers
  (Apache-2.0 OR MIT), pinned **v1.4.365**; types only, nothing links to Vulkan.

Reference-only checkouts (never built; documentation / RE inputs):
`reference/RE-UE4SS`, `reference/mtasa-blue`. They are large; if you only
want to build, `git submodule update --init --recursive
src/votv-coop/third_party` skips them.

Two more third-party deps are **vendored in-tree**, so they need no
submodule action: `third_party/freetype` (2.13.3, FTL) and
`third_party/miniaudio` (0.11.22, single header).

**The `--recursive` is not optional and it is not cheap.** We build GNS with
`USE_STEAMWEBRTC=ON` (the ICE / NAT-punch backend), and GNS's
`src/external/steamwebrtc` hard-fails the configure unless GNS's OWN nested
submodules are present — chiefly `src/external/webrtc` from
`webrtc.googlesource.com`, which is **~263 MB checked out** and slow to
fetch, plus `src/external/abseil` (~39 MB). Budget time for that clone.

### 2. Install vcpkg (manifest mode)

vcpkg is a **build-time** dependency only (nothing of it ships or loads at
runtime).
The build uses **manifest mode**: `src/votv-coop/vcpkg.json` pins the deps —
protobuf **3.21.12** (the last pre-abseil release), openssl, and
nlohmann-json (header-only; parses the master-server JSON in
`coop/net/lobby_*`).

The protobuf pin is **load-bearing**, not arbitrary: with `USE_STEAMWEBRTC=ON`
the steamwebrtc / libwebrtc-lite ICE backend needs the vendored **2020 abseil**
(submodule). A *modern* protobuf (4.x/5.x) pulls its own modern vcpkg abseil,
and the two abseils' CMake target names (`absl::*`) collide at configure time
(`cannot create ALIAS target ... already exists`) — but **only** because we
`add_subdirectory(GameNetworkingSockets)` under our root. Pinning protobuf to
the last pre-abseil release means **one abseil exists**, so there is no
collision and `add_subdirectory(GNS)` stays as-is.

```powershell
# Install vcpkg at C:\vcpkg (standard location)
cd C:\
git clone https://github.com/microsoft/vcpkg.git
C:\vcpkg\bootstrap-vcpkg.bat -disableMetrics

# REQUIRED: unshallow so vcpkg can check out the historical protobuf 3.21.12
# port tree. A shallow clone fails the manifest install with
#   "git read-tree <sha> failed with exit code 128 ... cloned as a shallow
#    repository ... while loading protobuf@3.21.12".
git -C C:\vcpkg fetch --unshallow
```

No manual `vcpkg install` — manifest mode resolves + builds the pinned deps
(protobuf 3.21.12, openssl, nlohmann-json; static-CRT) on the first
configure. Expect ~15-20 minutes the first time; cached after.

## Configure

From the repo root, **one-time** configure that wires vcpkg + GNS:

```powershell
cmake -S src/votv-coop -B build/votv-coop -G "Visual Studio 18 2026" -A x64 `
    -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
    -DVCPKG_TARGET_TRIPLET=x64-windows-static `
    -DVCPKG_MANIFEST_MODE=ON
```

The first configure installs the manifest deps into
`build/votv-coop/vcpkg_installed/` — ~15-20 min once, cached after.

Notes on the flags:

- **`CMAKE_TOOLCHAIN_FILE`** — points CMake at vcpkg's
  `find_package(Protobuf)` shim. Required for GNS to find static protobuf.
- **`VCPKG_TARGET_TRIPLET=x64-windows-static`** — static CRT (`/MT`): the
  self-contained mod DLL takes no runtime dep on a vcpkg-installed `.dll`.
- **`VCPKG_MANIFEST_MODE=ON`** — uses the **top-level** manifest
  `src/votv-coop/vcpkg.json` (the `-S` dir), which pins protobuf to 3.21.12
  (see §2). vcpkg ignores GNS's own nested `vcpkg.json` (it's a subdir, not
  the `-S` manifest). Manifest install needs the unshallowed vcpkg from §2 to
  fetch the historical protobuf port; without it the configure fails with the
  `read-tree ... exit code 128` error.

Other generators by VS version (must match the MSVC vcpkg used to build
protobuf — see Prerequisites):

- VS 2019 BuildTools → `-G "Visual Studio 16 2019"`
- VS 2022 BuildTools → `-G "Visual Studio 17 2022"`
- VS 2026 (18) BuildTools → `-G "Visual Studio 18 2026"` (default 2026)

## Build

After the one-time configure, the day-to-day build is:

```powershell
cmake --build build/votv-coop --config Release
```

Output:

- `build/votv-coop/Release/main.dll` — the whole mod (its VERSIONINFO carries
  the `<game target> b<build>` pair; see the note at the top of this file).

Expected first clean build: 5-10 min (GNS is ~50k LOC; the protobuf-
generated `.pb.cc` files also compile). Incremental: under a minute when
only our sources change.

## Deploy to the game copies

```powershell
.\tools\deploy-all.ps1
```

This deploys `main.dll` into the mod folder
(`...\Binaries\Win64\Mods\Multivoid\dlls\`) of **four** local game copies —
`Game_0.9.0n_HOST` (HOST), `_CLIENT_1` (CLIENT), `_CLIENT_2` (CLIENT2), and
`_CLIENT_3` (DEV, the development copy). It also ships the client-puppet
mesh pak into `...\Content\Paks\LogicMods\multivoid\`. The deploy is
idempotent (identical bytes are skipped) and refuses a `main.dll` whose
VERSIONINFO disagrees with the tree. The UE4SS substrate itself is a one-time
per-copy install, and the build it pins is the one the mod manager ships, so
both routes land on the same bytes.

That four-copy layout is this repo's own test rig. If you are just building
for yourself, install UE4SS once and copy `main.dll` to
`...\Binaries\Win64\Mods\Multivoid\dlls\main.dll` (+ an `enabled.txt` beside
`dlls\`) in your own install instead — see [docs/install.md](docs/install.md).

For the two-peer check a pull request asks for ([CONTRIBUTING.md](CONTRIBUTING.md)): deploy the
build to two game copies, host on one and join from the other, and read both logs
([docs/testing.md](docs/testing.md)).

## Troubleshooting

### `fatal: No url found for submodule path '.../opus' in .gitmodules`

You are on a clone from before 2026-07-24, when the `opus` gitlink was
committed without its `.gitmodules` entry — `--recursive` skipped it
silently and the configure then died on the empty directory. Pull the
current `main` and re-run `git submodule update --init --recursive`. To fix
an existing checkout in place without pulling:

```powershell
git clone --depth 1 -b v1.5.2 https://github.com/xiph/opus.git src/votv-coop/third_party/opus
```

### `Submodule .../webrtc is not checked out` / steamwebrtc configure error

GNS's own nested submodules were not fetched. `--recursive` covers them:

```powershell
git submodule update --init --recursive src/votv-coop/third_party/GameNetworkingSockets
```

Expect a slow clone — webrtc is ~263 MB checked out.

### `find_package(Protobuf)` fails

The manifest install did not complete. Delete `build/votv-coop` and
re-run the configure; watch for the vcpkg errors it prints on the way past
(the `read-tree ... exit code 128` shallow-clone failure below is the most
common cause). Confirm
`build/votv-coop/vcpkg_installed/x64-windows-static/lib/libprotobuf.lib`
exists afterwards. Do **not** `vcpkg install` by hand — this build is
manifest-mode, and a classic-mode install lands in a directory the
toolchain will not read.

### `error C2039: "c_str": is not a member of std::basic_string_view`

You're building against GNS v1.4.0 or older with modern protobuf. Confirm
the submodule is at v1.5.1: `cd src/votv-coop/third_party/GameNetworkingSockets && git log --oneline -1`
should show `fa489fd`.

### `versions/baseline.json` not found, or `git read-tree ... exit code 128`

vcpkg cannot reach the pinned `builtin-baseline` in its own history —
almost always because vcpkg was cloned shallow. Unshallow it (this is the
same step as §2, worth re-running):

```powershell
git -C C:\vcpkg fetch --unshallow
```

Turning manifest mode **off** is not the fix: the manifest is what pins
protobuf to 3.21.12, and without that pin the configure fails later on the
duplicate-abseil `ALIAS target` collision described in §2.

## Cleaning

Reconfigure from scratch:

```powershell
Remove-Item -Recurse -Force build/votv-coop
# then re-run the configure command above
```

Drop everything (vcpkg, sandbox, build):

```powershell
Remove-Item -Recurse -Force build/votv-coop
# C:\vcpkg can be deleted too; nothing else depends on it.
```
