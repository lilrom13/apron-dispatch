# Building

## Requirements

| | Windows (main platform) | Linux / macOS |
|---|---|---|
| Compiler | MSYS2 UCRT64 GCC (C++20) | GCC 12+, Clang 15+ or Apple Clang |
| Qt | 6.7 or newer: Core, Gui, Widgets, PrintSupport, Network, Test | same |
| OpenJPEG 2 | `mingw-w64-ucrt-x86_64-openjpeg2` | `libopenjp2-7-dev` (Debian, Ubuntu) or `brew install openjpeg` |
| Tools | CMake 3.21+, Ninja | CMake 3.21+, Ninja |

Windows setup, from PowerShell:

```powershell
winget install MSYS2.MSYS2
C:\msys64\usr\bin\pacman.exe -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-qt6-base mingw-w64-ucrt-x86_64-openjpeg2
```

Up to 0.1.0-beta.2 the Windows build used MSYS2's MINGW64, which MSYS2 is phasing out. A build folder from that time is configured again by `build.ps1`.

## Build scripts

### Windows: `scripts/build.ps1`

```powershell
.\scripts\build.ps1                                  # Release build into .\build, then all tests
.\scripts\build.ps1 -Config Debug -BuildDir build-debug
.\scripts\build.ps1 -SkipTests
.\scripts\build.ps1 -Clean                           # delete the build folder first
.\scripts\build.ps1 -Package                         # + the zip and the setup file in dist\
.\scripts\build.ps1 -Package -VersionSuffix -beta.4 # version label for pre-releases
.\scripts\build.ps1 -Msys2Root D:\msys64             # MSYS2 somewhere else (or set MSYS2_ROOT)
.\scripts\build.ps1 -PluginDev -SkipTests           # X-Plane plugin dev build, see below
```

`-Package`:

1. copies `ApronDispatch.exe` to `dist\ApronDispatch-<version>-win64\`,
2. runs `windeployqt` for the Qt libraries and plugins,
3. copies every other MinGW DLL the program needs (found with `objdump`),
4. adds the licence of every library from its MSYS2 package to `licenses\`, with a list in `LIBRARIES.txt`; stops when one is missing,
5. adds the README, changelog, `LICENSE`, `profiles\` and the example in `aircraft-types\`,
6. **smoke-tests the package**: starts it without MSYS2 on the `PATH`, renders every tab to PNG with `--screenshots` and fails if it does not exit cleanly,
7. zips the folder,
8. makes the setup file from the same folder with NSIS (`pacman -S mingw-w64-ucrt-x86_64-nsis`) and `resources/setup.nsi`.

`.\scripts\test-setup.ps1 dist\ApronDispatch-<version>-setup.exe` installs that file in a temporary folder, starts it, updates it, removes it and checks what is left.

### Linux / macOS: `scripts/build.sh`

```bash
scripts/build.sh                  # Release build + tests
scripts/build.sh --debug --no-tests
scripts/build.sh --package        # cmake --install into dist/ and a .tar.gz
scripts/build.sh --appimage       # Linux: one file in dist/ with Qt and the plugin in it
scripts/build.sh --appimage --version-suffix -beta.4   # version label for pre-releases
scripts/build.sh --plugin-dev     # X-Plane plugin dev build, see below
CMAKE_ARGS="-DCMAKE_PREFIX_PATH=$HOME/Qt/6.8.3/gcc_64" scripts/build.sh
```

`--package` leaves Qt out: the `.tar.gz` needs Qt 6.7 or newer on the PC it runs on.

`--appimage` runs `scripts/package-appimage.sh`, which:

1. downloads `linuxdeploy`, its Qt plugin, `appimagetool` and the AppImage runtime into `build/appimage-tools/`, in fixed versions with a checksum,
2. installs the program and the X-Plane plugin into `build/AppDir/` and adds Qt and the other libraries,
3. adds the licence of every library, with a list in `LIBRARIES.txt`; stops when one is missing,
4. makes `dist/ApronDispatch-<version>-x86_64.AppImage`,
5. **smoke-tests it**: renders every tab to PNG with `--screenshots`, with `xvfb-run` when there is no display.

An AppImage needs the glibc of the PC it was made on, or a newer one. Make the ones for others on Ubuntu 22.04, with `g++-12` (`CXX=g++-12`) and a Qt from the Qt installer or `aqtinstall`, because the Qt of Ubuntu 22.04 is too old.

### Plain CMake

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

`-DAPRON_BUILD_TESTS=OFF` skips the tests.

### Presets

`CMakePresets.json` has two presets for the MSYS2 UCRT64 toolchain in `C:\msys64`: `debug` (into `build-debug\`) and `release` (into `build\`, the folder `build.ps1` uses).

```powershell
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

