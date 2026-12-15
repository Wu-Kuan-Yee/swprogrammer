# SWProgrammer packaging assets

This directory holds the platform-specific packaging metadata and templates used
by `cmake/SWPPlatform.cmake`, `cmake/SWPInstall.cmake`, `scripts/` and the
GitHub Actions workflows. The build and packaging instructions live in
[docs/packaging.md](../docs/packaging.md); the support matrix and capability
differences live in [docs/platform-support.md](../docs/platform-support.md).

## Layout

| Path | Purpose |
| --- | --- |
| `android/` | Android package-source overlay: custom `AndroidManifest.xml`, `res/values/strings.xml` and launcher icons |
| `ios/` | iOS/iPadOS `Info.plist`, `LaunchScreen.storyboard`, `Assets.xcassets` (AppIcon set) and `ExportOptions.plist` template |
| `macos/` | macOS `Info.plist` template and optional entitlements sample |
| `windows/` | Windows resource script (icon, manifest, `VERSIONINFO`), application manifest and NSIS installer script |
| `linux/` | Freedesktop desktop entry, AppStream metainfo and Linux packaging notes |
| `web/` | WebAssembly HTML shell, PWA manifest, icons and local development server |
| `harmony/` | HarmonyOS NEXT (Qt 6.12) packaging notes and signing environment example |

## Application identity and versioning

- Application ID: `io.swprogrammer.app` (`SWP_APP_ID`).
- Display name: `SWProgrammer` (`SWP_APP_NAME`).
- Version: `PROJECT_VERSION` in the root `CMakeLists.txt` (currently `0.1.0`);
  numeric platform versions derive from it (`0.1.0` → `100` for Android
  `versionCode` and HarmonyOS `versionCode`).
- Desktop file / AppStream / icon ID on Linux: `io.swprogrammer.SWProgrammer`
  (matching `QGuiApplication::setDesktopFileName()` in `src/main.cpp`).

Override any of these from the command line, for example
`-DSWP_APP_ID=io.example.swprogrammer`, or via the matching `SWP_*` options
documented in `docs/packaging.md`.

## Icon assets

All icon bitmaps are generated from `resources/icons/appicon.svg` by
`scripts/generate-icons.py` and live under `resources/icons/`:

- `resources/icons/appicon.ico` → embedded by `packaging/windows/swprogrammer.rc`
- `resources/icons/appicon.icns` → copied into the macOS bundle by CMake
- `resources/icons/linux/swprogrammer-*.png` + `appicon.svg` → installed into hicolor by `cmake/SWPInstall.cmake`
- `resources/icons/android/**` → copied into `packaging/android/res/` (Qt package-source overlay)
- `resources/icons/ios/AppIcon.appiconset/**` → copied into `packaging/ios/Assets.xcassets/AppIcon.appiconset/`
- `resources/icons/harmony/icon.png` → HarmonyOS application icon via `QT_HARMONYOS_APP_ICON`
- `resources/icons/appicon-*.png` → runtime window icon and WebAssembly/PWA icons

The Android and iOS copies in `packaging/` are generated artifacts kept in sync
with `resources/icons/` so Qt's package-source overlay and Xcode asset catalog
have the layouts they expect. Regenerate icons with
`python3 scripts/generate-icons.py` and re-copy if the artwork changes.

## Secrets

No signing certificates, keystores, provisioning profiles, team IDs or
passwords are stored in this repository. Signing material is supplied at build
time through environment variables or files outside the repository; see each
platform README and `docs/packaging.md`. Packaging artifacts (`dist/`, `*.apk`,
`*.ipa`, `*.hap`, `*.dmg`, `*.deb`, …) are ignored by `.gitignore`.

## Status

The macOS desktop build/test/package path (`scripts/build-desktop.sh`,
`scripts/package-macos.sh`), the Android release (unsigned) APK build
(`scripts/build-android.sh`), and static checks of every CMake platform branch
were exercised on the development host; see
[docs/packaging.md](../docs/packaging.md#verification-record) for exactly what
was verified and what remains CI-/release-engineering work.
