# Build Guide

QontrolPanel is a Windows desktop application built with Qt 6, CMake, MSVC, vcpkg, hidapi, and a vendored HeadsetControl library.

## Requirements

- Windows 10 or newer.
- Git for Windows.
- Visual Studio 2022 with the `Desktop development with C++` workload and ATL for the v143 toolset.
- CMake 3.30 or newer.
- Ninja or the Visual Studio CMake generator.
- Qt 6.9 or newer for MSVC 2022 64-bit.
- Python 3.11 or newer while `BUILD_TESTING` is enabled, which is the CMake default.
- vcpkg installed at `C:\vcpkg` or passed explicitly through `CMAKE_TOOLCHAIN_FILE`.
- vcpkg packages:
  - `hidapi:x64-windows`
  - `getopt-win32:x64-windows` for the vendored HeadsetControl build.

The CI workflow uses Qt `6.12.1` on the `windows-2025-vs2026` runner. Visual Studio 2026 hosts the build, while its MSVC 2022-compatible `v143` toolset matches the supported Qt binary kit.

## Clone

Clone with submodules:

```pwsh
git clone --recursive https://github.com/ChrisLauinger77/QontrolPanel.git
cd QontrolPanel
```

If the repository was cloned without submodules:

```pwsh
git submodule update --init --recursive
```

The build fails early if `dependencies/headsetcontrol/CMakeLists.txt` is missing.

## Install Dependencies

Install or update vcpkg:

```pwsh
git clone https://github.com/microsoft/vcpkg.git C:\vcpkg
git -C C:\vcpkg checkout --detach (Get-Content cmake/vcpkg-baseline.txt -Raw).Trim()
C:\vcpkg\bootstrap-vcpkg.bat
```

For a build matching CI and Release, use a fresh build directory and install the native packages from the repository root. The project triplet links hidapi statically and keeps the MSVC runtime dynamic.

```pwsh
C:\vcpkg\vcpkg install hidapi:x64-windows getopt-win32:x64-windows `
  --overlay-triplets="$PWD/cmake/triplets" `
  --x-install-root="$PWD/build/vcpkg_installed"
```

Install Qt with the online installer. Select the MSVC 2022 64-bit kit for a stable Qt 6 release. Keep Qt Creator, CMake, and Ninja enabled.

## Configure

From a Visual Studio 2022 developer shell, Qt Creator, or another environment where Qt and MSVC are available:

```pwsh
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
  -DVCPKG_TARGET_TRIPLET=x64-windows `
  -DVCPKG_INSTALLED_DIR="$PWD/build/vcpkg_installed"
