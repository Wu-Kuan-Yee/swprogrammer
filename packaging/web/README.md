# WebAssembly packaging

Qt for WebAssembly builds produce a static web bundle. These files customise the
shell and local serving; `scripts/build-web.sh` assembles the final `dist/web`.

| File | Purpose |
| --- | --- |
| `index.html` | Branded loading shell: loads `swprogrammer.js` + `qtloader.js`, hands `#screen` to Qt, shows loading/error states, links the PWA manifest and icons |
| `manifest.webmanifest` | Web app manifest (name, standalone display, theme colours, 192/384/512 icons) |
| `icons/` | PWA/favicon/apple-touch icons copied from `resources/icons/` |
| `serve.py` | Local dev server with correct wasm/webmanifest MIME types and optional COOP/COEP headers |

## How the shell works

`scripts/build-web.sh` copies `swprogrammer.js`, `swprogrammer.wasm` and
`qtloader.js` from the build directory, replaces `/*__SWP_PRELOAD__*/` in
`index.html` (with a preload list for shared Qt wasm builds, empty for Qt's
static builds), and copies the manifest and icons. The page then calls:

```js
await qtLoad({
  qt: {
    containerElements: [screen],
    entryFunction: window.swprogrammer_entry,
    onLoaded, onExit,
    // preload: ['qt_plugins.json', 'qt_qml_imports.json'],  // shared builds only
  },
});
```

`swprogrammer_entry` is `qt_add_executable`'s default WebAssembly export name
for target `swprogrammer`; the build script fails if it is absent from
`swprogrammer.js`. If you override `QT_WASM_EXPORT_NAME`, update `index.html`.

Qt's generated `swprogrammer.html` remains a useful reference; the script
replaces it with the branded shell in `dist/web`.

## Building and serving

```sh
# Qt 6.8 expects Emscripten 3.1.56; Qt 6.12 expects Emscripten 5.0.5.
source "$EMSDK/emsdk_env.sh"
scripts/build-web.sh --qt-prefix "$WASM_QT_ROOT" --build-dir build/web --dist-dir dist/web

# serve locally (plain single-threaded build)
python3 packaging/web/serve.py dist/web

# multi-threaded Qt for WebAssembly build: COOP/COEP headers are required
scripts/build-web.sh --qt-prefix "$WASM_QT_ROOT" --multithreaded --serve
# or after building:
python3 packaging/web/serve.py dist/web --threads
```

`serve.py` serves only static files, sets `Cache-Control: no-store`,
`X-Content-Type-Options: nosniff`, and, with `--threads`, sends:

- `Cross-Origin-Opener-Policy: same-origin`
- `Cross-Origin-Embedder-Policy: require-corp`
- `Cross-Origin-Resource-Policy: same-origin`

Browsers only enable `SharedArrayBuffer` in a secure context: `http://localhost`
counts as secure, a plain `http://<LAN-IP>` address does not. Use HTTPS (or
`qtwasmserver`/a reverse proxy) when testing threaded builds from another
device.

## Hosting notes

- Serve `.wasm` as `application/wasm` (required for streaming compilation) and
  `.webmanifest` as `application/manifest+json`.
- **Single-threaded build**: any static host works; no special headers.
- **Multi-threaded build**: every response must carry COOP/COEP; configure them
  on your CDN/webserver. Cross-origin resources must opt in with CORP/CORS.
- Compress `.wasm` with gzip or brotli (`swprogrammer.wasm.gz` / `.br`) and let
  the web server set `Content-Encoding`; Qt's docs recommend this for download
  size.
- Fonts and translations are compiled into the wasm/QML resources; icons for
  the shell/PWA are static files under `icons/`.
- The default bundle targets the site root. If you deploy under a subpath,
  serve it at that path (relative URLs in `index.html` and
  `manifest.webmanifest` are already relative) and ensure the server maps
  `swprogrammer.js`/`.wasm` correctly.
- A service worker is intentionally not included; offline installation would
  require HTTPS, cache versioning and a service worker policy. The manifest is
  enough for installability where the browser accepts a manifest without a
  service worker.

## Capabilities and limitations

Browser builds provide the **simulator** and **firmware inspection** only:

- No serial ports: WebSerial is not implemented and Qt SerialPort is not part
  of the WebAssembly port.
- No UF2 volumes: browsers cannot mount USB mass-storage bootloader volumes.
- No OpenOCD: the browser sandbox cannot spawn native processes.
- Firmware import uses the browser's file picker (Qt's WebAssembly file dialog
  bridge / HTML file input).
- History and settings follow QSettings/QStandardPaths in the wasm sandbox;
  persistence across reloads is not guaranteed and should not be relied on.
- Large firmware images are bounded by the wasm memory configuration
  (`SWP_WASM_INITIAL_MEMORY` / `SWP_WASM_MAXIMUM_MEMORY`, default Qt settings).
- Supported browsers follow Qt for WebAssembly: current Chrome, Edge, Firefox
  and Safari; WebGL 2 is recommended for Qt Quick rendering.

## Status

The WebAssembly build was **not built in the development environment** (no Qt
for WebAssembly kit or Emscripten installed). The shell, manifest and server
were checked statically: `serve.py` was exercised against a placeholder bundle
for MIME types, COOP/COEP headers and error handling; the build script follows
the Qt 6.8/6.12 wasm output layout and is targeted by
`.github/workflows/mobile.yml` (Qt 6.8.3 + Emscripten 3.1.56, single-threaded).
