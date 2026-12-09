# Fantasy Launcher 1.0

**Fantasy Launcher** is a Fantasy-themed redesign of the real **Prism Launcher 12** Qt/C++ core. It preserves Prism’s original instance manager, instance groups, mods, import/export, accounts, Java settings, launch pipeline and task progress. It is not an Electron demo and it does not replace Minecraft, Prism authentication, account storage, or license checks.

- **Platform:** Windows x64
- **Internal compatibility:** `prismlauncher.exe`, `prismlauncher.cfg`, Prism instance/core names remain unchanged
- **Release:** `v1.0.0` / `Fantasy Launcher 1.0`
- **Portable download:** `FantasyLauncher-Portable.zip`
- **Source download:** `FantasyLauncher-Source.zip`, or the repository source
- **License:** GPL-3.0; existing Prism, MultiMC, PolyMC and third-party notices are preserved in `LICENSE` and `COPYING.md`

## Fantasy interface

Fantasy replaces the presentation with a frameless **1040 × 640** dark window. The original size remains user-resizable. Layout, typography, accent colors, rounded cards and transparent corners are implemented in `launcher/ui/widgets/FantasyHome.cpp`. The main layout uses a **1fr / 310px** split.

Tabs:

1. **Главная** — supplied Fantasy banners, release notes, real launch/progress and quick access to Prism functions
2. **Моды** — embedded original Prism instance manager, instance creation/import, selection, groups, mods, context actions and drag/drop
3. **Аккаунты** — real Prism account dialog; no account restrictions or authentication changes
4. **Профиль** — active account/profile and skin/account shortcuts
5. **Настройки** — real Prism settings dialog, including Java settings

In **Моды**, hold the left mouse button on empty list space and drag a rectangle. Intersected instances are selected. **Ctrl** toggles/adds selections; **Shift** selects a visible range; release hides the rubber band. Dragging an instance itself still moves it between Prism groups. Original actions on selected/current Prism instances remain available.

The displayed name is **Fantasy Launcher**. The release rebrand removes the old “anime pack”, balance, `0`, `+`, currency and unrelated promo copy. It does not invent paid services, cosmetic packs, mods, servers or Minecraft content. Artwork provenance is recorded in `launcher/resources/fantasy/artwork-manifest.json`. The existing normal launcher icon is retained. Supplied artwork is packaged locally; exact pixel-perfect reproduction of a separate detailed mockup was not verified.

## Portable installation

