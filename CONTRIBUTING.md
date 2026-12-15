# Contributing to SWProgrammer

Thanks for your interest in improving SWProgrammer. The project welcomes bug
reports, protocol and hardware support, translations, documentation, packaging
help, and platform testing.

## Ground rules

- Be respectful and constructive. Assume good faith.
- Keep changes focused and cross-platform. Code must build on little- and
  big-endian targets, 32- and 64-bit architectures, and without optional Qt
  modules such as SerialPort or LinguistTools.
- Never commit real signing keys, certificates, device serial numbers, private
  host paths, or logs that contain personal data.
- Add tests for parser, protocol, and controller changes. Hardware-specific
  code should be testable through `ByteTransport` or command-building helpers.
- Keep user-visible strings translatable: use `qsTr()`/`tr()` and update the
  catalogs with `python3 scripts/update-translations.py`.

## Development workflow

See [docs/development.md](docs/development.md) for build instructions, coding
standards, test strategy, and the review checklist. In short:

```sh
cmake --preset debug
cmake --build build/debug
ctest --test-dir build/debug --output-on-failure
```

For UI changes, capture screenshots at compact and wide sizes in both themes,
in English and at least one verbose language, and check keyboard and touch
accessibility.

## Commit style

Commits should be small, logical, self-contained, and written in English using
the imperative mood with a Conventional Commits-style prefix, for example:

```
feat(backends): add STM32 UART bootloader backend
fix(ui): keep the log panel visible on short windows
docs: clarify UF2 volume requirements
```

Keep the subject line at or below 72 characters. Explain the why in the body
when it is not obvious from the change. Do not add co-author or generator
footers; the commit author is the contributor.

Before submitting:

1. Rebase onto the latest `main`.
2. Run the test suite and translation checks.
3. Review `git diff --check` and your diff for unintended files.
4. Describe the platform/hardware you tested on in the pull request, without
   including personal host details.

## Reporting issues

Include the app version, Qt version, OS and architecture, backend, target
bootloader/board, and the relevant log lines. For firmware parsing problems,
share the smallest non-confidential sample that reproduces the error and the
exact error message. Do not attach proprietary firmware unless you have the
right to share it.

## Translations

Translation contributions are very welcome. See [docs/i18n.md](docs/i18n.md)
for the language list, glossary, tooling, and completeness requirements.

