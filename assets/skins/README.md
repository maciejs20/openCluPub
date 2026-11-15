# SmartPanel skins – source textures and images

One full-screen image per image skin (`<skin>/800x480.png`, the whole LVGL screen: four 400 × 240 fields, no
repeated tiles of a photo – operator decision 2026-10-11). Black and White are plain colours. Carbon is the only
skin allowed to be a generated pattern (operator 2026-10-15): since 0.3.27 it is a procedural fine 2/2 twill with no
photo source.

| Skin | Source | Licence file |
|---|---|---|
| `carbon` | procedural, `scripts/gen/skin_textures.py` (`make_carbon()`); no third-party material | `carbon/ORIGIN.txt` |
| `concrete` | CC0 1.0, ambientCG: Concrete 030 – https://ambientcg.com/view?id=Concrete030 | `concrete/LICENSE-CC0.txt` |
| `dark-wood` | CC0 1.0, ambientCG: Wood 067 – https://ambientcg.com/view?id=Wood067 | `dark-wood/LICENSE-CC0.txt` |
| `leather` | CC0 1.0, ambientCG: Leather 030 – https://ambientcg.com/view?id=Leather030 | `leather/LICENSE-CC0.txt` |
| `titanium` | CC0 1.0, ambientCG: Metal 009 – https://ambientcg.com/view?id=Metal009 | `titanium/LICENSE-CC0.txt` |

Origin of each file in `<skin>/`:

- `source.jpg` (photo skins only) – the downloaded 2K colour map, downscaled to 1600 px
  (`python3 scripts/gen/skin_textures.py import <skin> <downloaded file>`);
- `800x480.png` – generated once by `python3 scripts/gen/skin_textures.py` (photo skins: scale and crop of the
  seamless texture, flattened blotches, tone for readable white and black content, vignette, dithering; carbon: the
  procedural twill drawn at 4× resolution and box-filtered down, sheen per tow, light falloff, dithering) and
  committed;
- `assets/gen/skin_<skin>.jpg` – made from the PNG by `scripts/gen/smartpanel_skins.py` (JPEG q95, 4:4:4) and
  committed; the build only packs it into `assets.bin`.

`python3 scripts/gen/skin_textures.py preview [<out.png> [<old_carbon.jpg>]]` renders `build/skins-preview.png` (every
skin with its four fields and the separators of the skin table, the OLED, the LEDs and white and black sample labels
and icons; an old carbon JPEG, when given, next to the new one).

The skins used until 0.3.2 (leather, dark-wood, light-wood) were made from Grenton photos and are non-free; they
are kept in `docs/non-free/skins/` and are not used by the build.
