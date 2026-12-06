# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

Desk Monitor v2: a 480×480 touch screen (Guition ESP32-S3-4848S040, ST7701S RGB panel, GT911 touch, 16 MB flash, 8 MB PSRAM) that acts as an extension of the PC. It works standalone over Wi-Fi (Home Assistant, Open-Meteo weather, clock). A PC companion (Rust + Tauri, `companion/`) connects over the local network (WebSocket) and adds metrics, shortcuts and the system's now playing. Pages come from a JSON layout edited in a web editor that the screen serves itself. UI text is in French and English, chosen at runtime (`display.language`, see "Languages"); code and comments are in English.

Phase status: phases 1 (firmware, simulator, web editor), 2 (PC link + companion), 3 (now playing + covers, HA fallback), 4 (Claude Code sessions, approvals from the screen, tokens, plan limits) and 5 (Home Assistant tiles: display rules, templates, thermostat, covers, sliders, selects, entity lists, history, alarm/lock keypad, tap/hold actions, `visible_if`) are done. Phase 6 (3D printers) is in progress: catalog, `PrinterSession`, the Creality stock firmware driver, the `printer` tile and its view; every command works on a real CR-10 SE (a stop during the bed calibration applies when it ends) (see `protocol/README.md`, "3D printer"). Phase 7 (CI pipelines: GitHub Actions and GitLab CI, `CiSession`, the `ci_pipelines` tile and its view) runs on the device with a real GitLab account (~16 KB of internal RAM left while polling); GitHub was only checked in the simulator against `sim::MockForge` (see `protocol/README.md`, "CI pipelines"). Phase 5 was only checked in the simulator against `sim::MockHome`, not against a real Home Assistant. The companion runs on macOS and Windows 11 (tested: metrics with an NVIDIA GPU, now playing and its commands, the tray overlay, pairing, the status line relay); Windows now playing reads the GlobalSystemMediaTransportControls, which some players never join (Plexamp), and Chrome gives no duration for YouTube. The PC link replaced the BLE plan: BLE needed internal RAM the ESP32 does not have. See `protocol/README.md`.

## Commands

```sh
. firmware/tools/idf_env.sh                       # ESP-IDF 5.5.5 from ~/esp/esp-idf or $DM_IDF_PATH (also puts cmake/ninja on PATH)

# Simulator (validate every UI change here first)
cmake -S firmware/sim -B firmware/sim/build -G Ninja && cmake --build firmware/sim/build
firmware/sim/build/desk_monitor_sim                                   # SDL window + API/editor on :8080
firmware/sim/build/desk_monitor_sim --no-window --port 8099           # no window; GET /sim/screenshot.png
firmware/sim/build/desk_monitor_sim --do page=2 --do long=355,150 --do wait=300 --do shot=/tmp/x.png
                                                                      # scripted headless run (simulated clock)

# Device
cd firmware && idf.py build                       # set-target esp32s3 is needed once after deleting sdkconfig
idf.py flash monitor

# Web editor
cd web && npm run build                           # typecheck + single-file build + dist/index.html.gz
npm run dev                                       # proxies /api to the simulator (DM_DEVICE=… for a real screen)

# Fonts and icon tables (after editing protocol/icons.json)
node firmware/tools/gen_assets.mjs
# Screen texts (after editing protocol/i18n/screen.json)
node firmware/tools/gen_i18n.mjs
# 3D printer catalog tables (after editing protocol/printers.json)
node firmware/tools/gen_printers.mjs

# PC companion (Rust/Tauri 2; Rust via rustup)
cd companion && npm install && npm run dev        # menu bar app; set the address to localhost:8081 for the simulator
cd companion/src-tauri && cargo test              # key chord parsing + a metrics sample
firmware/sim/build/desk_monitor_sim --mock-pc     # fake PC metrics, now playing and Claude sessions without the companion
firmware/sim/build/desk_monitor_sim --do page=2 --do claude_ask --do shot=/tmp/ask.png   # approval popup
cd companion/src-tauri && cargo test local_snapshot -- --ignored --nocapture       # Claude snapshot and detail views from this computer's ~/.claude
firmware/sim/build/desk_monitor_sim --do page=2 --do claude_view=usage --do shot=/tmp/usage.png   # detail view (session|usage|limits)
firmware/sim/build/desk_monitor_sim --mock-printer                    # fake Creality printer instead of the one of the settings
firmware/sim/build/desk_monitor_sim --do printer_state=paused --do printer_view --do shot=/tmp/printer.png   # printer view
firmware/sim/build/desk_monitor_sim --mock-ci                         # fake GitHub/GitLab whose pipeline moves every 6 s
firmware/sim/build/desk_monitor_sim --do ci_state=running --do ci_view=0 --do shot=/tmp/ci.png   # CI pipeline view (needs a ci_pipelines tile in the layout for the card)
```

