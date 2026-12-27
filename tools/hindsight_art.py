"""Hindsight's own artwork: the mark, the menu picture, the two buttons and the first-use steps."""
from PIL import Image, ImageDraw, ImageFont

AQUA, AMBER, CORAL = "#3fe0c5", "#ffc05c", "#ff6b5e"
WHITE, SOFT, EDGE = "#f3f7fa", "#9fb0bd", "#2b3a47"
TOP, BOTTOM = (22, 33, 44), (9, 14, 20)
SCALE = 3

MENU_SIZE, OPEN_SIZE, SETUP_SIZE, STEPS_SIZE = (400, 300), (656, 216), (340, 216), (1020, 104)
STEPS = ("First use: press Setup, open the parking screen,", "tap the camera icon and stay there for 1 minute.")


def scaled(*values):
    return tuple(round(value * SCALE) for value in values)


def canvas(size):
    image = Image.new("RGBA", scaled(*size))
    return image, ImageDraw.Draw(image)


def finish(image, size):
    return image.resize(size, Image.Resampling.LANCZOS)


def write(draw, at, text, font_file, size, fill, anchor, limit):
    font = ImageFont.truetype(font_file, size * SCALE)
    if font.getlength(text) > limit * SCALE:
        raise ValueError(f"'{text}' does not fit in this font")
    draw.text(scaled(*at), text, font=font, anchor=anchor, fill=fill)


def stroke(draw, points, fill, width):
    points = [scaled(*point) for point in points]
    draw.line(points, fill=fill, width=round(width * SCALE), joint="curve")
    radius = width * SCALE / 2
    for x, y in (points[0], points[-1]):
        draw.ellipse((x - radius, y - radius, x + radius, y + radius), fill=fill)


def guides(draw, center, top, bottom, near, far, width):
    """The parking guide lines a reversing camera shows: green far away, red close to the bumper."""
    def half(level):   # level 0 is far away, 1 is at the bumper
        return far + (near - far) * level

    def point(side, level):
        return center + side * half(level), top + (bottom - top) * level

    for first, last, color in ((0.0, 0.40, AQUA), (0.40, 0.74, AMBER), (0.74, 1.0, CORAL)):
        for side in (-1, 1):
            steps = [first + (last - first) * i / 12 for i in range(13)]
            stroke(draw, [point(side, level) for level in steps], color, width * (0.7 + 0.5 * last))
    for level, color in ((0.0, AQUA), (0.40, AMBER), (0.74, CORAL)):
        stroke(draw, [point(-1, level), point(1, level)], color, width * (0.7 + 0.5 * level))


def panel(size, outline):
    image, draw = canvas(size)
    width, height = image.size
    for y in range(height):
        level = y / (height - 1)
        draw.line((0, y, width, y), fill=(*(round(a + (b - a) * level) for a, b in zip(TOP, BOTTOM)), 255))
    bounds, radius = (0, 0, width - 1, height - 1), 26 * SCALE
    mask = Image.new("L", image.size)
    ImageDraw.Draw(mask).rounded_rectangle(bounds, radius=radius, fill=255)
    image.putalpha(mask)
    draw.rounded_rectangle(bounds, radius=radius, outline=outline, width=2 * SCALE)
    return image, draw


def mark(draw, x, y, radius):
    draw.ellipse(scaled(x - radius, y - radius, x + radius, y + radius), outline=WHITE, width=round(radius * SCALE / 11))
    guides(draw, x, y - radius * 0.42, y + radius * 0.50, radius * 0.56, radius * 0.20, radius / 11)


def menu_picture(font_file):
    image, draw = canvas(MENU_SIZE)
    mark(draw, 200, 118, 78)
    write(draw, (200, 242), "HINDSIGHT", font_file, 40, WHITE, "mm", 380)
    return finish(image, MENU_SIZE)


def open_button(font_file):
    image, draw = panel(OPEN_SIZE, AQUA)
    write(draw, (36, 92), "Open camera", font_file, 46, WHITE, "lm", 350)
    write(draw, (38, 144), "See behind you", font_file, 28, SOFT, "lm", 340)
    guides(draw, 512, 42, 178, 106, 44, 7)
    return finish(image, OPEN_SIZE)


def setup_button(font_file):
    image, draw = panel(SETUP_SIZE, EDGE)
    draw.ellipse(scaled(36, 34, 78, 76), outline=WHITE, width=4 * SCALE)
    draw.ellipse(scaled(49, 47, 65, 63), fill=CORAL)
    write(draw, (36, 114), "Setup", font_file, 40, WHITE, "lm", 280)
    write(draw, (38, 160), "First use only", font_file, 28, SOFT, "lm", 280)
    return finish(image, SETUP_SIZE)


def steps(font_file):
    image, draw = canvas(STEPS_SIZE)
    for index, line in enumerate(STEPS):
        write(draw, (0, 26 + 50 * index), line, font_file, 35, "#c9d4dc", "lm", STEPS_SIZE[0])
    return finish(image, STEPS_SIZE)
