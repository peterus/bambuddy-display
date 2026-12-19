# Camera snapshot fixtures (synthetic)

Synthetic JPEGs for `test/test_camera` (the snapshot decoder in
`src/ui/camera_image.*`). No real camera frames: each image is a 4x3 grid of
flat colours (palette and cell layout in `gen_fixtures.py`, mirrored in the
test), so the test can compute the expected colour of every screen pixel
from the scale and crop.

| File | Size | Encoding |
|------|------|----------|
| `grid_160x120.jpg` | 160x120 | baseline, 4:2:0 (narrower than the screen: 1/1 + letterbox) |
| `grid_640x480.jpg` | 640x480 | baseline, 4:2:0 (1/2 = exactly 320x240) |
| `grid_1280x720.jpg` | 1280x720 | baseline, 4:2:0 (1/4 = 320x180, letterbox top/bottom) |
| `grid_1920x1080.jpg` | 1920x1080 | baseline, 4:2:0 (1/4 = 480x270, centre crop) |
| `grid_640x480_progressive.jpg` | 640x480 | progressive (unsupported: error path) |

Truncated, oversized (patched SOF0 dimensions) and garbage inputs are derived
from these in the test itself.

Regenerate (Python 3 + Pillow 12.1.1, quality 85):

    cd test/fixtures/camera && python3 gen_fixtures.py