The firmware has no unit tests (the companion has a few `cargo test`s). To verify a change:

- Build the simulator and look at headless screenshots (`--do … shot=`). Read the PNGs.
- Run `idf.py build`, because the ESP32 target catches C++ differences (e.g. `-Werror=stringop-truncation`, designated-initializer order).
- Run `npm run build`.
- Exercise the API with curl against `--no-window`.

The simulator's state (layout.json, settings.json) lives in `firmware/sim/build/data/`. Delete it to get back to the default layout.

## Architecture

**Portable core + two platforms.**

- `firmware/core/` is plain C++17 + LVGL 9.5 + cJSON. It builds as an ESP-IDF component and as a static library for the simulator.
- `firmware/main/` is the ESP32 platform.
- `firmware/sim/` is the desktop platform.

Anything that is not hardware or transport goes in `core/`: HA protocol logic, weather parsing, API routing, settings, UI.

**Data bus (`dm::Bus`)** is the only path from data sources to widgets. Sources call `post(key, cJSON*)` from any thread. `App` runs `bus.dispatch()` in an LVGL timer, so listeners always run in the LVGL thread. Keys are documented in `protocol/README.md` (`ha/<entity>`, `weather`, `sys/wifi`, `sys/ha`, `sys/pc`).

**Threading rule.** LVGL is only touched from the LVGL thread: the esp_lvgl_port task on the device, the main loop in the simulator. Other threads only use `bus.post()`, `App::set_layout()` (validates, saves, then queues the rebuild) and the thread-safe `Settings` / `HaSession`.

**Layout → UI.**

- `Layout::parse` validates the JSON (4×4 grid, no overlap, required props) and returns error messages in the current language.
- `App` builds one `lv_tileview` tile per page, with a grid layout, and asks `find_widget_factory(type)` (`core/src/widgets/registry.cpp`) for each widget.
- Pages are reached by swiping or through the page dock (`App::add_dock_button`): a floating pill in the `FOOTER_H` band, one button per page with the page's `icon` (else the first letter of its title). It stays a child of the screen, so popups (top layer) cover it.
- A type without a factory (layout from a newer editor) renders a "Non pris en charge" placeholder.
- Rebuild order matters: `close_sheet()`, then `bus.clear_subscriptions()`, then `widgets_.clear()`, then delete the LVGL objects.

**Widgets** (`core/src/widgets/`) subclass `dm::Widget`, build under `root`, subscribe through `ctx.bus`, and call `ctx.services.ha_call` / `pc_action` / `pc_media` / `ha_fetch`.

