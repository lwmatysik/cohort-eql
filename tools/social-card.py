#!/usr/bin/env python3
"""The site's social card (site/img/social-card.png, 1200x630): what a shared link shows in Teams,
Discord, Slack, Mastodon and the rest. Made from the logo and the site's own screenshots, in the
site's colours; run it again when those change.

    python3 tools/social-card.py
"""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "site" / "img" / "social-card.png"
W, H = 1200, 630
BG, BG2 = (15, 16, 38), (23, 26, 61)
TEXT, DIM, GOLD, LINE = (232, 233, 245), (166, 169, 204), (240, 199, 102), (44, 49, 112)


def font(bold: bool, size: int) -> ImageFont.FreeTypeFont:
    for path in (
        f"/usr/share/fonts/noto/NotoSans-{'Bold' if bold else 'Regular'}.ttf",
        f"/usr/share/fonts/truetype/noto/NotoSans-{'Bold' if bold else 'Regular'}.ttf",
        f"/usr/share/fonts/TTF/DejaVuSans{'-Bold' if bold else ''}.ttf",
    ):
        if Path(path).exists():
            return ImageFont.truetype(path, size)
    return ImageFont.load_default(size)


def rounded(im: Image.Image, radius: int) -> Image.Image:
    mask = Image.new("L", im.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, im.width - 1, im.height - 1), radius, fill=255)
    out = im.convert("RGBA")
    out.putalpha(mask)
    return out


def shadowed(card: Image.Image, im: Image.Image, at: tuple[int, int], blur: int = 18) -> None:
    shadow = Image.new("RGBA", (im.width + blur * 4, im.height + blur * 4), (0, 0, 0, 0))
    ImageDraw.Draw(shadow).rounded_rectangle(
        (blur * 2, blur * 2, blur * 2 + im.width, blur * 2 + im.height), 14, fill=(0, 0, 0, 170))
    shadow = shadow.filter(ImageFilter.GaussianBlur(blur))
    card.alpha_composite(shadow, (at[0] - blur * 2 + 6, at[1] - blur * 2 + 10))
    card.alpha_composite(im, at)


def main() -> None:
    card = Image.new("RGBA", (W, H), BG)
    # A soft diagonal wash, like the site's.
    wash = Image.linear_gradient("L").rotate(-35, expand=True).resize((W, H))
    card = Image.composite(Image.new("RGBA", (W, H), BG2), card, wash)
    d = ImageDraw.Draw(card)

    # The app on the right: the 3D map, the buffs overlay over its corner.
    shot = Image.open(ROOT / "site/img/maps-3d-dark.webp").convert("RGB")
    sw = 640
    shot = shot.resize((sw, round(shot.height * sw / shot.width)), Image.LANCZOS)
    shot = rounded(shot, 14)
    ImageDraw.Draw(shot).rounded_rectangle((0, 0, shot.width - 1, shot.height - 1), 14, outline=LINE, width=2)
    shadowed(card, shot, (W - sw + 40, 120))
    buffs = Image.open(ROOT / "site/img/buffs-overlay.webp").convert("RGB")
    bw = 330
    buffs = rounded(buffs.resize((bw, round(buffs.height * bw / buffs.width)), Image.LANCZOS), 12)
    shadowed(card, buffs, (W - sw - 10, 360))

    # The name and what it is, on the left.
    logo = Image.open(ROOT / "packaging/icons/cohort-eql.png").convert("RGBA").resize((104, 104), Image.LANCZOS)
    card.alpha_composite(logo, (64, 70))
    d = ImageDraw.Draw(card)
    d.text((64, 196), "Cohort", font=font(True, 84), fill=TEXT)
    y = 312
    for line in ("Your companion for", "EverQuest Legends"):
        d.text((66, y), line, font=font(True, 38), fill=GOLD)
        y += 50
    y += 18
    for line in ("DPS meter, overlays, buff timers,", "alerts, gear kits, maps and loot -", "read straight from your log."):
        d.text((66, y), line, font=font(False, 26), fill=DIM)
        y += 36
    d.text((66, H - 70), "Linux  ·  Windows  ·  macOS   —   free & open source", font=font(False, 22), fill=TEXT)

    card.convert("RGB").save(OUT, optimize=True)
    print(f"{OUT.relative_to(ROOT)}: {OUT.stat().st_size // 1024} KB")


if __name__ == "__main__":
    main()