With MSYS2 somewhere else, copy a preset into `CMakeUserPresets.json` (git-ignored) and change its paths.

## Visual Studio Code

The repository has a shared setup in `.vscode\`: settings, tasks, debug launchers and recommended extensions. Anything else you put in `.vscode\` stays local.

1. Install the recommended extensions when VS Code offers them: C/C++, CMake Tools and PowerShell.
2. For debugging, install gdb: `C:\msys64\usr\bin\pacman.exe -S mingw-w64-ucrt-x86_64-gdb`.
3. Open the repository folder. CMake Tools configures the `debug` preset; pick another in the status bar.

| | |
|---|---|
| **Ctrl+Shift+B** | *Build (Debug)*: configures and builds `build-debug\`. *Build (Release)* and *Full build and tests (build.ps1)* are under *Terminal → Run Task*. |
| *Run tests (Debug)* | `ctest --preset debug`, offscreen. |
| **F5** *Apron Dispatch (test data)* | Builds, then debugs the program with its own data file in `appdata\` (git-ignored), so your real data is never touched. |
| **F5** *Apron Dispatch (my data)* | The same with your normal data file. |
| **F5** *Test suite* | Debugs one test program you pick from a list. Add a test function name to its `args` to run only that test. |

The tasks and launchers put `C:\msys64\ucrt64\bin` first on the `PATH`, for the compiler and the Qt DLLs. With MSYS2 somewhere else, change that path in `.vscode\tasks.json` and `.vscode\launch.json`.

### X-Plane plugin dev build

The plugin in `plugin/` is built with the program, into `build\Resources\plugins\ApronDispatch\`. A dev build adds two things for testing in X-Plane:

- **Developer-only tools.** Code inside `#ifdef APRON_PLUGIN_DEV` is compiled in, for example a test panel under *Plugins → Apron Dispatch*. A normal build leaves it out.
- **A version that changes with every build.** `version.txt` gets an 8-character SHA-256 of the built `ApronDispatch.xpl`, for example `0.6.2-dev+d3e4fb61`. *File → Settings* compares it with the installed plugin's `version.txt` and offers **Update Plugin...** whenever they differ, so each new dev build can be installed without raising the plugin version. The plugin's own window shows `0.6.2-dev`, without the hash.

```powershell
.\scripts\build.ps1 -PluginDev -SkipTests     # Windows
```

```bash
scripts/build.sh --plugin-dev --no-tests      # Linux, macOS, MSYS2 shell
cmake -S . -B build -DAPRON_PLUGIN_DEV=ON     # plain CMake
```

Then close X-Plane, open *File → Settings* in the program you just built, and click **Update Plugin...**.

The setting stays in the build folder. `build.ps1` and `build.sh` set it on every run, so the next run without the switch makes a normal plugin again; with plain CMake, pass `-DAPRON_PLUGIN_DEV=OFF` yourself. A dev plugin is never packaged: `-PluginDev -Package`, `--plugin-dev --package` and `--plugin-dev --appimage` stop at once, and `-Package` stops if the plugin in the build folder is a dev build.

