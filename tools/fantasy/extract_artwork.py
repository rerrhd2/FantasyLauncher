"""Deterministic crops of the user-supplied Fantasy reference sheets (Pillow).

No external services, generated artwork, fonts, or changes to the source JPEGs.
Run again only when intentionally updating the bundled artwork.
"""
from pathlib import Path
import argparse
import hashlib
import json

from PIL import Image, ImageDraw, ImageFilter, ImageOps


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--banners", type=Path, default=Path.home() / "Downloads" / "баннеры.jpeg")
    parser.add_argument("--panel", type=Path, default=Path.home() / "Downloads" / "панель.jpeg")
    args = parser.parse_args()
    output = Path(__file__).resolve().parents[2] / "launcher/resources/fantasy"
    (output / "icons").mkdir(exist_ok=True)
    banners = Image.open(args.banners).convert("RGB")
    panel = Image.open(args.panel).convert("RGB")
    if banners.size != (1493, 640) or panel.size != (1344, 756):
        raise ValueError("Crop coordinates belong to the supplied 1493x640 and 1344x756 reference sheets.")

    hero = banners.crop((22, 22, 985, 455))
    # Remove the baked-in version pill; the launcher draws one at the proper DPI.
    patch = hero.crop((746, 33, 833, 85))
    mask = Image.new("L", patch.size)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, 86, 51), radius=17, fill=255)
    hero.paste(patch, (846, 33), mask.filter(ImageFilter.GaussianBlur(1)))
    hero.save(output / "hero.png", optimize=True)

    # The supplied promo has its old marketing copy baked in at y=369 and below.
    # Keep the actual illustration above it, not a promise of bundled cosmetics.
    promo = banners.crop((1006, 0, 1472, 357)).convert("RGBA")
    alpha = Image.new("L", promo.size, 255)
    draw = ImageDraw.Draw(alpha)
    draw.rectangle((0, 0, 465, 38), fill=0)
    # Preserve the character's hair extending above the rounded card.
    draw.polygon([(87, 38), (96, 19), (128, 8), (164, 2), (203, 6), (212, 38)], fill=255)
    promo.putalpha(alpha)
    promo.save(output / "promo.png", optimize=True)

    # News artwork only: date, headline and arrow remain real accessible widgets.
    # In the reference the latter two headlines describe content not bundled here.
    news_regions = [(168, 515, 330, 616), (469, 515, 655, 616), (819, 515, 981, 615)]
    for index, region in enumerate(news_regions):
        art = banners.crop(region)
        # The small reference arrow is not part of the image in the live UI.
        d = ImageDraw.Draw(art)
        x, y = art.width - 25, art.height - 32
        d.rounded_rectangle((x - 8, y - 8, art.width, art.height), radius=12, fill=(12, 11, 16))
        art.save(output / f"news-{index}.png", optimize=True)

    regions = {
        "home": (151, 355, 198, 403),
        "mods": (429, 356, 462, 401),
        "profile": (652, 356, 699, 402),
        "settings": (935, 355, 984, 402),
    }
    for name, region in regions.items():
        luminance = ImageOps.grayscale(panel.crop(region))
        # Extract the monochrome strokes from the JPEG's dark panel background.
        maximum = max(luminance.getdata())
        alpha = luminance.point(lambda value: max(0, min(255, round((value - 45) * 255 / (maximum - 45)))))
        glyph = Image.new("RGBA", alpha.size, "white")
        glyph.putalpha(alpha)
        canvas = Image.new("RGBA", (52, 52))
        canvas.alpha_composite(glyph, ((52 - glyph.width) // 2, (52 - glyph.height) // 2))
        canvas.save(output / "icons" / f"{name}.png", optimize=True)

    manifest = {
        "source_banners": {"filename": args.banners.name, "sha256": digest(args.banners), "size": list(banners.size)},
        "source_panel": {"filename": args.panel.name, "sha256": digest(args.panel), "size": list(panel.size)},
        "notes": ["Cropped user-supplied artwork; originals are unchanged.",
                  "Baked promo marketing copy and news UI labels are excluded.",
                  "Home, mods, profile and settings masks extracted from the supplied panel.",
                  "Other utility icons are vector UI strokes; application icon is unchanged."],
    }
    (output / "artwork-manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"Extracted supplied artwork into {output}")


if __name__ == "__main__":
    main()
