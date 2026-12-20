# PocketJS ESP-IDF components (vendored)

Source: `pocket-nexus/pocketjs` commit `f4800cde1422c51cc2fe38b36f4234e40146610e`
(`platforms/esp-idf`, MIT, see each `LICENSE`).

The directories here are the staged ESP-IDF components the firmware links
against:

| Directory | Purpose |
| --- | --- |
| `pocket_runtime` | Rust runtime archive, host hooks, memory package source |
| `pocket_guest_quickjs` | QuickJS guest adapter and generated bindings |
| `pocket_display_esp_dpi` | RGB565 picture presented into the MIPI-DSI framebuffer |
| `pocket_runner` | One FreeRTOS task ticking the runtime |

Local changes against the upstream commit:

- Each `idf_component.yml` drops the `pocket-nexus/pocket_runtime` dependency.
  The four components live side by side in this project; the Registry has no
  `pocket-nexus` namespace, so the dependency cannot be resolved.
- `pocketjs_embed_bundle(DEFLATE ...)` embeds a zlib-compressed snapshot of the
  validated PKB. PJS Macro Pad inflates only the selected orientation in PSRAM
  after showing the splash and keeps it until the UI runtime is destroyed.
  Without `DEFLATE`, embedding still produces a raw in-place PKB.
- `contracts/generated/*.h` are copied into every component's `include/` so the
  components build outside the upstream checkout.
- `pocket_guest_quickjs/generated/` and `include/pocket_guest_quickjs.h` hold
  the generated guest sources that `tools/packaging/esp-idf/stage.ts` would
  otherwise copy.

## Prepare build inputs

The firmware requires a local ESP32-P4 runtime archive and two UI bundles. The
archive and `.pkb` files are generated inputs, not tracked files.

1. Export `POCKETJS_DIR` to a separate checkout of the pinned PocketJS commit
   listed above. Install its Bun dependencies and build the archive with Rust
   1.93.0 and the `riscv32imafc-unknown-none-elf` target. Set `POCKETJS_CARGO`
   to the full path to that toolchain's Cargo executable. Run from the
   PJS Macro Pad repository root:

   ```sh
   (cd "$POCKETJS_DIR" && bun install)
   (cd "$POCKETJS_DIR" && bun tools/packaging/esp-idf/native.ts --target esp32p4 --cargo "$POCKETJS_CARGO")
   runtime=components/pocketjs/pocket_runtime/lib/esp32p4
   mkdir -p "$runtime"
   cp "$POCKETJS_DIR/platforms/esp-idf/pocket_runtime/lib/esp32p4/libpocket_idf_runtime.a" "$runtime/"
   ```

2. Install Bash, Bun and Python 3 and run `bash ui/build.sh` from the PJS Macro Pad
   repository root. It generates `ui/dist/macropad-landscape.pkb`,
   `ui/dist/macropad-portrait.pkb` and their exported host profiles, including
   the C headers used by the firmware. By default it uses
   `managed_components/espressif__quickjs-ng/quickjs-ng`. If the managed
   component has not been fetched, set `POCKETJS_QUICKJS_SOURCE` to the
   `quickjs-ng/` source directory containing `quickjs.c` from the component
   version in [`dependencies.lock`](../../dependencies.lock).

3. Build and flash as described in the [project README](../../README.md#构建与烧录).

## Local patches against the pinned commit

- `pocket_display_esp_dpi` takes a `rotation` of 0, 90, 180 or 270 instead of
  the upstream `turned` boolean. The present path feeds the PPA an angle of
  90/180/270 and places the block accordingly, so a portrait panel shows a
  portrait picture upright, upside down, or a landscape picture turned either
  way. `270` needed a `uint32_t` rotation field: as a `uint8_t` the value wraps
  and the component rejects the configuration.
- `ui/build.sh` bakes Chinese glyphs: it patches the checkout's
  `tools/compile-app.ts` to forward `POCKET_FONT_REGULAR` and
  `POCKET_EXTRA_CHARS` into `tools/build.ts`, which owns `--font-regular`
  and `--extra-chars`. The default face is the bundled OFL Deck Sans subset of
  Noto Sans SC. Before first present, the app uses `loadFontAtlas` for missing
  deck characters from the shared [fallback archive](../../main/assets/NOTICE.md#deck-sans-fallback). No change to the runtime or PKB is required.
- The DPI adapter reports physical damage bounds after strip writes complete.
  The app rotates three DSI framebuffers, gates reuse on hardware refresh IRQs,
  and restores the last two frames’ dirty rectangles into the retired buffer
  with a blocking PPA copy before the next retained draw. This does not change the Rust runtime ABI.
