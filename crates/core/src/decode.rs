use std::io::Cursor;

use image::{
    codecs::{png::PngDecoder, tiff::TiffDecoder},
    metadata::Orientation,
    DynamicImage, GrayImage, ImageBuffer, ImageDecoder, ImageFormat, Limits, Rgb, RgbImage,
    RgbaImage,
};
use jpeg_decoder::{Decoder as JpegDecoder, PixelFormat};

use crate::{ConversionError, ConversionNotice};

type Result<T> = std::result::Result<T, ConversionError>;

pub(crate) const MAX_INPUT_BYTES: usize = 128 * 1024 * 1024;
const MAX_EDGE: u32 = 16_384;
const MAX_PIXELS: u64 = 64_000_000;
const DECODER_MAX_ALLOC: usize = 512 * 1024 * 1024;

pub(crate) struct Decoded {
    pixels: DynamicImage,
    orientation: Orientation,
    pub(crate) notice: Option<ConversionNotice>,
}

impl Decoded {
    pub(crate) fn into_oriented_rgb(self) -> RgbImage {
        let pixels = if self.pixels.color().has_alpha() {
            let rgba = self.pixels.into_rgba8();
            RgbImage::from_fn(rgba.width(), rgba.height(), |x, y| {
                let [r, g, b, alpha] = rgba.get_pixel(x, y).0;
                let alpha = u16::from(alpha);
                Rgb([r, g, b].map(|channel| {
                    ((u16::from(channel) * alpha + 255 * (255 - alpha) + 127) / 255) as u8
                }))
            })
        } else {
            self.pixels.into_rgb8()
        };
        let mut pixels = DynamicImage::ImageRgb8(pixels);
        pixels.apply_orientation(self.orientation);
        pixels.into_rgb8()
    }
}

pub(crate) fn decode(input: &[u8], format: ImageFormat) -> Result<Decoded> {
    let input = Cursor::new(input);
    match format {
        ImageFormat::Jpeg => decode_jpeg(input.into_inner()),
        ImageFormat::Png => decode_image(PngDecoder::with_limits(input, limits())?, None),
        ImageFormat::WebP => decode_webp(input),
        ImageFormat::Tiff => {
            // Inspect the next-IFD pointer without decoding or traversing later pages.
            let mut decoder = tiff::decoder::Decoder::new(input.clone())?;
            let (width, height) = decoder.dimensions()?;
            check_dimensions(width, height)?;
            let notice = decoder
                .more_images()
                .then_some(ConversionNotice::MultipageTiffFirstPage);
            decode_image(TiffDecoder::new(input)?, notice)
        }
        _ => Err(ConversionError::UnsupportedFormat),
    }
}

fn decode_image(
    mut decoder: impl ImageDecoder,
    notice: Option<ConversionNotice>,
) -> Result<Decoded> {
    let (width, height) = decoder.dimensions();
    check_dimensions(width, height)?;
    if decoder.total_bytes() > DECODER_MAX_ALLOC as u64 {
        return Err(ConversionError::DecodedSizeLimit);
    }
    decoder.set_limits(limits())?;
    let orientation = decoder.orientation()?;
    let pixels = DynamicImage::from_decoder(decoder)?;
    Ok(Decoded {
        pixels,
        orientation,
        notice,
    })
}

fn decode_jpeg(input: &[u8]) -> Result<Decoded> {
    // Use a decoder that requires the end-of-image marker. A lenient decoder
    // could allow a truncated file through the byte-for-byte pass-through path.
    let mut decoder = JpegDecoder::new(input);
    decoder.set_max_decoding_buffer_size(DECODER_MAX_ALLOC);
    decoder.read_info()?;
    let info = decoder.info().ok_or(ConversionError::InvalidPixelData)?;
    let (width, height) = (u32::from(info.width), u32::from(info.height));
    check_dimensions(width, height)?;
    let buffer = decoder.decode()?;
    let orientation = decoder
        .exif_data()
        .and_then(Orientation::from_exif_chunk)
        .unwrap_or(Orientation::NoTransforms);
    let pixels = match info.pixel_format {
        PixelFormat::L8 => GrayImage::from_raw(width, height, buffer).map(DynamicImage::ImageLuma8),
        PixelFormat::L16 => {
            let gray = buffer
                .as_chunks::<2>()
                .0
                .iter()
                .copied()
                .map(u16::from_ne_bytes)
                .collect::<Vec<_>>();
            ImageBuffer::from_raw(width, height, gray).map(DynamicImage::ImageLuma16)
        }
        PixelFormat::RGB24 => {
            RgbImage::from_raw(width, height, buffer).map(DynamicImage::ImageRgb8)
        }
        PixelFormat::CMYK32 => {
            let rgb = buffer
                .as_chunks::<4>()
                .0
                .iter()
                .flat_map(|p| {
                    let white = u16::from(255 - p[3]);
                    [p[0], p[1], p[2]].map(|ink| ((u16::from(255 - ink) * white + 127) / 255) as u8)
                })
                .collect::<Vec<_>>();
            RgbImage::from_raw(width, height, rgb).map(DynamicImage::ImageRgb8)
        }
    }
    .ok_or(ConversionError::InvalidPixelData)?;
    Ok(Decoded {
        pixels,
        orientation,
        notice: None,
    })
}

fn decode_webp(input: Cursor<&[u8]>) -> Result<Decoded> {
    let mut decoder = image_webp::WebPDecoder::new(input)?;
    let (width, height) = decoder.dimensions();
    check_dimensions(width, height)?;
    decoder.set_memory_limit(DECODER_MAX_ALLOC);
    let orientation = decoder
        .exif_metadata()?
        .as_deref()
        .and_then(|exif| {
            Orientation::from_exif_chunk(exif.strip_prefix(b"Exif\0\0").unwrap_or(exif))
        })
        .unwrap_or(Orientation::NoTransforms);
    let size = decoder
        .output_buffer_size()
        .filter(|size| *size <= DECODER_MAX_ALLOC)
        .ok_or(ConversionError::DecodedSizeLimit)?;
    let mut buffer = vec![0; size];
    if decoder.is_animated() {
        decoder.read_frame(&mut buffer)?;
    } else {
        decoder.read_image(&mut buffer)?;
    }
    let pixels = if decoder.has_alpha() {
        RgbaImage::from_raw(width, height, buffer).map(DynamicImage::ImageRgba8)
    } else {
        RgbImage::from_raw(width, height, buffer).map(DynamicImage::ImageRgb8)
    }
    .ok_or(ConversionError::InvalidPixelData)?;
    let notice = (decoder.num_frames() > 1).then_some(ConversionNotice::AnimatedWebpFirstFrame);
    Ok(Decoded {
        pixels,
        orientation,
        notice,
    })
}

fn check_dimensions(width: u32, height: u32) -> Result<()> {
    if width == 0
        || height == 0
        || width > MAX_EDGE
        || height > MAX_EDGE
        || u64::from(width) * u64::from(height) > MAX_PIXELS
    {
        return Err(ConversionError::DimensionLimit { width, height });
    }
    Ok(())
}

fn limits() -> Limits {
    let mut limits = Limits::default();
    limits.max_image_width = Some(MAX_EDGE);
    limits.max_image_height = Some(MAX_EDGE);
    limits.max_alloc = Some(DECODER_MAX_ALLOC as u64);
    limits
}