```

In Qt Creator, set `VCPKG_INSTALLED_DIR` to the same absolute package directory. Local builds using the stock vcpkg `x64-windows` triplet and global installation can omit both vcpkg arguments after the toolchain file. Those builds normally use shared hidapi.

Useful optional arguments:

```pwsh
-DCMAKE_BUILD_TYPE=Release
-DCMAKE_PREFIX_PATH=C:/Qt/6.12.1/msvc2022_64
```

When using a multi-config generator such as Visual Studio, pass the build configuration during build and install instead of relying on `CMAKE_BUILD_TYPE`.

## Build

```pwsh
cmake --build build --config Release
```

Normal builds compile existing translations without editing `.ts` sources. Extract new source messages and remove messages no longer present in the source explicitly when needed:

```pwsh
cmake --build build --target update_translations
```

Extraction uses `-no-obsolete` to remove obsolete and vanished messages. Review additions, changes, and removals in `i18n/*.ts` before committing; Git history retains removed translations. Compiled `.qm` files are generated outputs.

The translation workflow compares freshly compiled English catalogs with the committed files in `i18n_compiled`. It preserves the English update date when the `.qm` content is unchanged, avoiding date-only pull requests after squash merges. Progress generation reads saved dates from `i18n_compiled/translation_progress.json`; other languages retain the existing single-catalog commit policy for date updates. Run its regression tests with `python3 tests/test_translation_progress.py`.

### Extract translation messages on Linux

Qt's `lupdate` can scan the C++ and QML sources without compiling the Windows application. The root CMake `update_translations` target requires the full app configuration; `QONTROLPANEL_CORE_TESTS_ONLY` does not create it. On Linux, run `lupdate` directly instead.

On Debian or Ubuntu, install the Qt 6 translation tools:

```sh
sudo apt install qt6-l10n-tools
```

Then, from the repository root:

```sh
/usr/lib/qt6/bin/lupdate src include qml -locations none -no-obsolete -ts i18n/QontrolPanel_*.ts
git diff -- i18n
```

For another Qt installation, use its Qt 6 `lupdate` executable. Prefer the same Qt version as CI when available to reduce tool-version differences in generated catalogs. Scan only the app directories shown above, excluding the dependency and build trees. This updates source messages and removes obsolete and vanished messages in `.ts` files; it does not translate new text or compile `.qm` files. Review additions, changes, and removals before committing.

## Run Locally

During development, the easiest path is to run from Qt Creator with the configured kit.

If running manually, close any already-running QontrolPanel instance first. The application enforces a single instance through a local server named `QontrolPanel`; starting another instance sends `show_panel` to the existing process and exits.

## Install and Deploy Runtime Files

```pwsh
cmake --install build --config Release
```

The install step copies the executable, Qt and QML dependencies, translations and the hidapi license supplied by vcpkg. If a custom hidapi package lacks a `copyright` file beside its CMake config, CMake warns you to include the license separately before redistribution.

For shared hidapi, CMake installs the DLL from `hidapi::winapi` or the standalone `hidapi::hidapi` library target. If the package exposes only an interface target, check whether you need to copy the DLL manually. CI and Release run `./tools/check_hidapi.ps1` after installation to reject a packaged `hidapi.dll` or an executable that imports it. Use a clean install directory when switching linkage because CMake leaves previously installed files in place.

Native acrylic and Mica use Windows APIs already provided by the operating system and do not require the Windows App Runtime.

By default, this project sets:

```cmake
CMAKE_INSTALL_PREFIX=${CMAKE_BINARY_DIR}/install
```

The installed app will normally be under:

```text
build/install/bin/QontrolPanel.exe
```

## Common Build Issues

### HeadsetControl submodule is missing

Run:

```pwsh
git submodule update --init --recursive
```

### hidapi package not found

Check that the [vcpkg install root](#install-dependencies) matches `VCPKG_INSTALLED_DIR` during [configuration](#configure). Start with a fresh build tree if CMake cached a different package.

### Qt package not found

Set `CMAKE_PREFIX_PATH` to the Qt MSVC kit, or configure from Qt Creator:

```pwsh
cmake -S . -B build `
  -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
  -DCMAKE_PREFIX_PATH=C:/Qt/6.12.1/msvc2022_64
```

### The app starts but immediately exits

Another QontrolPanel instance is probably running. Close the tray app or kill the existing process before launching the development build.

### Runtime cannot find Qt/QML dependencies

Run the install step. The project uses Qt deployment helpers during install; running directly from the raw build output may miss runtime files depending on the environment.

## CI Build

`ci.yml` validates pull requests targeting `main`, runs monthly, and supports manual validation. Pull requests that change only Markdown, `i18n_compiled/`, `.assets/`, the website, or `renovate.json` skip it. It runs build, tests, installation, packaging, and provenance checks, but uploads no artifacts. Test reports remain available in the workflow logs.

The Release workflow builds a candidate only when manually dispatched from `main`; main pushes and pull requests do not trigger release candidate builds. The candidate build:

1. Checks out the repository with submodules.
2. Verifies the exact recorded HeadsetControl revision and builds a disposable copy, leaving the submodule source untouched.
3. Extracts the app version from `CMakeLists.txt`.
4. Selects the Visual Studio 2026 generator, installs ATL for `v143`, checks out the recorded vcpkg revision, and installs packages into an isolated build directory.
5. Installs Qt.
6. Configures, builds, runs CTest, and installs Release.
7. Checks that dependency and translation sources did not change.
8. Produces ZIP and installer artifacts, plus provenance containing source/dependency revisions, versions, sizes, and SHA-256 digests.

Local builds use the checked-out submodule revision. The scheduled dependency-update workflow proposes a reviewed pin update and explicitly dispatches `ci.yml` on the dependency-update branch for validation without artifact uploads. Release candidates are built manually after merging the update.

After a successful candidate build, the run pauses at the `release` environment, which requires reviewer approval. Download the complete `release-assets` artifact, install the application, and test it. Then open the run, choose **Review deployments**, and approve `release`, or reject it to discard the candidate. Artifacts are retained for 30 days, subject to repository limits; start a new manual run for another candidate instead of rerunning an existing one. Candidate builds are serialized per ref, but approval waits do not block later builds.

Approval creates an annotated tag named after the CMake version at the candidate's exact source commit, with a `QontrolPanel <version>` message and a `Candidate-Run: <run ID>` line, and pushes only that tag. If an earlier attempt already pushed it, the job reuses the remote tag only when it is annotated, points directly to the same source commit, and contains exactly one matching `Candidate-Run` line; conflicting tags are rejected. The same run then downloads its own `release-assets` artifact, verifies provenance and file hashes, checks the tag's source and run again, and publishes without rebuilding. Pushing a tag manually does not start a release. If tagging or publication fails, re-run the failed jobs of that run; successful candidate builds are not repeated. WinGet publication and the Scoop update request follow successful release publication.

## Reliability tests

Full Windows validation must pass `nightlight_data`, `release_provenance`, `hidapi_install`, `tray_menu`, `qt_reliability`, and `settings_ui`. Run them in a signed-in desktop session because the native shortcut checks cannot register hotkeys from a non-interactive SSH session.

```pwsh
ctest --test-dir build -C Release --output-on-failure --no-tests=error
```

A hardware-independent subset can also be configured on Linux:

```sh
cmake -S . -B /tmp/qontrol-tests -DQONTROLPANEL_CORE_TESTS_ONLY=ON -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/qontrol-tests
ctest --test-dir /tmp/qontrol-tests --output-on-failure --no-tests=error
```

The portable suites require C++20 and Python 3.11 or newer. They cover Night Light data, release provenance and hidapi installation. The hidapi tests use mock CMake targets to check static and shared packages, missing license files and packages without a Windows-specific target. Qt Core/Qml/Network/Test development packages enable the logging, storage, model, cancellation, and worker-lifecycle tests as well. Windows release validation requires those Qt tests. These tests do not exercise real power actions or hardware.

With Qt Quick and Widgets available, `tray_menu` also tests the tray popup's light/dark palette, opposite app/system themes, returning to Auto, icon tinting and reuse, live action updates, submenu cleanup, and the actual QML tray bindings with value-only service fixtures. It runs offscreen without showing a tray icon or changing user preferences. Windows tray activation, dismissal, keyboard navigation, and placement on monitors with different scaling still require an installed-runtime smoke test.

Full Windows builds also run `settings_ui`. This suite loads the actual settings panes with native-service fixtures and locks an isolated INI preferences file. It checks rejected edits, retained bindings, successful retries, overlay-position selection, and ChatMix activation failures. It uses the offscreen Qt platform and does not change user preferences or device volumes.

The portable ZIP requires a compatible MSVC runtime. The installer checks the installed runtime against the actual bundled redistributable version and installs it when missing or older. Always install/deploy before launching `build/install/bin/QontrolPanel.exe` for manual testing.
