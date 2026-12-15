# Android packaging

This directory is the Qt **Android package-source overlay** referenced by
`QT_ANDROID_PACKAGE_SOURCE_DIR` in `cmake/SWPPlatform.cmake`. androiddeployqt
copies Qt's own Android template first and then overlays the files from this
directory; it also rewrites the manifest placeholders (app name, version, icon,
library name, package name) and generates `res/values/libs.xml` and Gradle
metadata. Do not add `res/xml/qtprovider_paths.xml` here: Qt 6.12 ships its own
copy and a duplicate fails the Gradle build.

## Contents

| Path | Notes |
| --- | --- |
| `AndroidManifest.xml` | Based on the Qt 6.12 template, with explicit hardware features and no permissions |
| `res/values/strings.xml` | `app_name` = `SWProgrammer` |
| `res/values/ic_launcher_background.xml` | Adaptive-icon background (`#101823`) |
| `res/mipmap-*/ic_launcher*.png` | Launcher, round and foreground icons (copied from `resources/icons/android/`) |
| `res/mipmap-anydpi-v26/ic_launcher*.xml` | Adaptive-icon wiring |

## Manifest decisions

- **Package / version / label / icon** come from Qt target properties set in
  `cmake/SWPPlatform.cmake`: `QT_ANDROID_PACKAGE_NAME` (`io.swprogrammer.app`),
  `QT_ANDROID_VERSION_NAME` (`PROJECT_VERSION`), `QT_ANDROID_VERSION_CODE`
  (`100` for `0.1.0`), `QT_ANDROID_APP_NAME` (`SWProgrammer`) and
  `QT_ANDROID_APP_ICON` (`@mipmap/ic_launcher`). The manifest keeps Qt's
  placeholder markers so these values are substituted at deploy time.
- **Permissions: none.** The Qt `<!-- %%INSERT_PERMISSIONS -->` and
  `<!-- %%INSERT_FEATURES -->` placeholder comments were deliberately removed.
  With them present, androiddeployqt injects `INTERNET`,
  `ACCESS_NETWORK_STATE` and `WRITE_EXTERNAL_STORAGE` from Qt module metadata.
  Firmware files are opened via the Android Storage Access Framework (Qt's file
  dialog/document picker), which needs no storage permission.
  The generated `AndroidManifest.xml` therefore contains no `uses-permission`
  entries. The final APK merged by Gradle does contain one app-scoped signature
  permission added automatically by AndroidX/AGP,
  `io.swprogrammer.app.DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION`; it grants
  nothing outside the app and is not a platform permission. `build-android.sh`
  treats permissions outside the app namespace as unexpected.
- **Hardware features** are declared explicitly:
  `android.hardware.usb.host` (not required),
  `android.hardware.touchscreen` (not required) and OpenGL ES 2.0 (required by
  Qt Quick).
- **Comments must not contain `--`.** XML forbids double hyphens inside
  comments; androiddeployqt parses the generated manifest with a strict XML
  reader and fails on them. If you edit the file, keep comments free of `--`
  (and do not paste placeholder markers into comments).
- `android:allowBackup="false"`, `android:screenOrientation="unspecified"` and
  Qt's `configChanges` list are kept so rotation and locale changes do not
  recreate the activity.

## Building

```sh
# debug APK (debug-signed by Gradle)
scripts/build-android.sh --debug --qt-prefix "$ANDROID_QT_ROOT"

# release APK (unsigned unless QT_ANDROID_KEYSTORE_* is set)
scripts/build-android.sh --release --qt-prefix "$ANDROID_QT_ROOT"

# App Bundle
scripts/build-android.sh --release --aab --qt-prefix "$ANDROID_QT_ROOT"
```

Required environment: `ANDROID_SDK_ROOT` (or `ANDROID_HOME`),
`ANDROID_NDK_ROOT` (or `ANDROID_NDK_HOME`), `JAVA_HOME`, and a Qt for Android
kit prefix (`--qt-prefix` or `ANDROID_QT_ROOT`/`QT_ROOT`). Qt 6.12 expects JDK 21,
NDK r30, Gradle 9.x and API 36; Qt 6.8 expects JDK 17, NDK 26.1.10909125 and
API 35. `QT_HOST_PATH` (or `--host-qt`) is passed through when the kit needs a
separate host Qt; it also supplies host `lrelease`, which embeds the 31
translation catalogs even though the Android kit does not ship LinguistTools.

Artifacts are copied to `dist/android/` as
`SWProgrammer-<version>-Android-<abi>-<debug|release>[-unsigned].apk` (or
`.aab`) with a `SHA256SUMS` file. Release signing uses the standard Qt
variables and is never stored in the repository:

```sh
QT_ANDROID_KEYSTORE_PATH=/secure/release.jks \
QT_ANDROID_KEYSTORE_ALIAS=swprogrammer \
QT_ANDROID_KEYSTORE_STORE_PASS=... \
QT_ANDROID_KEYSTORE_KEY_PASS=... \
scripts/build-android.sh --release --qt-prefix "$ANDROID_QT_ROOT"
```

`KEY_PASS` may be omitted when it matches `STORE_PASS`. Without keystore
variables a release build is **unsigned** and must be signed with `apksigner`
before distribution.

## Capabilities and limitations

- Verified local build (Qt 6.12.1 `android_arm64_v8a`, release, unsigned): the
  kit has **no Qt SerialPort**; the Android package therefore ships the
  simulator and firmware inspection only. `scripts/build-android.sh --release`
  was exercised end-to-end against that kit; the resulting APK is 69.8 MB
  (66.6 MiB) with the 31 embedded translation catalogs (68.7 MB before
  translations; Qt Quick libraries dominate) and `aapt2 dump badging` reports package
  `io.swprogrammer.app`, versionCode 100, minSdk 28, targetSdk 37,
  compileSdk 36, arm64-v8a.
- Qt SerialPort on Android can only open `/dev` nodes; it cannot reach USB-OTG
  serial adapters, which require the Android USB Host API (not implemented).
  Even with a Qt kit that includes SerialPort, USB-UART flashing is not
  available on Android today.
- UF2 volumes cannot be mounted by an app, and OpenOCD cannot be spawned, so
  those backends are unavailable on Android.
- Firmware import uses the system document picker; history/settings live in
  app-private storage.
- The manifest declares `android.hardware.usb.host` as optional for future
  USB-host work; no USB permission is requested.

## Troubleshooting

- `Error in .../AndroidManifest.xml: Expected '>', but got ' '` → a comment in
  `AndroidManifest.xml` contains `--`; remove it and re-run.
- `Gradle build failed` with cache permission errors → set `GRADLE_USER_HOME` to
  a writable directory.
- MOC/include failures mentioning relative paths when the build directory is
  under a symlinked path → use a real (non-symlink) build directory.
- Build output: `build/android/src/android-build/swprogrammer.apk`; the raw
  Gradle outputs remain under `build/android/src/android-build/build/outputs/`.
