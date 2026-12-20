# Native boot artwork

The [PocketJS mark](https://github.com/pocket-nexus/pocketjs/blob/main/site/assets/favicon.svg) in `pocketjs-mark.svg` is from Pocket Nexus. Copyright © 2026 Yifeng “Evan” Wang; [MIT license](../../components/pocketjs/pocket_runtime/LICENSE). The native screen uses its original silhouette and colors.

The wordmark and status text are rasterized from Noto Sans SC 2.04. Copyright © 2014–2021 Adobe, with Reserved Font Name “Source”; [SIL OFL 1.1](../../ui/fonts/OFL.txt).

`boot_art.bin` and `boot_art.h` are generated together. To rebuild them from the project root, install Pillow, fontTools and PyMuPDF, then run:

```sh
python tools/boot_art.py --font /path/to/NotoSansSC-VF.ttf
```

A firmware build uses the checked-in artwork; it does not need the font or Python graphics packages.

## Deck Sans fallback

`deck_font.bin` is a 24 px, 4-bit coverage strike of all 30,890 Unicode
mappings in Noto Sans SC 2.04 (weight 400). Copyright © 2014–2021 Adobe,
with Reserved Font Name “Source”; [SIL OFL 1.1](../../ui/fonts/OFL.txt).
The original variable TTF is not needed on the device or for regular builds.
To regenerate the checked-in asset, install `freetype-py` and run:

```sh
python tools/build_deck_font.py --font /path/to/NotoSansSC-VF.ttf
```

The firmware stores this archive once for both orientations. At boot and after
profile changes, it expands only the blocks needed by missing titles and labels,
merges their glyphs into the relevant baked atlases, and installs them before
the first frame. Each slot accepts at most 2,048 extra scalars to bound PSRAM
use. Page turns do not read the card, rasterize text or decompress font data.
