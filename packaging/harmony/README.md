# HarmonyOS NEXT packaging (Qt 6.12, technology preview)

Qt 6.12 supports HarmonyOS NEXT as a **technology preview** on Linux hosts.
Applications are packaged as HarmonyOS Ability Packages (`.hap`) by
`harmonydeployqt`, which is invoked automatically by Qt's CMake finalizer and
by `scripts/build-harmony.sh`.

This directory contains the environment example and documents the packaging
contract. Unlike Android and iOS, Qt 6.12's `harmonydeployqt` does **not**
overlay a custom package directory onto its template: `QT_HARMONYOS_PACKAGE_SOURCE_DIR`
replaces the template entirely. SWProgrammer therefore uses the template
installed with Qt and customises it through the documented `QT_HARMONYOS_*`
target properties, which is the supported path for Qt 6.12.

## What Qt 6.12 generates

The Qt for HarmonyOS kit installs a DevEco Studio project template under
`share/qt6/src/harmonyos/templates/` (`AppScope/`, `entry/`, `build-profile.json5`,
`hvigorfile.ts`, `oh-package.json5`, …). When the app is built:

1. Qt's HarmonyOS finalizer writes `<build>/src/swprogrammer-harmony-deployment-settings.json`.
2. `harmonydeployqt` copies the template into
   `<build>/src/harmonyos-build-swprogrammer/` and rewrites:
   - `AppScope/app.json5` — `bundleName`, `vendor`, `versionName`, `versionCode`,
     `label`, `icon`
   - `entry/src/main/module.json5` — description, device types, ability
     orientation, launcher icon, requested permissions
   - `entry/src/main/ets/common/QtAppConstants.ets` — `APP_LIBRARY_NAME`
     (`libswprogrammer.so`)
   - `build-profile.json5` — `compatibleSdkVersion` and optional target/compile
     SDK versions
   - copies `libswprogrammer.so`, `libqohos.so`, Qt libraries, QML modules and
     plugins into `entry/libs/<arch>/` and `entry/src/main/resources/`
3. With `hvigorw` available, it runs hvigor, producing
   `entry/build/default/outputs/default/entry-default-unsigned.hap` (and
   `entry-default-signed.hap` when signing is configured).

## Target properties set by `cmake/SWPPlatform.cmake`