1. Download **FantasyLauncher-Portable.zip** from the [latest release](https://github.com/rerrhd2/FantasyLauncher/releases/latest).
2. **Extract the entire ZIP** to a writable directory. Do not run EXE files from inside the archive.
3. Run `Start-Fantasy.cmd` inside the extracted folder. `prismlauncher.exe` can also be run from that directory.
4. No administrator rights are required. User settings/data stay inside portable mode; no user accounts or instances from another launcher directory are read or migrated.
5. The ZIP includes required Qt 6 runtime, image/SVG plugins, VC++ runtime, Prism helper binaries and required `jars/*.jar`. `portable.txt` enables portable mode.
6. `package-manifest.json` lists packaged file hashes. `FantasyLauncher-Portable.zip.sha256` provides the archive checksum. The release also offers `FantasyLauncher-Source.zip`.

Verify a downloaded archive in PowerShell:

```powershell
Get-FileHash .\FantasyLauncher-Portable.zip -Algorithm SHA256
Get-Content .\FantasyLauncher-Portable.zip.sha256
```

### Not bundled

- Minecraft itself, a ready Minecraft instance, game assets or mods
- Java runtime 8/17/21; managed Java can be downloaded through Prism
- Microsoft credentials, accounts, official Minecraft license/content, server access or paid services

## Java

Open **Настройки → Java** (also reachable from Fantasy profile helpers).

Prism can download supported managed runtimes. On Windows select `bin\javaw.exe` or `bin\java.exe`, not a directory; `javaw.exe` is normally selected for launching Minecraft. `java.exe` is useful when console output is desired. Use **Java Test** after selection. Recommended versions depend on Minecraft/loader requirements; commonly:

- **Java 8:** older supported Minecraft versions
- **Java 17:** Minecraft 1.18–1.20.4 and supported modpacks
- **Java 21:** Minecraft 1.20.5+ and versions requiring Java 21

Minecraft 1.17 commonly needs Java 16/17; check the instance requirements. Verify the actual required version instead of assuming every Minecraft release maps permanently to one Java version. Both `java.exe` and `javaw.exe` must exist in a complete Windows JRE. Architecture must match **x64** on this build. `JavaChecker`, `JavaCheck.jar`, checksum verification and extraction are Prism-managed. Incorrect Java version, corrupt/incomplete archive, checksum mismatch, HTTP/network errors, missing runtime executables, permissions, insufficient memory or incompatible game/mod requirements can still prevent a launch. A successful Java check is **not** a Minecraft launch test.

## Build from source

Requirements: Visual Studio 2022 Build Tools (x64 C++), Qt **6.8.3** `msvc2022_64`, JDK **17**, vcpkg, CMake/Ninja, Windows x64. Qt/Prism authentication configuration supplied by the original project still applies; no secrets are included.

```cmd
cd C:\path\to\FantasyLauncher
```

Clean configuration:

```cmd
set "FANTASY_QT_DIR=C:\Qt\6.8.3\msvc2022_64"
set "FANTASY_JAVA_HOME=C:\path\to\jdk-17"
cmd.exe /d /c Configure-Fantasy.cmd
```

Build Release:

```cmd
cmd.exe /d /c Build-Fantasy.cmd
```

If `build-fantasy` is removed, run `Configure-Fantasy.cmd` first. `Build-Fantasy.cmd` only auto-configures when `build-fantasy\CMakeCache.txt` is absent; it does not recreate a deleted cache after the source directory itself was removed.

Portable package + ZIP:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\Package-Fantasy.ps1
```

Outputs:

```text
dist\FantasyLauncher\
Desktop\FantasyLauncher-Portable.zip
Desktop\FantasyLauncher-Portable.zip.sha256
```

`Package-Fantasy.ps1` creates a **new clean staging directory**, does not package an already launched portable folder, rejects private/runtime files, checks required Qt/SVG/JPEG/helper/JAR files, preserves any previous portable directory as `.previous-*`, and writes file checksums. Add `-NoArchive` to produce only `dist\FantasyLauncher`.

## Source map

- `launcher/ui/widgets/FantasyHome.cpp`, `FantasyHome.h` — Fantasy layout, tabs, cards, artwork, release copy, progress
- `launcher/ui/MainWindow.cpp`, `MainWindow.h` — Fantasy/Prism integration, embedded instance manager, real `Application::launch` / `LaunchController`, task progress
- `launcher/ui/instanceview/InstanceView.cpp`, `InstanceView.h` — Prism instance view, extended selection and rubber band
- `launcher/resources/fantasy/` — local Fantasy artwork and resource registration
- `program_info/CMakeLists.txt` — displayed name; internal binary name preserved
- `Build-Fantasy.cmd`, `Configure-Fantasy.cmd`, `Package-Fantasy.ps1`, `Start-Fantasy.cmd`
- `FANTASY-README.md` — detailed Fantasy integration notes and automated checks
- `tests/fantasy/` — Fantasy UI, real application, selection, packaging and managed Java tests
- `tools/fantasy/extract_artwork.py` — deterministic extraction from supplied artwork references

## Verification in this release

Completed on Windows x64 against the existing Release build:

- Full Release rebuild: **PASS**
- Full `CTest` run: **23/23 PASS** (this full run was completed before the latest changes; it was not rerun after every final edit)
- Fantasy UI smoke: **PASS** for layout, resources, tabs, launch/progress, profile, real instance-manager signal, rounded resources and removed balance/old copy in its tested checks
- Real `Application` / `MainWindow` integration: **24/25 checks passed** in the latest run. Covered include original Prism manager, **left-drag rectangle + Ctrl + Shift + release**, news, real Prism settings/accounts, release content and safe restoration. **One check remains failed:** `real Fantasy surface corners transparent, not system grey`.
- Managed Java: real uncached Prism downloads of Temurin JRE **8, 17, 21**; SHA-256; extraction; `java.exe`; `javaw.exe`; x64 `amd64`; JavaChecker; relevant negatives; **missing JavaCheck.jar completion**. Runtime versions observed include `1.8.0_514`, `17.0.21.1`, `21.0.13.1`. Full machine-readable evidence was retained locally.
- Clean portable packaging: **PASS**; all required runtime/helper files checked; no test accounts/instances/configuration; archive generated.
- Portable re-extract smoke: required artifact checks are run separately; no private runtime data is included.

Not verified: actual Minecraft launch on a ready instance, official server access, modpack compatibility, pixel-perfect screenshot matching, or every possible Java error. No claim is made that a successful JavaChecker result proves Minecraft itself starts.

The runtime portable ZIP is built from this source with `Package-Fantasy.ps1`. Build outputs, tests, user data, secrets, temporary checkouts and generated caches are intentionally excluded from source distribution.
