# Generates the synthetic camera fixtures (see README.md).
from PIL import Image, ImageDraw
PALETTE = [
    (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0),
    (0, 255, 255), (255, 0, 255), (255, 255, 255), (0, 0, 0),
    (255, 128, 0), (128, 0, 255), (128, 128, 128), (0, 128, 64),
]
COLS, ROWS = 4, 3
def grid(w, h):
    im = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(im)
    for r in range(ROWS):
        for c in range(COLS):
            x0, x1 = c * w // COLS, (c + 1) * w // COLS
            y0, y1 = r * h // ROWS, (r + 1) * h // ROWS
            d.rectangle([x0, y0, x1 - 1, y1 - 1], fill=PALETTE[r * COLS + c])
    return im
for (w, h) in [(160, 120), (640, 480), (1280, 720), (1920, 1080)]:
    grid(w, h).save(f"grid_{w}x{h}.jpg", quality=85, subsampling=2, optimize=False, progressive=False)
grid(640, 480).save("grid_640x480_progressive.jpg", quality=85, subsampling=2, progressive=True)