A normal build writes the plain version from `plugin/CMakeLists.txt`; when to raise it is under [The X-Plane plugin's version](#the-x-plane-plugins-version).

## Tests

| Test | Kind | Covers |
|---|---|---|
| `tst_domain` | Qt Test | Status machine, geo and atmosphere math, runway selection and wind components, weight and balance, metrics and alerts, fingerprint and sign-off, post-flight, logbook, maintenance, route progress, forecast grids. |
| `tst_performance` | Qt Test | Aircraft files: reading, the checks and their messages, takeoff and flight profile, and their use in a mission. Uses the invented example aircraft. |
| `tst_services` | Qt Test | OurAirports CSV parsing, METAR/TAF parsing and flight categories, the JSON store (seed, corrupt-file quarantine, backup recovery, read-only newer schema, v1 migration, round trip, restore safety copy), X-Plane packets, METAR and GRIB2 files, map tile cache, the local web server, installing the X-Plane plugin. |
| `tst_fuzz` | Qt Test | Randomly damaged files and packets for every reader: flight plans, performance files, aircraft files, runways, METAR, TAF, GRIB, simulator packets, the data file. |
| `tst_controller` | Qt Test | Mission codes, lifecycle rules, dispatcher requirement, release withdrawal on edit, protected fields, post-flight completion, referential integrity, pending LNM airports, runway import, metrics cache, the web view and its access code. |
| `tst_ui` | Qt Test (offscreen) | Every dialog opens with real data and returns it unchanged; main window builds all tabs; live map drawing. |
| `tst_crash` | Qt Test | Crashes the real program in four ways and reads the report it leaves (Windows). |
| `DomainSmokeTests` | console | Earlier end-to-end checks: math, Little Navmap parsers, persistence. |

Run one suite with its own options, for example only the runway tests:

```powershell
.\build\tst_domain.exe runwaySelectionPriority
```

The UI test and the CTest entries set `QT_QPA_PLATFORM=offscreen`, so no window opens.

## Reading a crash report

A report names the calls as addresses. With the symbols of exactly that version, `scripts/read-crash.ps1` adds the functions and lines:

```powershell
.\scripts\read-crash.ps1 crash-20261216-184015.txt ApronDispatch.debug
```

`ApronDispatch.debug` is in `ApronDispatch-<version>-symbols.zip`, which every release has next to its other files and `-Package` writes to `dist\`. To try it, start the program with `--crash-test memory` (or `stack`, `exception`, `fatal`) and a `--data-file` of its own.

## Continuous integration

`.github/workflows/ci.yml` runs on every push to `main` and every pull request:

- **Windows**: MSYS2 UCRT64 + Qt 6, `scripts/build.ps1 -Package` and `scripts/test-setup.ps1`, uploads the zip and the setup file as a workflow artifact (kept 14 days).
- **Linux**: `.github/workflows/linux.yml`, in an Ubuntu 22.04 container with GCC 12 and Qt 6.8 LTS from `aqtinstall`: `scripts/build.sh --appimage`, uploads the AppImage as a workflow artifact (kept 14 days).
- **Memory checks**: the same tests on Linux with `-DAPRON_SANITIZE=ON`, which stops on reads outside the data, use after free and undefined behaviour.

## Logo

The drawings are in `resources/logo`: `logo.svg` for 48 pixels and more, the simpler `logo-small.svg` for 32 pixels and less, and `logo-ipad.svg` with a background for the iPad's Home Screen. After changing one, export the pictures again: `resources/apron-dispatch*.png`, `resources/apron-dispatch.ico` (16, 24, 32, 48, 64 and 256 pixels), `src/web/icon.png` (180 pixels), `src/web/logo.png` (96 pixels) and `docs/images/logo.png`.

## Releasing

A release is made on its release branch, see [Branches and releases](Branches-and-Releases.md).

1. Update `VERSION` in `CMakeLists.txt` and `CHANGELOG.md`.
2. If anything in `plugin/` changed since the last release, bump the plugin's version, see [below](#the-x-plane-plugins-version).
3. Optional: write `docs/release-notes/v<version>.md`; otherwise GitHub generates notes. `{REPO}` in it becomes the address of the repository.
4. Tag and push:

   ```bash
   git tag -a v0.1.0-beta.4 -m "Apron Dispatch 0.1.0 beta 4"
   git push origin v0.1.0-beta.4
   ```

`.github/workflows/release.yml` checks the tag against the CMake version, then builds, tests and packages for Windows and, with the same `linux.yml` as above, for Linux. When both are done it publishes a GitHub release with the setup file, the zip, the AppImage and the symbols for crash reports of the Windows version. When one fails, nothing is published. Tags with a suffix (`-beta.2`, `-rc.1`) become pre-releases.

### The X-Plane plugin's version

Every build, and so every release, builds the plugin again and ships it in the zip, the setup file and the AppImage. Users are not asked to install it again for that: *File > Settings* compares only the text of `version.txt` in the package with the one in X-Plane, and offers *Update Plugin...* when they differ. A rebuilt plugin with the same version is not offered.

So the plugin's version changes by hand, and only when the plugin changes:

- **Bump it** in `project(... VERSION x.y.z ...)` of `plugin/CMakeLists.txt` in the same change as any change to the plugin's code, or at the latest before the release that ships it. `version.txt` is written from it.
- **Leave it** when only the program changed: users then keep the plugin they have.
- A change to the plugin without a bump never reaches users who already installed it, because their `version.txt` still matches.

[Dev builds](#x-plane-plugin-dev-build) of the plugin, never released, add a hash of the `.xpl` file to the version instead, such as `0.6.2-dev+a25c35b5`, so every changed build is offered as an update while testing, without bumping the number.

## Documentation

The pages you are reading live in `docs/wiki/`; the screenshots of the tabs in `docs/images/` are produced with:

```powershell
.\build\ApronDispatch.exe --data-file $env:TEMP\apron-doc\data.json --screenshots docs\images
```

The numbers in their names follow the order of the tabs. The pictures of the live map (`04-…`, `live-…`, `ipad-…`) need X-Plane running and connected, and the dialogs were taken by hand: after running the command, put `04-live-flight-wx-map.png` back.

`scripts/publish-wiki.sh` copies the pages to the repository's GitHub wiki (the wiki needs a public repository or a paid plan, and its first page must be created once in the web interface).