- Keep the `WidgetContext&`: it is an `App` member.
- Don't call virtual methods from base constructors. `EntityTile::start()` exists for that reason.
- Popups use `App::open_sheet()` (top layer). They own themselves, are deleted on close, and unsubscribe with the token returned by `Bus::subscribe`.
- Home Assistant tiles take display `rules` (`include/dm/rules.h`, no LVGL so `layout.cpp` validates them too) through `RuleBinding` (`widgets/common.h`): bind the rules before subscribing to the entity, because the bus calls listeners right away.
- Tile gestures go through `run_tile_action()` (`widgets/actions.cpp`): the layout's `tap_action`/`hold_action`, else the tile's default; `confirm` opens a confirmation sheet. Inner `lv_obj` containers of a clickable card must drop `LV_OBJ_FLAG_CLICKABLE`, or they swallow the taps.
- `open_more_info()` (`widgets/controls.cpp`) opens the popup of an entity's domain (light, climate, cover, fan, slider, select list); shared LVGL pieces (sliders, round buttons, chips) are in `widgets/ui.cpp`.

**Theme (`core/src/theme.cpp`).** Three card styles, chosen by `theme.style` in the layout:

- `flat` (default, chosen by the user for speed): no wallpaper, plain dark screen gradient, opaque cards.
- `frozen`: opaque cards painted by `finish_cards()` with the average glass tint of the wallpaper under their resting place (plain color: subtle RGB565 gradients band without dithering).
- `glass`: translucent white gradients over the wallpaper. Looks best, ~2.5x slower to draw.
- Anything translucent over a large area is expensive on the device: keep cards, popups (`panel_opa()`, `backdrop_opa()`) and active states (`paint_active()`) opaque outside the glass style.
- The wallpaper is generated at boot from the layout's accent colors (RGB565 with Bayer dithering).
- Active state uses `LV_STATE_CHECKED` local styles.
- Fonts: Inter (Latin-1, French accents) and MDI icons, generated by `firmware/tools/gen_assets.mjs` into `core/src/fonts/`. Sizes: `dm_font_14/16/20/28/40/72` (72 = digits only) and `dm_icons_18/24/32/48/72` (72 = weather icons only).

**Home Assistant.** `dm::HaSession` (core) implements the WebSocket API protocol:

- auth, `subscribe_entities` limited to `Layout::ha_entities()`, merging of compressed diffs, `call_service`, and `config/entity_registry/list_for_display` for the editor;
- `history/history_during_period` for `ha_history` (`request_history`, reduced to 96 points by `history_series`, published on `ha_hist/<entity>/<hours>`);
- `render_template` subscriptions for the layout's templates (`Layout::ha_templates()`, published on `ha_tpl/<key>`), plus one-shot renders for `POST /api/ha/template`;
- the transport lives in `main/ha_client.cpp` (esp_websocket_client, frame reassembly);
- the simulator replaces HA with `sim::MockHome`.

**PC link.** `dm::PcSession` (core) is the screen side of the companion protocol (`protocol/README.md`, "PC link"):

- one connection at a time; a 6-digit pairing code shown through the `sys/pc_pair` bus key, then a token kept in `Settings` (`pc_name`/`pc_token`, forgotten with `PUT /api/settings {"pc":{"forget":true}}`);
- `metrics` go to the `pc` bus key (`pc_metrics`, `pc_gauge` widgets); shortcut actions go out through `Services::pc_action`; failures come back as `sys/toast`;
- frames are queued under the lock and written after it (`flush()`): never call the transport or `Settings::set_pc` with the lock held (`set_pc` triggers `on_change`, which calls `forget()`);
- transports: `main/http_server.cpp` (`/api/pc`, esp_http_server WebSocket) and `sim/ws_server.cpp` (minimal WebSocket server on the HTTP port + 1). `--mock-pc` fakes a PC; `/sim/tap?x=&y=` taps in `--no-window` mode.

**Media.** The `media` widget shows `pc/media` + `pc/media_art` (from the companion) and falls back to an optional HA `media_player`. The companion reads the macOS now playing through the vendored `mediaremote-adapter` (`companion/vendor/`, compiled by `build.rs` into `src-tauri/resources/mediaremote/`, run with `/usr/bin/perl` because only entitled binaries may use MediaRemote since macOS 15.4), scales covers to 160x160 RGB565 and picks their dominant color. HA covers (`entity_picture`, JPEG) are downloaded by `Services::ha_fetch` and decoded by `core/src/cover.cpp` with LVGL's TJpgDec (`LV_USE_TJPGD`).

