# Linux / BSD desktop packaging

Contents:

- `io.swprogrammer.SWProgrammer.desktop` — Freedesktop desktop entry.
- `io.swprogrammer.SWProgrammer.metainfo.xml` — AppStream metainfo (validated
  against the AppStream 1.0 metadata rules: approved `metadata_license` MIT,
  launchable desktop ID, developer, categories, release entry).

`cmake/SWPInstall.cmake` installs these (on Unix desktop builds) plus:

| Installed path | Source |
| --- | --- |
| `bin/swprogrammer` | executable (installed by `src/CMakeLists.txt`) |
| `share/applications/io.swprogrammer.SWProgrammer.desktop` | `packaging/linux/` |
| `share/metainfo/io.swprogrammer.SWProgrammer.metainfo.xml` | `packaging/linux/` |
| `share/icons/hicolor/<16..512>x<size>/apps/io.swprogrammer.SWProgrammer.png` | `resources/icons/linux/swprogrammer-<size>.png` |
| `share/icons/hicolor/scalable/apps/io.swprogrammer.SWProgrammer.svg` | `resources/icons/appicon.svg` |
| `share/doc/SWProgrammer/{README.md,LICENSE,docs/*.md,examples/firmware/}` | repository files |

The desktop file name, AppStream component ID and installed icon name all use
`io.swprogrammer.SWProgrammer`, matching
`QGuiApplication::setDesktopFileName()` in `src/main.cpp` and the desktop ID
registered by `main.cpp`. `Exec=swprogrammer %F` passes a firmware file chosen
with "Open With"; `main.cpp` accepts at most one positional firmware path.

## Building packages

On the target distribution/architecture:

```sh
scripts/package-linux.sh
# only TGZ, or explicit generators
scripts/package-linux.sh --generators "TGZ;DEB"
# pass QML dependencies for a self-contained DEB (see below)
scripts/package-linux.sh --deb-depends "qml6-module-qtquick,qml6-module-qtquick-controls,qml6-module-qtquick-layouts,qml6-module-qtquick-shapes,qml6-module-qtquick-dialogs"
```

The script configures Release (tests off), builds, stages an install tree to
validate desktop/AppStream files when the validators are installed
(`desktop-file-validate`, `appstreamcli`), and invokes CPack for the selected
generators. Generators whose tools are missing are skipped with a warning:

- `TGZ` — always available. `SWProgrammer-<version>-Linux-<arch>.tar.gz`
  (CPack archive layout with a top-level directory).
- `DEB` — requires `dpkg-deb`; `swprogrammer_<version>_<arch>.deb`.
- `RPM` — requires `rpmbuild`; `swprogrammer-<version>-1.<arch>.rpm`.
- Optional `--appimage` — best-effort via `linuxdeploy` and
  `linuxdeploy-plugin-qt`; requires those tools on `PATH` and `QMAKE` pointing
  at the Qt used for the build.

Artifacts go to `dist/linux/` with `SHA256SUMS`.

### Qt and QML dependencies for DEB/RPM

`cmake/SWPInstall.cmake` enables `CPACK_DEBIAN_PACKAGE_SHLIBDEPS` so
dpkg-shlibdeps adds the Qt shared-library dependencies visible on the build
machine. QML runtime modules are not ELF dependencies and cannot be discovered
that way; the package names differ between distributions. On Debian 12/Ubuntu
24.04 with distribution Qt 6 packages, the QML modules used by the app map to
packages such as:

- `qml6-module-qtquick`
- `qml6-module-qtquick-controls`
- `qml6-module-qtquick-layouts`
- `qml6-module-qtquick-shapes`
- `qml6-module-qtquick-dialogs` (if the QML imports `QtQuick.Dialogs`; check
  `src/qml` for the current import list)
- `qml6-module-qtqml-workerscript`, `qml6-module-qtqml-models` where used

Inspect `qmlimportscanner` output for the exact module list and verify the
package names of your distribution; pass them with `--deb-depends` (and
`--rpm-requires` for RPM). When packaging against a non-distribution Qt (for
example a Qt installed under `/opt`), `dpkg-shlibdeps` cannot map Qt libraries
to distribution packages: build DEB/RPM in a distro-native environment with
distribution Qt, or provide explicit dependencies and disable shlibdeps.

CI builds only the portable TGZ for Linux because its Qt comes from
aqtinstall and cannot supply meaningful distro dependency metadata.

### AppStream and desktop validation

```sh
desktop-file-validate packaging/linux/io.swprogrammer.SWProgrammer.desktop
appstreamcli validate --no-net packaging/linux/io.swprogrammer.SWProgrammer.metainfo.xml
```

Both tools are optional; `package-linux.sh` runs them when available.

## BSD and Solaris/illumos

The same install rules and CPack configuration apply to Unix desktop builds;
`scripts/package-linux.sh --generators TGZ` (or CPack directly) produces a
portable tarball. On FreeBSD, install Qt 6 from packages (`qt6-base`,
`qt6-declarative`, `qt6-serialport`, …) and configure with
`-DCMAKE_PREFIX_PATH=/usr/local`; `.github/workflows/freebsd.yml` runs a
best-effort build/test/install check in a FreeBSD VM. Serial devices are
`/dev/cuaU*` (outgoing) or `/dev/ttyU*`; grant the user access to the device
node (typically the `dialout` group). Solaris/illumos has no official Qt 6
support; see `docs/platform-support.md`.

## Permissions

- Serial ports: add the user to the group that owns the device node and log in
  again. Common groups: `dialout` (Debian/Ubuntu/Fedora/openSUSE), `uucp`
  (Arch Linux). Verify with `ls -l /dev/ttyACM0` or `/dev/ttyUSB0`.
- A udev rule can grant a specific USB-UART adapter access without changing
  groups, for example:

  ```udev
  SUBSYSTEM=="tty", ATTRS{idVendor}=="0483", ATTRS{idProduct}=="5740", MODE="0660", GROUP="dialout"
  ```

  Most STM32 and Arduino boards enumerate as `ttyACM*`; CH340/CP210x/FTDI
  adapters as `ttyUSB*`.
- UF2 volumes are mounted by the desktop automounter; on headless systems mount
  the FAT volume manually before selecting it.
- OpenOCD needs its udev rules installed for non-root probe access (the
  `60-openocd.rules` file shipped by the OpenOCD package).
- ModemManager may probe USB serial devices and briefly interfere; if a port is
  busy or disappears, check `ModemManager`/`brltty` and add a udev `ENV{ID_MM_DEVICE_IGNORE}="1"` rule if needed.
