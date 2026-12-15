# Changelog

All notable changes to SWProgrammer are documented in this file. The format is
based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the
project adheres to [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.1.0] - 2026-12-15

### Added

- Cross-platform Qt 6 / QML / C++20 desktop application with an adaptive
  interface (bottom navigation, icon rail, or sidebar) and light/dark/auto
  appearance modes, accent colours, density, text size, and reduced motion.
- Firmware image loading and validation for raw binaries, Intel HEX, Motorola
  S-record, UF2, and ELF (32/64-bit, little/big endian), with SHA-256 and
  CRC-32 metadata and segment inspection.
- Flash backends: virtual target (simulator), STM32 UART system bootloader
  (AN3155), AVR STK500v1/optiboot, UF2 USB mass-storage bootloaders, and
  OpenOCD SWD/JTAG adapter.
- Device discovery for serial ports, UF2 volumes, OpenOCD, and the virtual
  target; background scanning with stable target selection.
- Flash workflow with erase/write/verify/reset phases, progress, throughput,
  ETA, cancellation, log console, success/failure summaries, and persistent
  history.
- Settings for appearance, language, flashing defaults, and OpenOCD
  executable selection.
- Localization infrastructure with Qt Linguist catalogs for 32 languages
  (English source plus 31 translations), live language switching, and localized
  dates, numbers, device names, logs, and errors.
- Keyboard shortcuts, visible focus states, touch/stylus-sized targets,
  drag-and-drop firmware loading, accessible controls, and responsive layouts
  from 320 px width upward.
- Packaging recipes and CI workflows for Linux, macOS, Windows, Android APK,
  iOS/iPadOS IPA, HarmonyOS NEXT HAP, and WebAssembly, plus platform support
  documentation and honest capability notes.
- Qt Test suites for firmware parsing, serial protocols with fake transports,
  simulator/UF2/OpenOCD backends, the flash engine, device discovery, the
  application controller, settings, themes, history, and localization.
- Synthetic example firmware images and an offscreen screenshot capture tool
  for visual review.

### Fixed

- Vertical wheel/trackpad scrolling on the Flash, Devices, and Settings pages
  now works; their scroll views previously reported no scrollable height.
  Added UI shell wheel-scroll regression tests for pages and dialogs.

### Known limitations

- Serial bootloader support depends on Qt SerialPort, which is not available
  on all Qt targets; mobile and Web builds provide the simulator, firmware
  inspection, and whatever transports the platform supports.
- STM32 support covers the AN3155 UART bootloader only (not USB DFU or SWD
  flashing through this backend); AVR support targets classic STK500v1/optiboot
  parts and does not cover STK500v2, XMEGA, or UPDI.
- UF2 support requires the host OS to mount the bootloader volume; Android,
  iOS/iPadOS, and browsers generally do not expose USB mass-storage volumes to
  applications.
- OpenOCD configuration is passed through adapter and target config names;
  probe enumeration and advanced scripts are left to OpenOCD.
