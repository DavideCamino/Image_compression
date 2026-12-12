//! In-process, per-image JPEG conversion. No UI, file writes, or batch state.
#![forbid(unsafe_code)]

mod batch;
mod batch_io;
mod decode;
mod target;

use std::{io, path::Path};

use image::{codecs::jpeg::JpegEncoder, imageops, ExtendedColorType, ImageFormat, RgbImage};
use thiserror::Error;

pub use batch::{Batch, BatchRow, ConversionWarning, RowId, RowState};
pub use target::{SizeTarget, SizeTargetError, SizeUnit, DEFAULT_TARGET_BYTES};

const QUALITIES: [u8; 7] = [90, 85, 80, 75, 70, 65, 60];
const PREVIEW_EDGE: u32 = 1024;

/// Conversion succeeded; these notices do not prevent saving the resulting JPEG.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ConversionNotice {
    AnimatedWebpFirstFrame,
    MultipageTiffFirstPage,
    Oversized {
        target_bytes: u64,
        actual_bytes: u64,
    },
}

#[derive(Debug)]
pub struct ConversionResult {
    pub jpeg: Vec<u8>,
    pub notices: Vec<ConversionNotice>,
}

/// A failure that did not produce a saveable JPEG.
#[derive(Debug, Error)]
pub enum ConversionError {
    #[error("not a supported PNG, JPEG, WebP or TIFF image")]
    UnsupportedFormat,
    #[error("input exceeds the {max_bytes}-byte limit")]
    InputSizeLimit { max_bytes: usize },
    #[error("image dimensions {width} × {height} exceed the supported bounds or are empty")]
    DimensionLimit { width: u32, height: u32 },
    #[error("decoded image exceeds the memory budget")]
    DecodedSizeLimit,
    #[error("decoded pixel data does not match the image headers")]
    InvalidPixelData,
    #[error("JPEG decoding failed: {0}")]
    Jpeg(#[from] jpeg_decoder::Error),
    #[error("image codec error: {0}")]
    Image(#[from] image::ImageError),
    #[error("WebP decoding failed: {0}")]
    WebP(#[from] image_webp::DecodingError),
    #[error("TIFF page inspection failed: {0}")]
    Tiff(#[from] tiff::TiffError),
}

fn decode_input(input: &[u8]) -> Result<(ImageFormat, decode::Decoded), ConversionError> {
    if input.len() > decode::MAX_INPUT_BYTES {
        return Err(ConversionError::InputSizeLimit {
            max_bytes: decode::MAX_INPUT_BYTES,
        });
    }
    let format = image::guess_format(input).map_err(|_| ConversionError::UnsupportedFormat)?;
    Ok((format, decode::decode(input, format)?))
}

/// Read an original using the same codec, orientation and limits as conversion.
/// Return display pixels without changing batch state or writing any files.
pub fn preview(source: &Path) -> io::Result<RgbImage> {
    let bytes = batch_io::read_input(source).map_err(io::Error::other)?;
    let (_, decoded) = decode_input(&bytes).map_err(io::Error::other)?;
    let pixels = decoded.into_oriented_rgb();
    let (width, height) = pixels.dimensions();
    if width.max(height) <= PREVIEW_EDGE {
        return Ok(pixels);
    }
    let (width, height) = dimensions_at(width, height, PREVIEW_EDGE);
    Ok(imageops::thumbnail(&pixels, width, height))
}

/// Validate and convert one image. Detect the format from content, not filename.
/// A valid JPEG already within the cap is returned byte for byte, metadata included.
/// If no encoding fits, return the smallest candidate with an oversized notice.
/// All newly encoded JPEGs omit the source metadata.
pub fn convert(input: &[u8], target: SizeTarget) -> Result<ConversionResult, ConversionError> {
    // Decode even a JPEG within the target before allowing byte-for-byte pass-through.
    let (format, decoded) = decode_input(input)?;
    if format == ImageFormat::Jpeg && input.len() as u64 <= target.bytes() {
        return Ok(ConversionResult {
            jpeg: input.to_vec(),
            notices: Vec::new(),
        });
    }

    let mut notices: Vec<_> = decoded.notice.into_iter().collect();
    let jpeg = best_jpeg(decoded.into_oriented_rgb(), target)?;
    let actual_bytes = jpeg.len() as u64;
    if actual_bytes > target.bytes() {
        notices.push(ConversionNotice::Oversized {
            target_bytes: target.bytes(),
            actual_bytes,
        });
    }
    Ok(ConversionResult { jpeg, notices })
}

fn best_jpeg(original: RgbImage, target: SizeTarget) -> Result<Vec<u8>, image::ImageError> {
    let mut smallest: Option<Vec<u8>> = None;
    if let Some(result) = try_qualities(&original, target, &mut smallest)? {
        return Ok(result);
    }
    let (width, height) = original.dimensions();
    let mut edge = width.max(height);
    while edge > 1 {
        // Recompute the shorter edge from the original aspect ratio to avoid drift.
        edge = (edge * 4 / 5).max(1);
        let (w, h) = dimensions_at(width, height, edge);
        let resized = imageops::resize(&original, w, h, imageops::FilterType::Lanczos3);
        if let Some(result) = try_qualities(&resized, target, &mut smallest)? {
            return Ok(result);
        }
    }
    // QUALITIES is non-empty: at least one successful attempt ran at native size.
    Ok(smallest.expect("non-empty JPEG quality ladder"))
}

fn try_qualities(
    pixels: &RgbImage,
    target: SizeTarget,
    smallest: &mut Option<Vec<u8>>,
) -> Result<Option<Vec<u8>>, image::ImageError> {
    for quality in QUALITIES {
        let mut candidate = Vec::new();
        JpegEncoder::new_with_quality(&mut candidate, quality).encode(
            pixels.as_raw(),
            pixels.width(),
            pixels.height(),
            ExtendedColorType::Rgb8,
        )?;
        if candidate.len() as u64 <= target.bytes() {
            return Ok(Some(candidate));
        }
        if smallest
            .as_ref()
            .is_none_or(|previous| candidate.len() < previous.len())
        {
            *smallest = Some(candidate);
        }
    }
    Ok(None)
}

fn dimensions_at(width: u32, height: u32, edge: u32) -> (u32, u32) {
    let longest = width.max(height);
    let scale = |side: u32| ((side * edge + longest / 2) / longest).max(1);
    (scale(width), scale(height))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn noisy_image() -> RgbImage {
        let mut state = 0x1234_5678u32;
        RgbImage::from_fn(96, 72, |_, _| {
            state = state.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
            let [r, g, b, _] = state.to_be_bytes();
            image::Rgb([r, g, b])
        })
    }

    fn encoded_at(pixels: &RgbImage, quality: u8) -> Vec<u8> {
        let mut bytes = Vec::new();
        JpegEncoder::new_with_quality(&mut bytes, quality)
            .encode(
                pixels.as_raw(),
                pixels.width(),
                pixels.height(),
                ExtendedColorType::Rgb8,
            )
            .unwrap();
        bytes
    }

    #[test]
    fn tries_lower_quality_before_shrinking() {
        let pixels = noisy_image();
        let medium = encoded_at(&pixels, 75);
        assert!(encoded_at(&pixels, 90).len() > medium.len());
        let target = SizeTarget::from_bytes(medium.len() as u64).unwrap();
        let best = best_jpeg(pixels, target).unwrap();
        assert!(best.len() as u64 <= target.bytes());
        let decoded = image::load_from_memory(&best).unwrap();
        assert_eq!((decoded.width(), decoded.height()), (96, 72));
    }

    #[test]
    fn shrinks_proportionally_when_no_native_size_candidate_fits() {
        let pixels = noisy_image();
        let min_native_size = QUALITIES
            .map(|q| encoded_at(&pixels, q).len())
            .into_iter()
            .min()
            .unwrap();
        let target = SizeTarget::from_bytes(min_native_size as u64 - 1).unwrap();
        let best = best_jpeg(pixels, target).unwrap();
        assert!(best.len() as u64 <= target.bytes());
        let decoded = image::load_from_memory(&best).unwrap();
        assert!(decoded.width() < 96);
        assert_eq!(
            (decoded.width(), decoded.height()),
            dimensions_at(96, 72, decoded.width())
        );
    }

    #[test]
    fn refuses_a_truncated_jpeg_even_if_it_fits() {
        let jpeg = encoded_at(&noisy_image(), 85);
        let target = SizeTarget::from_bytes(DEFAULT_TARGET_BYTES).unwrap();
        assert!(convert(&jpeg[..jpeg.len() / 2], target).is_err());
        assert!(convert(&jpeg[..jpeg.len() - 2], target).is_err());
    }

    #[test]
    fn refuses_out_of_bounds_dimensions_even_if_the_jpeg_fits() {
        let jpeg = encoded_at(&RgbImage::new(16_385, 1), 85);
        assert!(matches!(
            convert(&jpeg, SizeTarget::from_bytes(DEFAULT_TARGET_BYTES).unwrap()),
            Err(ConversionError::DimensionLimit {
                width: 16_385,
                height: 1
            })
        ));
    }

    #[test]
    fn scales_the_short_edge_from_the_original_aspect_ratio() {
        assert_eq!(dimensions_at(40, 100, 64), (26, 64));
        assert_eq!(dimensions_at(100, 40, 64), (64, 26));
        assert_eq!(dimensions_at(1, 100, 2), (1, 2));
        assert_eq!(dimensions_at(1, 100, 1), (1, 1));
    }
}