| Property | Value (defaults) |
| --- | --- |
| `QT_HARMONYOS_APP_NAME` | `SWProgrammer` (`SWP_APP_NAME`) |
| `QT_HARMONYOS_APP_BUNDLE_NAME` | `io.swprogrammer.app` (`SWP_APP_ID`) |
| `QT_HARMONYOS_APP_LABEL` | `SWProgrammer` |
| `QT_HARMONYOS_APP_VENDOR` | `SWProgrammer contributors` |
| `QT_HARMONYOS_APP_VERSION_NAME` | `PROJECT_VERSION` (`0.1.0`) |
| `QT_HARMONYOS_APP_VERSION_CODE` | `SWP_HARMONYOS_VERSION_CODE` (default `100`) |
| `QT_HARMONYOS_APP_ICON` | `resources/icons/harmony/icon.png` |
| `QT_HARMONYOS_MODULE_DESCRIPTION` | `Firmware flashing utility for microcontrollers and bootloaders` |
| `QT_HARMONYOS_MODULE_DEVICE_TYPES` | `phone;tablet;2in1` |
| `QT_HARMONYOS_ABILITY_ORIENTATION` | `auto_rotation` |
| `QT_HARMONYOS_TARGET_ARCHS` | `SWP_HARMONYOS_TARGET_ARCHS` or the kit's `OHOS_ARCH` |
| `QT_HARMONYOS_PACKAGE_SOURCE_DIR` | unset (Qt's installed template) |
| `QT_HARMONYOS_COMPATIBLE_SDK_VERSION` | unset (template default, currently `6.1.0(23)`) |
| `QT_HARMONYOS_TARGET_SDK_VERSION` / `QT_HARMONYOS_COMPILE_SDK_VERSION` | unset |
| `QT_HARMONYOS_EXTRA_LIBS` / `QT_HARMONYOS_EXTRA_PLUGINS` | handled by Qt automatically |

`harmonydeployqt` copies a file-path icon into `AppScope/resources/base/media/`
and `entry/src/main/resources/base/media/` and rewrites the template's
`$media:layered_image` references to `$media:icon`. The icon must be a PNG;
`resources/icons/harmony/icon.png` is a 512 px opaque full-bleed image.

No HarmonyOS permissions are requested: firmware import uses the system file
picker and the app needs no network, storage, camera or USB permission.

### Custom package template

If a project genuinely needs to change template files (custom ability, extra
resources, different layout), copy the installed Qt template to a directory
outside the repository, modify it, and configure with
`-DSWP_HARMONYOS_PACKAGE_SOURCE_DIR=/path/to/my-template`. The directory must
be a complete template: `harmonydeployqt` expects
`entry/src/main/module.json5`, `AppScope/app.json5`, `entry/src/main/ets/common/QtAppConstants.ets`,
`build-profile.json5` and `entry/build-profile.json5` with the
`%%INSERT_*%%`/`/* %%...%% */` sentinels intact. `packaging/harmony/` does not
duplicate Qt's template because of that replacement semantics.

## Building

Prerequisites (see `harmony.env.example`):

- Linux host (the Qt for HarmonyOS toolchain is developed and tested on Linux)
- Qt 6.12 for HarmonyOS kit (`--qt-prefix`, e.g. `.../6.12.1/harmonyos_arm64_v8a`)
- Host Qt with host tools such as `harmonydeployqt` and `lrelease` (`--host-qt` /
  `QT_HOST_PATH`; passed to CMake so the 31 translation catalogs are embedded)
- OpenHarmony SDK (`OHOS_SDK_ROOT`)
- `hvigorw` from the DevEco/OpenHarmony command-line tools (`--hvigor` /
  `QT_HARMONYOS_HVIGOR` / `HARMONYOS_HVIGOR` / on `PATH`)
- JDK (`JAVA_HOME`) for hvigor and the signing tools
- Optional: DevEco Studio to run/debug the generated project, and `hdc` for
  `--install`

```sh
scripts/build-harmony.sh \
  --qt-prefix "$HARMONYOS_QT_ROOT" \
  --host-qt "$QT_HOST_PATH" \
  --arch arm64-v8a \
  --release

# Generate the DevEco Studio project without invoking hvigor
scripts/build-harmony.sh --qt-prefix "$HARMONYOS_QT_ROOT" --host-qt "$QT_HOST_PATH" --project-only
```

The script configures with the HarmonyOS kit, builds `swprogrammer`
(`libswprogrammer.so`), runs `harmonydeployqt` with `--release`/`--hvigor`/
`--no-build` as appropriate, verifies the generated `app.json5`,
`module.json5`, `QtAppConstants.ets`, `build-profile.json5` and icon placement,
then copies the HAP to `dist/harmony/` as
`SWProgrammer-<version>-HarmonyOS-<arch>-<signed|unsigned>.hap` with
`SHA256SUMS`.

Qt also creates the CMake target `swprogrammer_make_hap` (and the global
`all_tests_make_hap` for tests). `cmake --build <build> --target
swprogrammer_make_hap` runs harmonydeployqt without `--release`; use
`scripts/build-harmony.sh` when you need release mode, project-only output or
signing validation.

## Signing

Signing is configured exclusively through environment variables consumed by
`harmonydeployqt`; the script validates completeness and never prints or writes
values (see `harmony.env.example`):

```sh
export QT_HARMONYOS_SIGNING_CERT_PATH=/secure/swprogrammer.cer
export QT_HARMONYOS_SIGNING_PROFILE=/secure/swprogrammer.p7b
export QT_HARMONYOS_SIGNING_STORE_FILE=/secure/swprogrammer.p12
export QT_HARMONYOS_SIGNING_KEY_ALIAS=swprogrammer
# either hvigor-encrypted passwords:
# export QT_HARMONYOS_SIGNING_KEY_PASSWORD=...
# export QT_HARMONYOS_SIGNING_STORE_PASSWORD=...
# or plain passwords (SDK hap-sign-tool path):
export QT_HARMONYOS_SIGNING_PLAIN_KEY_PASSWORD=...
export QT_HARMONYOS_SIGNING_PLAIN_STORE_PASSWORD=...
# optional: QT_HARMONYOS_SIGNING_ALG (default SHA256withECDSA),
#           QT_HARMONYOS_HAP_SIGN_TOOL, QT_HARMONYOS_JAVA
scripts/build-harmony.sh --qt-prefix "$HARMONYOS_QT_ROOT" --host-qt "$QT_HOST_PATH" --release --require-sign
```

Without any signing variables, the HAP is left unsigned. Passwords are never
passed on the command line.

## CI

`.github/workflows/harmonyos.yml` runs only on a **self-hosted Linux runner**
labeled `harmonyos` (standard GitHub-hosted runners do not have Qt for
HarmonyOS, the OpenHarmony SDK or hvigor). It supports `workflow_dispatch` with
build type, architecture, project-only and signing toggles; signing files are
materialized from `HARMONYOS_SIGNING_*` secrets into `$RUNNER_TEMP` and removed
afterwards.

## Status and limitations

- **Not built in the development environment**: no HarmonyOS SDK, hvigor or Qt
  for HarmonyOS kit was installed, so the HAP build, signing flow and generated
  project are **unverified by execution** here. The CMake target properties,
  deployment flow and generated-file expectations were derived from the
  installed Qt 6.12 `harmonydeployqt`/`Qt6HarmonyOSMacros.cmake` implementation
  and the Qt 6.12 documentation.
- The generated-project checks in `build-harmony.sh` are designed to catch
  bundle-name, icon, library-name and ABI mismatches as soon as a real kit is
  available.
- Capabilities on HarmonyOS are expected to match other mobile platforms: the
  simulator and firmware inspection work; serial/UART, UF2 volumes and OpenOCD
  are unavailable in the sandboxed app environment.
- Qt for HarmonyOS is a technology preview; property names and template layout
  may change in future Qt releases. Re-check against the installed Qt
  `Qt6HarmonyOSMacros.cmake` and `harmonydeployqt --help` when upgrading.