**Claude Code.** The companion follows the Claude Code sessions of the PC and sends `claude` (sessions, tokens, limits) and `claude_asks` (pending approvals) to the screen (`protocol/README.md`, "Claude Code"):

- `companion/src-tauri/src/claude/`: `server.rs` is an axum HTTP server on `127.0.0.1:47823` for Claude Code `http` hooks, with an `X-DM-Token` secret (`claude_token` in `config.json`). `/permission` (PermissionRequest) holds the request until the screen answers (`claude_answer {id, decision}`: allow, deny, or ask = back to the terminal), at most 100 s; it answers `{}` at once without a screen, and releases the approval when a hook shows it was settled in the terminal (PostToolUse of the same call, Stop…). `install.rs` merges the hooks into `~/.claude/settings.json` (recognized by their URL; `serde_json` `preserve_order` keeps the key order) and the optional status line relay (`desk-monitor-statusline.sh`, which wraps the user's status line).
- A collector thread (`mod.rs`) builds the snapshot every second (sooner after a hook): the live registry `~/.claude/sessions/<pid>.json` (undocumented Claude Code file: `status` busy/idle, alive pid checked with sysinfo), the hook states (`sessions.rs`), the transcripts (`usage.rs`: incremental read, answers deduplicated by `message.id`, cost from a price table, titles from `ai-title` lines) and the plan limits: the newest of the Claude account's (`account.rs`: the undocumented `api/oauth/usage` of `/usage`, every 60 s while the screen is connected, with Claude Code's OAuth token from the keychain `Claude Code-credentials` or `~/.claude/.credentials.json`; never refresh that token, it would log Claude Code out), the status line `rate_limits` (terminal CLI only: VS Code does not run the status line) and the desktop app's `plan-usage-history.json` (`desktop.rs`, rarely written). Texts are made Latin-1 (`screen_text`).
- Screen side: the `claude_sessions`, `claude_usage` and `claude_limits` widgets (`core/src/widgets/claude.cpp`) read `pc/claude`; a tap opens a full-screen detail view (`claude_detail.cpp`, `App::show_claude_detail`) that sends `claude_view` and renders `pc/claude_detail` (the companion builds it only while a view is open: `usage.rs` `usage_detail`/`subagents`, `limits.rs`, the hooks' tool calls in `sessions.rs`); `App` (`update_claude_asks`) shows the approval sheet on any page from `pc/claude_asks`, calls `Services::wake` (`display_wake()` on the device) and remembers the approvals closed without an answer.
- Chats of claude.ai and of the desktop app have no hooks or readable local data: only their plan limits show.

**3D printer.** `dm::PrinterSession` (core) follows one printer chosen in the settings (`printer.model`, an id of `protocol/printers.json`, plus `host`/`port`):

- one driver per protocol family (`core/src/printer_driver.h`; `printer_creality.cpp` for the Creality stock firmware, WebSocket on port 9999) turns the printer's frames into the common model published on `printer`, `printer/files` and `printer/thumb/<path>`;
- transports: `main/printer_client.cpp` (esp_websocket_client) and `sim/ws_client.cpp`; thumbnails are PNGs downloaded by `http_fetch` (device) or curl (simulator), decoded to 64x64 RGB565 by `decode_png_thumbnail` (`cover.cpp`, LVGL's lodepng);
- the `printer` widget and its full-screen view are in `core/src/widgets/printer.cpp`; stop and start need a second tap within 6 s, and a start offers to skip the bed calibration (Creality `enableSelfTest`, a printer setting sent just before the start);
- `sim::MockPrinter` speaks the Creality protocol to the real session (headless runs, `--mock-printer`); without it the simulator connects to the printer of its settings.

**CI pipelines.** `dm::CiSession` (`core/src/ci.cpp`) follows the GitHub Actions and GitLab CI pipelines the token's user triggered (`protocol/README.md`, "CI pipelines"):

- one provider per forge (`core/src/ci_provider.h`, `ci_github.cpp`, `ci_gitlab.cpp`) turns the REST answers into the common model published on `ci`; failures go out on `ci_alert` (toast + `Services::wake` in `App`);
- both providers follow the same logic (`ci_provider.h`): without repos in the settings, the discovery takes the repos of the user's own events of the last 7 days (GitHub `/users/{login}/events`, GitLab `/api/v4/events`), not the repos of a busy group; lists that are rebuilt whole (user, events) are read without ETag, since a 304 has no body;
- `poll()` is blocking and runs in a platform task (`main/ci_task.cpp`, started only once an account is enabled: its 8 KB stack is internal RAM; `sim/ci.cpp` `CiWorker`); the poll thread owns the accounts, other threads only touch the config and the published JSON under the lock;
- the device's HTTPS GET keeps the TLS connection to the last host open (`keep_alive_enable`, ~8 KB of internal RAM) and caps answers at 160 KB; the poll task's stack is in PSRAM (`xTaskCreatePinnedToCoreWithCaps`);
- the model (`CiString`, `CiVector`, `CiMap` in `ci.h`) allocates through `cJSON_malloc`, so in PSRAM: a pipeline's jobs are hundreds of small strings, and allocations under 4 KB otherwise take internal RAM (Wi-Fi then logged `wifi:m f null` and the HTTP server stopped answering);
- the `ci` value holds the 10 newest pipelines of each forge (`CiSession::shown_locked`), so that one forge never crowds out the other;
- the `ci_pipelines` widget and its view are in `core/src/widgets/ci.cpp`: an optional `name` title stays fixed above the rows, the rows (up to `count`, 10 by default) scroll vertically past the tile's height, and they are rebuilt only when what they show changed (a rebuild restarts the spinning rings and keeps the scroll position); "open in the browser" uses the companion's `url` action, else a QR code;
- `sim::MockForge` (headless runs, `--mock-ci`) answers like GitHub and GitLab; `/sim/tap?…&ms=900` long-presses in `--no-window` mode.

**Companion (`companion/`).** Tauri 2 menu bar app, static UI in `companion/ui/` (no bundler, `window.__TAURI__`). `link.rs` runs the reconnect loop and the protocol, `metrics.rs` samples with sysinfo (GPU: `ioreg` IOAccelerator on macOS, NVML on Windows), `actions.rs` runs `keys` (enigo, on the main thread; macOS needs Accessibility; digits use physical key codes so AZERTY works), `launch` and `url`. Its config (address, token, last working IP) is `config.json` in the app config folder. Names are resolved IPv4-only (`dns-lookup`): an any-family lookup of `desk-monitor.local` waits seconds for an IPv6 answer that never comes. The window is a menu bar overlay (`overlay.rs`): left click on the tray icon toggles it under the icon, right click keeps the menu, and it hides when it loses the focus. On macOS it is turned into a non-activating `NSPanel` (class swap, like the tauri-nspanel plugin): a regular window must activate the app to take the keyboard, and macOS then leaves the Space of a full screen app. So never call `set_focus()` on it, and avoid native dialogs such as `confirm()`, which blur the overlay and hide it. "Ouvrir l'éditeur" opens the screen's web editor in a regular window (`editor.rs`, at the IP the link answered on; the simulator's HTTP port is the link port - 1), and the app shows in the Dock and Cmd+Tab while it is open. wry does not implement `alert`/`confirm`/`prompt` on macOS (they return false/null silently): the web editor uses its own `ask`/`askText` (`web/src/components/Dialog.tsx`), never the native ones. The bundle is ad-hoc signed with a stable identifier (`signingIdentity: "-"`) so that macOS keeps the Local Network and Accessibility permissions across rebuilds.

**Web editor (`web/`).** It talks to the REST API (`core/src/api.cpp`). It is built into one HTML file and gzipped. At every firmware build, `main/select_web.cmake` copies `web/dist/index.html.gz` (or `main/www_fallback.html` when it is missing) to `web.bin`, which gets embedded. The server sends `Content-Encoding: gzip` when the bundle starts with the gzip magic bytes. Icon SVGs come from `web/src/generated/icons.ts`, which is generated too.

**Languages.** One language for the whole system (French or English), stored on the screen as `display.language`; the editor and the companion follow it and can change it.

- Screen texts: `protocol/i18n/screen.json` (`{"area.key": {"fr": "…", "en": "…"}}`), then `node firmware/tools/gen_i18n.mjs`, which generates `core/include/dm/strings.h` (`enum class Str`) and `core/src/generated/strings.inc` (`const` tables in flash, no RAM). It fails on a missing language or when the printf conversions differ. Use `dm::tr(Str::…)` / `dm::trf(Str::…, …)` (`dm/i18n.h`); dates, numbers and "il y a"/"ago" go through the `util.h` helpers (`format_long_date`, `format_number`, `format_percent`, `format_ago`…). The clock stays 24 h (`dm_font_72` has no AM/PM).
- A language change (`Change::LANGUAGE`) calls `App::relocalize()` (the current layout is queued again and rebuilt on the LVGL thread) and `PcSession::language_changed()` (sends `language` to the companion). Build default: `DM_DEFAULT_LANGUAGE` (CMake cache variable, `fr`).
- Web editor: `web/src/i18n/fr.ts` is the reference, `en.ts` is typed from it (`tsc` fails on a missing key). `t(key, vars)` for text, `tx(key, parts)` for JSX placeholders. Static tables (`catalog.ts`…) hold `TextKey`s and call `t()` at render time.
- Companion: Rust messages use `tr!("fr", "en")` (`src-tauri/src/i18n.rs`), the window uses `ui/i18n.js` (`data-i18n*` attributes). The language comes from the screen (`welcome`, `language`), saved in `config.json`, else the OS locale.
- User content (layout page titles, entity names) is never translated.

## Gotchas

- **Icons must be declared.** An icon name used anywhere (layout, widget code, editor) must be in `protocol/icons.json`, and the fonts must be regenerated. Unknown names show `alert-circle-outline`.
- **Display orientation** (verified on hardware). No mirroring at all: v1's hardware mirror (SDIR/MADCTL) and LVGL 180° rotation cancelled out. Never use `esp_lcd_panel_mirror` with mirror X: the RGB driver then copies pixel by pixel instead of memcpy. SDIR (0xC7) is only accepted in command2 bank 0.
- **Hardware AES is off** (`CONFIG_MBEDTLS_HARDWARE_AES=n`): it allocates an internal DMA buffer for every record kept in PSRAM, and HTTPS reads failed with `esp-aes: Failed to allocate memory` once internal RAM was low.
- **Internal RAM is the scarce resource** (~190 KB free before Wi-Fi). LVGL and cJSON allocate from PSRAM (`main/psram_alloc.cpp`, `CONFIG_LV_USE_CUSTOM_MALLOC`); `CONFIG_LV_ATTRIBUTE_FAST_MEM_USE_IRAM` stays off (107 KB of IRAM); Wi-Fi, the HTTP server task and the draw/bounce buffers need the rest. `ESP_ERR_HTTPD_TASK` or a Wi-Fi `no mem` at boot means something ate it.
- **Display speed** (measured on the device, full-screen redraw): ~35 ms for the flush into the PSRAM frame buffer, +16 ms for the wallpaper, +50 to 95 ms for the translucent cards, so swipes run at ~8-10 FPS. Tried without success: 16 MHz pclk (picture shakes and shifts), two LVGL draw threads (+1 FPS, cost the RAM the HTTP server needed), 40-line bounce buffers. Long CPU-bound work in `app_main` (e.g. a boot benchmark) also shifted the picture. Now: flat style + two PSRAM frame buffers in direct mode (`DOUBLE_BUFFER` in `main/display.cpp`) against tearing; swipes are smooth (~20 FPS) according to the user. `desk_monitor_sim --do bench=N` gives the same breakdown in the simulator (`App::benchmark`).
- **RGB data pins** are in esp_lcd order (B0..B4, G0..G5, R0..R4), little-endian. ESPHome swaps the bytes because its buffers are big-endian; we don't.
- **`lv_tileview_get_tile_active()` is NULL** until a tile is set explicitly. `build_pages()` sets tile 0.
- **Labels** that must stay on one line use `theme::single_line()`, because `LV_LABEL_LONG_DOT` alone wraps when the height is `LV_SIZE_CONTENT`.
- **C++ and IDF macros.** Several IDF/component config macros use designated initializers in an order that fails in C++ (e.g. `ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG`). Fill the structs field by field.
- **Reboots with `reset_reason: power_on`** are real power losses, not crashes. Fed through the pins at the back, the screen rebooted on current peaks (waking up, loading the web editor over Wi-Fi); on a strong USB supply it does not. The wake-up also fades the backlight in over 800 ms after the redraw, and a trace kept in NVS (`dm_display/state`, written only on sleep/wake transitions) shows in `last_display_state`.
- **Sockets.** `CONFIG_LWIP_MAX_SOCKETS=16`: with the default 10, the screen's own clients left ~5 to browsers, whose idle keep-alive connections (WebView2 keeps 2 after the editor window closes) used them up before the HTTP server's 7, so its LRU purge never ran and new connections were reset.
- **Backlight (GPIO38).** It floats after reset and lights the uninitialized panel (white flash). `bootloader_components/backlight_off` drives it low in the bootloader, and `display_show()` turns it on only after the first frame is drawn (wake from sleep redraws first too). After adding a bootloader component, delete `build/bootloader` once: the bootloader subproject does not rescan.
- **Touch filter (`filter_touch`).** Never change `point_num` in the GT911 `process_coordinates` callback: a count of 0 makes `esp_lcd_touch_get_data` fail and esp_lvgl_port aborts. The wake-up touch is ignored with `lv_indev_wait_release()` instead. `touch_read` (`main/display.cpp`) replaces esp_lvgl_port's read callback, which aborted on any GT911 I2C error (`ESP_ERROR_CHECK`): errors only drop the sample now.
- **TJpgDec pixel order.** LVGL's copy outputs 24-bit pixels as B, G, R (`cover.cpp`).
- **LVGL's lodepng is patched.** `lodepng_decode32()` returns an `lv_draw_buf_t *` (pixels R, G, B, A, with a stride), not a pixel array, and its header does not compile as C++: go through `core/src/png_decode.c`.
- **WebSocket frame size.** Covers are ~68 KB of base64: `MAX_WS_FRAME` (96 KB) in `main/http_server.cpp` must stay above it.
- **esp_http_server WebSocket.** In ESP-IDF 5.5 the URI handler is not called for the handshake, only for frames: `pc_ws_handler` opens the `PcSession` on the first frame and keeps its id with `httpd_sess_set_ctx` (frame requests do not copy `req->sess_ctx` back to the session).
- **Secrets.** `settings.json` stores the Wi-Fi password and the HA token on LittleFS. `GET /api/settings` never returns them (`has_*` flags), and an empty secret in `PUT` keeps the stored value.
- **Toolchain.** `sdkconfig` is generated and ignored; edit `sdkconfig.defaults`, then delete `sdkconfig` and run `idf.py set-target esp32s3`. `managed_components/` and `dependencies.lock` are fetched by the IDF component manager.
