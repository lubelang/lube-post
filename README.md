# Lube Post (`lpost`)

**100% of Postman's publicly available features in a ~3.9 MB native macOS app & ~580 KB compiled binary — built from scratch in [Lube](https://lubelang.org) + zero-dependency pure C99.**

Zero Electron. Zero Chromium bundle. Zero Node.js runtime dependency.

![Lube Post Hero Workbench](timelapse/frame_026_26_final_hero_dark_two_pane_workbench.png)

## Highlights

- **~120x Smaller & ~30x Faster than Electron Postman**: Native macOS `NSWindow` + `WKWebView` + `libcurl` HTTP/2 + `Foundation` WebSockets + `JavaScriptCore` `pm.*` sandbox + `CommonCrypto` in a 155 KB C99 plugin (`src/c/lpost_os.c`).
- **Multi-Protocol API Workbench**:
  - **HTTP / REST / HTTP2**: All methods (`GET`, `POST`, `PUT`, `PATCH`, `DELETE`, `HEAD`, `OPTIONS`, custom verbs), Query Params, `:path` variables, `Bulk Edit`, Multipart `form-data` text & disk file uploads, `x-www-form-urlencoded`, `raw` (`JSON`, `XML`, `HTML`, `JavaScript`, `Text` + Beautify), `binary`, Cookie Jar, and microsecond `DNS / TCP / TLS / TTFB / Download` waterfall breakdown.
  - **GraphQL**: Query + Variables editors + one-click `__schema` live Introspection Explorer.
  - **WebSocket (`ws://` & `wss://`)**: RFC-6455 bidirectional streaming, saved message templates, and timestamped frame inspector.
  - **Server-Sent Events (`SSE`)**: Real-time `text/event-stream` event subscriber.
  - **gRPC**: `.proto` Protobuf IDL service/method/message parser, metadata headers, and Connect-JSON invocation.
- **11 Authorization Modes**: `Inherit`, `No Auth`, `API Key` (Header/Query), `Bearer Token`, `JWT Bearer (HS256)`, `Basic Auth`, `Digest Auth`, `OAuth 1.0a (HMAC-SHA1)`, `OAuth 2.0` (with live token exchange), `Hawk (HMAC-SHA256)`, `AWS Signature v4`, and `NTLM`.
- **Native `pm.*` JavaScriptCore Scripting & Visualizer**:
  - Full Pre-request & Post-response `pm.*` API (`pm.environment`, `pm.collectionVariables`, `pm.globals`, `pm.vault`, `pm.variables`, `pm.request`, `pm.response`, `pm.sendRequest`, `pm.execution.setNextRequest`, `CryptoJS`, and Chai-compatible `pm.test` / `pm.expect` assertions) running natively via macOS `JavaScriptCore.framework` in both the GUI and headless CLI.
  - **`pm.visualizer.set(template, data)`** rendering live HTML tables and benchmark bar charts in the `Visualize` tab.
- **Automated Collection Runner & Newman-Compatible Headless CLI**:
  - Multi-iteration, CSV/JSON data-driven test suite execution in the GUI and via `lpost run collection.json -e env.json -n 2`.
- **Built-in Local HTTP Mock Server**: Spin up real local TCP HTTP mock servers directly from Collection saved Examples with live incoming request logs.
- **Importers, Exporters, Docs & 11-Language Code Generator**:
  - Lossless Postman Collection v2.1 & Environment JSON import/export, raw `curl` paste-to-request, OpenAPI 3.0 / Swagger 2.0 spec-to-collection generator, HAR archive import, Markdown API docs generator, and ready-to-run code generation for **Lube, cURL, JavaScript `fetch`, Node.js `axios`, Python `requests`, Go, Rust `reqwest`, C `libcurl`, Swift `URLSession`, PHP, and HTTPie**.

## Install & Build

```sh
# One-line install from lubecode.org
curl -fsSL https://lubecode.org/install-lpost.sh | sh

# Or build & install from source in < 2 seconds
make install

# Launch desktop app or run headless test suites
lpost
lpost run collection.json -e environment.json -n 2

# Develop live with stateful sub-50ms hot reload
make hot
```

## License

MIT — Part of the [Lube](https://lubelang.org) & [Lube Code](https://lubecode.org) native developer suite.
