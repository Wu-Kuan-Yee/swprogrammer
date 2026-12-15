# iOS / iPadOS packaging

These files are used when configuring with a Qt for iOS kit (`IOS` is true):

- `Info.plist` — custom bundle metadata template, referenced by
  `MACOSX_BUNDLE_INFO_PLIST` in `cmake/SWPPlatform.cmake`.
- `LaunchScreen.storyboard` — launch screen, referenced by
  `QT_IOS_LAUNCH_SCREEN`.
- `Assets.xcassets/AppIcon.appiconset/` — Xcode asset catalog app icon set
  (copied from `resources/icons/ios/AppIcon.appiconset/`).
- `ExportOptions.plist` — template for `xcodebuild -exportArchive`; placeholders
  are filled from environment variables by `scripts/build-ios.sh`.

## How Qt 6.8+/6.12 consumes these

Qt's iOS finalizer (`_qt_internal_finalize_ios_app`) runs before
`qt_finalize_executable` completes:

1. `QT_IOS_LAUNCH_SCREEN` is validated (absolute path), added to the bundle as a
   resource, and its base name becomes `UILaunchStoryboardName`.
2. `MACOSX_BUNDLE_INFO_PLIST` is copied with `@ONLY`, replacing
   `@qt_ios_launch_screen_plist_entry@` with that storyboard name.
3. CMake then expands `${MACOSX_BUNDLE_*}` placeholders from the target
   properties set in `cmake/SWPPlatform.cmake` and `src/CMakeLists.txt`.
4. `Assets.xcassets` is added as a target source with
   `MACOSX_PACKAGE_LOCATION Resources`; Xcode's `actool` compiles it and
   `XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME=AppIcon` selects the icon
   set. No `CFBundleIconFile` is needed for iOS.

## App identity

| Property | Value |
| --- | --- |
| Bundle identifier | `io.swprogrammer.app` (`SWP_APP_ID`) |
| Display name | `SWProgrammer` (`SWP_APP_NAME`) |
| Version / build | `PROJECT_VERSION` (`0.1.0`) |
| Device family | iPhone + iPad (`TARGETED_DEVICE_FAMILY=1,2`) |
| Minimum iOS | Qt's default (Qt 6.8 → iOS 16; Qt 6.12 → iOS 18); raise with `--deployment-target` / `CMAKE_OSX_DEPLOYMENT_TARGET` |
| Orientations | iPhone: portrait, landscape left/right; iPad: all four |
| File sharing | `UIFileSharingEnabled` + `LSSupportsOpeningDocumentsInPlace` for firmware import |
| Encryption | `ITSAppUsesNonExemptEncryption=false` (update if networking/crypto is added) |

## Building

`scripts/build-ios.sh` supports three modes:

```sh
# 1. Unsigned device archive — CI and compile/link/asset-catalog verification.
#    No Apple Developer account is needed; no IPA is produced.
scripts/build-ios.sh --mode unsigned --qt-prefix "$IOS_QT_ROOT"

# 2. Signed archive + IPA export (requires an Apple Developer team).
scripts/build-ios.sh --mode ipa --qt-prefix "$IOS_QT_ROOT" \
    --team-id TEAMID1234 --export-method release-testing \
    --allow-provisioning-updates

# 3. Simulator .app (Qt simulator libraries are x86_64; on Apple Silicon this
#    may require Rosetta and the universal iOS platform component).
scripts/build-ios.sh --mode simulator --qt-prefix "$IOS_QT_ROOT"
```

The script configures with the Xcode generator, runs `xcodebuild build` before
`xcodebuild archive` (a workaround for CMake's iOS archive issue documented by
Qt), and writes artifacts to `dist/ios/`:

- `SWProgrammer-<version>-iOS-unsigned.xcarchive.zip`
- `SWProgrammer-<version>-iOS.ipa`
- `SWProgrammer-<version>-iOS-simulator.zip`
- `SHA256SUMS`

### Signing and export options

Automatic signing uses the Xcode account signed in on the build machine. For
manual signing, supply a complete ExportOptions plist with a
`provisioningProfiles` dictionary and any needed `IOS_XCODE_EXTRA_ARGS`:

```sh
IOS_EXPORT_OPTIONS=/secure/ExportOptions.plist \
IOS_XCODE_EXTRA_ARGS="CODE_SIGN_STYLE=Manual PROVISIONING_PROFILE_SPECIFIER=SWProgrammer" \
scripts/build-ios.sh --mode ipa --qt-prefix "$IOS_QT_ROOT" --team-id TEAMID1234
```

`--export-method` accepts the current Xcode values (`debugging`,
`release-testing`, `app-store-connect`, `enterprise`, `developer-id`); older
Xcode releases may expect the legacy names (`development`, `ad-hoc`,
`app-store`). No signing secrets or team IDs are stored in the repository.
Upload/notarization for TestFlight/App Store is performed with Xcode or
Transporter after the IPA is exported.

## What was validated here

Without a Qt for iOS kit, the following were checked directly on macOS:

- `plutil -lint packaging/ios/Info.plist` and `ExportOptions.plist`: valid.
- `xcrun ibtool --compile` on `LaunchScreen.storyboard`: compiles cleanly.
- The CMake integration (plist copy + placeholder substitution + launch screen
  + asset catalog wiring) follows the Qt 6.12 `QtPublicAppleHelpers.cmake`
  implementation and the Qt iOS documentation.

The archive/IPA/simulator build itself is **not yet verified**; CI builds an
unsigned archive with Qt 6.8.3 (see `.github/workflows/mobile.yml`). Qt 6.8
supports iOS 16+ with Xcode 15+; Qt 6.12 supports iOS 18+ with Xcode 16+.

## Capabilities and limitations

- iOS/iPadOS builds provide the **simulator** and **firmware inspection** only.
- No serial/UART access, no UF2 volume access and no OpenOCD process spawning:
  apps are sandboxed and cannot open USB serial devices or mount volumes.
- Firmware files are imported through the system document picker / Files app;
  history and settings are stored in the app sandbox.
- On Apple Silicon Macs, Qt's x86_64 simulator libraries require Rosetta and,
  with Xcode 26+, manually installing the universal iOS platform component
  (`xcodebuild -downloadPlatform iOS -architectureVariant universal`).
