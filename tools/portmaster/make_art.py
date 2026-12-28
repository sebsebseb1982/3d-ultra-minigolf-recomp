#!/usr/bin/env python3
"""Build the cover of the port from two screenshots of the game (needs Pillow).

port/screenshot.png: the game being played, 640x480, as the console shows it.
art/title.png:       its main menu.
port/cover.png:      400x300 on a transparent background, the format of PortMaster
                     covers (muOS box art): the first with the second in front.

Run it again after replacing one of the screenshots; package.py only copies the PNG files.
"""

from __future__ import annotations

from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

HERE = Path(__file__).resolve().parent
SIZE = (400, 300)
SCENE = (0, 0, 640, 480)  # part of the screenshot that is shown: left, top, right, bottom
TITLE = (0, 40, 640, 470)  # the same for the title


def build_cover(screenshot: Image.Image, title: Image.Image) -> Image.Image:
    cover = Image.new("RGBA", SIZE, (0, 0, 0, 0))
    scene = screenshot.convert("RGB").crop(SCENE).resize((372, 279), Image.Resampling.LANCZOS)
    cover.paste(scene, (SIZE[0] - scene.width, 0))

    # The title, framed, with a drop shadow, at the bottom left.
    front = title.convert("RGB").crop(TITLE)
    front = front.resize((208, round(front.height * 208 / front.width)), Image.Resampling.LANCZOS)
    framed = Image.new("RGB", (front.width + 4, front.height + 4), (20, 20, 20))
    framed.paste(front, (2, 2))
    x, y = 6, SIZE[1] - framed.height - 4
    shadow = Image.new("RGBA", SIZE, (0, 0, 0, 0))
    ImageDraw.Draw(shadow).rectangle(
        (x + 4, y + 4, x + framed.width + 3, y + framed.height + 3), fill=(0, 0, 0, 170)
    )
    cover = Image.alpha_composite(cover, shadow.filter(ImageFilter.GaussianBlur(3)))
    cover.paste(framed, (x, y))
    return cover


def main() -> None:
    with Image.open(HERE / "port" / "screenshot.png") as screenshot, Image.open(HERE / "art" / "title.png") as title:
        build_cover(screenshot, title).save(HERE / "port" / "cover.png", optimize=True)


if __name__ == "__main__":
    main()
