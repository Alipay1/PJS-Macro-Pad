"""Print the baked UI repertoire or regenerate its OFL subset. See build_deck_font.py for YAML."""
import argparse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCES = ('ui/app.tsx', 'ui/design.ts', 'main/default_macropad.yaml', 'examples/software-deck/macropad.yaml', 'main/mp_system.c', 'main/main.c', 'main/mp_bridge.c')

def glyphs():
    source = ''.join((ROOT / p).read_text(encoding='utf-8') for p in SOURCES) + '向左（按住）工具页向右编辑复制粘贴保存返回上下页：、。•▼‹›✓⌫⇧⇪€£¥'
    return ''.join(sorted({c for c in source if ord(c) > 126}))

if __name__ == '__main__':
    cmd = argparse.ArgumentParser(description=__doc__)
    cmd.add_argument('--subset', type=Path, help='full Noto Sans SC TTF')
    cmd.add_argument('--symbols', type=Path, help='OFL Noto Sans Symbols 2 TTF for the OSK glyphs')
    args = cmd.parse_args()
    if args.subset:
        from fontTools import subset
        from fontTools.ttLib import TTFont
        from fontTools.varLib.instancer import instantiateVariableFont
        font = TTFont(args.subset, recalcTimestamp=False)
        sub = subset.Subsetter()
        sub.populate(text=''.join(map(chr,range(32,127))) + glyphs())
        sub.subset(font)
        if 'fvar' in font: font = instantiateVariableFont(font, {'wght':450}, inplace=True)
        for record in font['name'].names:
            if record.nameID in (1,2,3,4,6,16,17):
                value = 'Regular' if record.nameID in (2,17) else 'DeckSans-Regular' if record.nameID==6 else 'Deck Sans'
                record.string = value.encode(record.getEncoding())
        font.save(ROOT / 'ui/fonts/DeckSans.ttf')
        if args.symbols:
            symbols = TTFont(args.symbols, recalcTimestamp=False)
            symbol_subset = subset.Subsetter()
            symbol_subset.populate(text='⇧⇪⌫€£¥')
            symbol_subset.subset(symbols)
            for record in symbols['name'].names:
                if record.nameID in (1,2,3,4,6,16,17):
                    value = 'Regular' if record.nameID in (2,17) else 'DeckSymbols-Regular' if record.nameID==6 else 'Deck Symbols'
                    record.string = value.encode(record.getEncoding())
            symbols.save(ROOT / 'ui/fonts/DeckSymbols.ttf')
    else:
        print(glyphs())
