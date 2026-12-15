# Windows packaging

Contents:

| File | Purpose |
| --- | --- |
| `swprogrammer.rc` | Resource script: application icon, manifest and `VERSIONINFO` |
| `swprogrammer.exe.manifest` | Per-monitor v2 DPI awareness, Windows 10/11 compatibility, long paths, `asInvoker` |
| `installer.nsi` | Optional NSIS 3 installer script (per-user install, no UAC) |

## CMake integration

For `WIN32`, `cmake/SWPPlatform.cmake`:

- sets `WIN32_EXECUTABLE TRUE` (GUI subsystem, no console window);
- generates `swp_version.h` in the build directory from `PROJECT_VERSION`;
- adds `packaging/windows/swprogrammer.rc` as a target source when
  `resources/icons/appicon.ico` exists;
- adds include directories so the resource compiler resolves
  `resources/icons/appicon.ico` (project root) and
  `swprogrammer.exe.manifest` (`packaging/windows`).

The manifest declares `asInvoker`: SWProgrammer needs no elevation to open
serial ports. Qt 6 also configures DPI awareness in code; the manifest makes the
behaviour explicit for the shell.

## Building and packaging

`scripts/package-windows.ps1` builds, stages, deploys Qt and packages:

```powershell
# From a shell with the MSVC environment loaded (Native Tools prompt or
# ilammy/msvc-dev-cmd in CI). Qt prefix defaults to QT_ROOT_DIR/QT_ROOT/QTDIR.
./scripts/package-windows.ps1 -QtPrefix "C:\Qt\6.8.3\msvc2022_64"

# Skip the build and package an existing build directory
./scripts/package-windows.ps1 -BuildDir build\ci -SkipBuild -QtPrefix $env:QT_ROOT_DIR -NoInstaller
```

Steps:

1. Configure/build Release with Ninja (or the default CMake generator).
2. `cmake --install` into `<build-dir>\stage`: `bin\swprogrammer.exe`,
   `share\doc\SWProgrammer\{README.md,LICENSE,docs,examples}`.
3. `windeployqt --compiler-runtime --qmldir src\qml --dir stage\bin
   stage\bin\swprogrammer.exe`: copies Qt DLLs, platform plugin, QML imports and
   the MSVC runtime next to the executable.
4. `Compress-Archive` to `dist\windows\SWProgrammer-<version>-Windows-<arch>.zip`.
5. When `makensis` is on `PATH`, builds
   `SWProgrammer-<version>-Windows-<arch>-setup.exe` from `installer.nsi`.
6. Writes `SHA256SUMS`.

The NSIS installer is per-user (`%LOCALAPPDATA%\Programs\SWProgrammer`),
requires no administrator rights, creates Start Menu shortcuts, optionally
creates a desktop shortcut (component), registers an uninstaller under `HKCU`,
and keeps `%APPDATA%` settings/history on uninstall.

### Installing NSIS locally / in CI

- Windows: `choco install nsis` or the NSIS 3 installer; ensure `makensis` is on
  `PATH`.
- The script warns and continues without an installer if `makensis` is absent.
- CPack on Windows only configures a `ZIP` generator for the raw install tree;
  it does not run `windeployqt`, so the script-produced ZIP/installer is the
  supported artifact (the CPack ZIP is not a standalone runtime bundle).

### Code signing

The script does not sign. Sign the built executable and installer after
packaging, for example:

```powershell
signtool sign /fd SHA256 /tr http://timestamp.digicert.com /td SHA256 `
  /f C:\secure\swprogrammer.pfx /p $env:SWP_CERT_PASS `
  dist\windows\SWProgrammer-0.1.0-Windows-x86_64-setup.exe
```

Supply certificates only through CI secrets or a hardware token; never commit
them. Sign the ZIP's executable too (or rebuild the ZIP after signing the
staged exe) if users will download the ZIP directly.

## Capabilities

- Windows desktop builds support serial UART (`COMx`), UF2 volumes (drive
  letter), OpenOCD (`openocd.exe` on `PATH` or configured in Settings) and the
  simulator.
- USB-UART adapters generally need the vendor driver (CH340, CP210x, FTDI);
  Windows 10/11 ships many of them via Windows Update. No admin rights are
  required to use an installed COM port.
- Qt's `windeployqt` deploys the MSVC runtime with `--compiler-runtime`; this
  avoids requiring a separate VC++ redistributable install on clean machines.

## Verification status

Windows packaging is **configured but not verified** in the development
environment (no Windows host and no Qt for Windows kit). The CMake branch,
resource script, manifest, PowerShell script and NSIS script are reviewed
statically; CI builds and packages Windows with Qt 6.8.3 + MSVC 2022 once the
workflow runs. Treat first-run Windows results as expected behavior to confirm.
