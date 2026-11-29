# Native boot artwork

The [PocketJS mark](https://github.com/pocket-nexus/pocketjs/blob/main/site/assets/favicon.svg) in `pocketjs-mark.svg` is from Pocket Nexus. Copyright © 2026 Yifeng “Evan” Wang; [MIT license](../../components/pocketjs/pocket_runtime/LICENSE). The native screen uses its original silhouette and colors.

The wordmark and status text are rasterized from Noto Sans SC 2.04. Copyright © 2014–2021 Adobe, with Reserved Font Name “Source”; [SIL OFL 1.1](../../ui/fonts/OFL.txt).

`boot_art.bin` and `boot_art.h` are generated together. To rebuild them from the project root, install Pillow, fontTools and PyMuPDF, then run:

```sh
python tools/boot_art.py --font /path/to/NotoSansSC-VF.ttf
```

A firmware build uses the checked-in artwork; it does not need the font or Python graphics packages.
