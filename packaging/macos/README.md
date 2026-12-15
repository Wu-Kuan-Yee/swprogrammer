# macOS packaging

Contents:

- `Info.plist` — custom bundle metadata template referenced by
  `MACOSX_BUNDLE_INFO_PLIST`; adds `NSHighResolutionCapable`,
  `LSApplicationCategoryType=public.app-category.developer-tools`,
  `LSMinimumSystemVersion` and `NSHumanReadableCopyright`, while keeping the
  standard `${MACOSX_BUNDLE_*}` placeholders.
- `SWProgrammer.entitlements` — optional hardened-runtime entitlements sample
  (App Sandbox off; no serial entitlement needed for a non-sandboxed app). Pass
  it with `--entitlements` to `scripts/package-macos.sh` only when you need it.

## Bundle metadata

Set by `src/CMakeLists.txt` and `cmake/SWPPlatform.cmake`:

| Property | Value |
| --- | --- |
| Bundle identifier | `io.swprogrammer.app` (`SWP_APP_ID`) |
| Bundle name / display name | `SWProgrammer` |
| Version | `PROJECT_VERSION` (`0.1.0`) |
| Icon | `appicon.icns` (`resources/icons/appicon.icns`, copied into `Contents/Resources`) |
| Category | `public.app-category.developer-tools` |
| High resolution | `NSHighResolutionCapable=true` |
| Minimum macOS | Auto-detected (see below) |

### Minimum macOS version auto-detection

`qt_add_executable` does not set a deployment target; CMake would otherwise use
the build host's macOS version. `cmake/SWPPlatform.cmake` therefore sets
`CMAKE_OSX_DEPLOYMENT_TARGET` when the user has not set it:

1. Start from Qt's documented minimum for the installed Qt release
   (Qt 6.8 → `12.0`, Qt 6.12 → `14.4`).
2. Raise it to the highest minimum macOS version recorded in the linked Qt
   binaries (`otool -l` `minos`). This matters for package-manager Qt builds
   whose modules are compiled for a newer deployment target than Qt's official
   minimum (for example Homebrew's `qtdeclarative` on a newer macOS host):
   linking against a lower target would emit linker warnings and the app would
   not actually run on the claimed minimum.
3. `LSMinimumSystemVersion` in `Info.plist` uses the resulting value.

Override with `-DCMAKE_OSX_DEPLOYMENT_TARGET=<ver>` (or
`scripts/package-macos.sh --deployment-target <ver>`). Official Qt builds
report Qt's minimum, so the floor value is kept.

## Packaging

```sh
scripts/package-macos.sh
# optional: Developer ID signing + entitlements
scripts/package-macos.sh \
    --identity "Developer ID Application: Example (TEAMID)" \
    --entitlements packaging/macos/SWProgrammer.entitlements
# ZIP only (e.g. sandboxed session without hdiutil access)
scripts/package-macos.sh --no-dmg
```

Steps performed by the script:

1. Configure/build Release (`SWP_BUILD_TESTS=OFF`) with Ninja.
2. Run `macdeployqt` with `-qmldir=src/qml -always-overwrite`, copying Qt
   frameworks, plugins and QML imports into `swprogrammer.app`. Additional
   `-libpath` directories are derived from the Qt prefix so optional plugin
   dependencies can be resolved.
3. `cmake --install` into a staging tree, which adds `README.md`, `LICENSE`,
   `docs/*.md` and example firmware to `swprogrammer.app/Contents/Resources/doc`.
4. Codesign the staged bundle (ad-hoc `-` by default; Developer ID with
   `--identity`; `--no-codesign` to skip). Signing happens after docs are added
   so the bundle seal stays valid.
5. Verify the signature with `codesign --verify --deep --strict`, check that the
   main executable has no build-host Qt paths (`otool -L`), and check that QML
   imports were deployed.
6. Create `SWProgrammer-<version>-macOS-<arch>.zip` with `ditto` and
   `SWProgrammer-<version>-macOS-<arch>.dmg` with `hdiutil` (UDZO + Applications
   symlink), then `SHA256SUMS`.

Artifacts land in `dist/macos/` by default.

### Signing, hardened runtime and notarization

- Default: ad-hoc signing (`codesign --sign -`), sufficient to run locally on
  Apple Silicon but not for distribution.
- Distribution: pass a `Developer ID Application: ...` identity; the script
  signs with the hardened runtime (`--options runtime`) and can add a secure
  timestamp (`MACOS_TIMESTAMP=1`, requires network).
- App Sandbox is intentionally **not** enabled. A sandboxed serial app needs
  `com.apple.security.device.serial` plus user-selected file entitlements; see
  `SWProgrammer.entitlements` for a starting point. Teams shipping through the
  Mac App Store must test those entitlements and the QML file-picker flow.
- Notarization is deliberately manual (credentials are not stored in the
  repository):

  ```sh
  xcrun notarytool submit dist/macos/SWProgrammer-0.1.0-macOS-arm64.zip \
      --keychain-profile "SWP-Notary" --wait
  xcrun stapler staple dist/macos/SWProgrammer-0.1.0-macOS-arm64.dmg
  ```

  Store the notary profile in the login keychain (`xcrun notarytool
  store-credentials SWP-Notary --apple-id ... --team-id ... --password ...`)
  or CI secrets; never commit it.

### Homebrew / package-manager Qt caveats

- Homebrew's Qt installs all optional QML addons into a shared
  `share/qt/qml/QtQuick` directory. Because the app imports `QtQuick`,
  macdeployqt copies the whole directory, including unused modules (Qt3D, Pdf,
  VirtualKeyboard, Timeline, …), and logs rpath errors for addons whose
  frameworks live outside the per-module lib directories. These are
  package-manager artifacts; official Qt base installs do not ship those QML
  modules, so the warnings do not occur there. The script reports the count and
  writes the full log to `<build-dir>/macdeployqt.log`.
- Homebrew modules can have inconsistent deployment targets; the auto-detection
  above keeps the bundle metadata truthful and avoids linker warnings.
- The deployed bundle is large because Qt Quick frameworks and QML modules are
  included. Official Qt builds produce a smaller bundle with only the required
  modules.

## Verification status

Verified locally on macOS arm64 with Qt 6.12.1: configure/build, `Info.plist`
substitution, `appicon.icns` copy, `cmake --install`, `macdeployqt` deployment,
codesign verification, host-path check, ZIP and CPack TGZ creation, and launching
the staged/deployed bundle (the app stayed running with the Cocoa platform
plugin). DMG creation
uses `hdiutil`, which could not create disk images in the sandboxed verification
session; the DMG path is implemented and targeted by CI, but is **not yet
verified**. See `docs/packaging.md#verification-record`.
