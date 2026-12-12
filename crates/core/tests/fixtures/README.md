# Synthetic conversion fixtures

These contain only generated solid-color pixels and synthetic metadata. Tests
read them directly; no external image tools are needed to run the tests.

| File | Contents |
| --- | --- |
| `orientation-6.jpg` | 32×16 baseline JPEG, red on the left and blue on the right, encoded with GraphicsMagick from an RGB raster. A synthetic EXIF APP1 segment contains orientation 6 and a GPS IFD with invented coordinates. A padded comment makes the input exceed 2,000 bytes without increasing the size of the re-encoded pixels. |
| `alpha.png` | 48×16 RGBA PNG, with three 16-pixel-wide bands: opaque red, fully transparent blue and half-transparent black. Written with PNG chunks and zlib-compressed rows. |
| `two-frames.webp` | Two 16×16 frames, blue then red. Lossless `libwebp` image chunks are wrapped in a `VP8X`/`ANIM` container with two `ANMF` chunks (100 ms each). |
| `two-pages.tiff` | Little-endian RGB TIFF with two linked image directories and uncompressed strips: a green 16×16 first page and a purple 8×8 second page. |
