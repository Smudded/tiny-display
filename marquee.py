"""Scrolling text, rendered as Pillow images."""
import re

from PIL import Image, ImageColor, ImageDraw, ImageFont

import tinydisplay

EMOJI_FONT = "/System/Library/Fonts/Apple Color Emoji.ttc"
EMOJI_POINTS = 160  # the font is bitmaps, and this is the largest size it has
# Characters that are emoji by default, or any character marked as one with U+FE0F.
EMOJI = re.compile(
    "([\U0001F000-\U0001FAFF⌚⌛⏩-⏬⏰⏳◽◾☔☕♈-♓♿⚓⚡⚪⚫⚽⚾⛄⛅⛎⛔⛪⛲⛳⛵⛺⛽✅✊✋✨❌❎❓-❕❗➕-➗➰➿⬛⬜⭐⭕]|.(?=\uFE0F))"
)


def bold_font(points):
    font = tinydisplay.font(points)
    try:
        font.set_variation_by_name("Bold")
    except (OSError, AttributeError):  # not a variable font
        pass
    return font


def emoji_image(char, height):
    try:
        font = ImageFont.truetype(EMOJI_FONT, EMOJI_POINTS)
    except OSError:
        return None
    image = Image.new("RGBA", (EMOJI_POINTS, EMOJI_POINTS))
    ImageDraw.Draw(image).text((0, EMOJI_POINTS), char, font=font, anchor="ls", embedded_color=True)
    return image.resize((height, height), Image.LANCZOS)


def marquee_image(text, size, points, color, background):
    """The text as one long image that can follow on itself, for a canvas of this size."""
    width, height = size
    font = bold_font(points)
    text = " ".join(text.split())

    pieces, x = [], 0
    for i, part in enumerate(EMOJI.split(text)):
        emoji = emoji_image(part, round(points * 1.05)) if i % 2 else None
        part = part.replace("\uFE0F", "").replace("\u200D", "")
        if part:
            pieces.append((x, part, emoji))
            x += emoji.width if emoji else round(font.getlength(part))

    # Leave a gap before it repeats, and never show the same text twice at once unless it is long.
    length = max(x + points, width)
    length = -(-length // tinydisplay.BLOCK) * tinydisplay.BLOCK
    image = Image.new("RGB", (length, height), ImageColor.getrgb(background))
    draw = ImageDraw.Draw(image)
    baseline = height / 2 - font.getbbox("H", anchor="ls")[1] / 2
    for x, part, emoji in pieces:
        if emoji:
            image.paste(emoji, (x, (height - emoji.height) // 2), emoji)
        else:
            draw.text((x, baseline), part, font=font, fill=color, anchor="ls")
    return image
