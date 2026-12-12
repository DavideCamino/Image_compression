use std::io::Cursor;

use image::{
    codecs::{jpeg::JpegDecoder, tiff::TiffEncoder, webp::WebPEncoder},
    ExtendedColorType, ImageDecoder, ImageEncoder, ImageFormat, Rgb, RgbImage,
};
use image_compression_core::{convert, ConversionNotice, SizeTarget};

const JPEG: &[u8] = include_bytes!("fixtures/orientation-6.jpg");
const PNG: &[u8] = include_bytes!("fixtures/alpha.png");
const WEBP: &[u8] = include_bytes!("fixtures/two-frames.webp");
const TIFF: &[u8] = include_bytes!("fixtures/two-pages.tiff");
const ROOMY_CAP: u64 = 10_000;

fn target(bytes: u64) -> SizeTarget {
    SizeTarget::from_bytes(bytes).expect("positive byte target")
}

fn decode_jpeg(bytes: &[u8]) -> RgbImage {
    assert_eq!(image::guess_format(bytes).unwrap(), ImageFormat::Jpeg);
    image::load_from_memory_with_format(bytes, ImageFormat::Jpeg)
        .expect("output should be a decodable JPEG")
        .into_rgb8()
}

fn assert_pixel_near(image: &RgbImage, x: u32, y: u32, expected: [u8; 3]) {
    let actual = image.get_pixel(x, y).0;
    assert!(
        actual
            .iter()
            .zip(expected)
            .all(|(&actual, expected)| actual.abs_diff(expected) <= 24),
        "pixel ({x}, {y}): expected approximately {expected:?}, got {actual:?}"
    );
}

#[test]
fn jpeg_at_exact_cap_passes_through_with_exif() {
    let result = convert(JPEG, target(JPEG.len() as u64)).expect("valid JPEG at exact target");
    assert!(result.notices.is_empty());
    assert_eq!(result.jpeg.as_slice(), JPEG);

    let mut decoder = JpegDecoder::new(Cursor::new(&result.jpeg)).unwrap();
    assert!(decoder.exif_metadata().unwrap().is_some());
    assert_eq!(decode_jpeg(&result.jpeg).dimensions(), (32, 16));
}

#[test]
fn jpeg_over_cap_is_rotated_and_exif_is_stripped() {
    // The source has a padded comment, so the rewritten JPEG can fit without resizing.
    let cap = 2_000;
    assert!(JPEG.len() as u64 > cap);
    let result = convert(JPEG, target(cap)).expect("re-encoded JPEG");
    assert!(result.notices.is_empty());
    assert!(result.jpeg.len() as u64 <= cap);

    let mut decoder = JpegDecoder::new(Cursor::new(&result.jpeg)).unwrap();
    assert!(decoder.exif_metadata().unwrap().is_none());
    let pixels = decode_jpeg(&result.jpeg);
    assert_eq!(pixels.dimensions(), (16, 32));
    // EXIF orientation 6 rotates 90° clockwise: left becomes top and right bottom.
    assert_pixel_near(&pixels, 8, 8, [224, 32, 32]);
    assert_pixel_near(&pixels, 8, 24, [32, 48, 224]);
}

#[test]
fn png_under_cap_is_reencoded_with_alpha_composited_onto_white() {
    let result = convert(PNG, target(ROOMY_CAP)).expect("converted RGBA PNG");
    assert!(result.notices.is_empty());
    assert!(result.jpeg.len() as u64 <= ROOMY_CAP);
    let pixels = decode_jpeg(&result.jpeg);
    assert_eq!(pixels.dimensions(), (48, 16));

    assert_pixel_near(&pixels, 8, 8, [224, 32, 32]);
    assert_pixel_near(&pixels, 24, 8, [255, 255, 255]);
    // Half-transparent black should be neutral and neither black nor white;
    // allow for either direct channel blending or linear-light blending.
    let [red, green, blue] = pixels.get_pixel(40, 8).0;
    assert!((105..=210).contains(&red), "unexpected gray level: {red}");
    assert!(red.abs_diff(green) <= 8 && red.abs_diff(blue) <= 8);
}

#[test]
fn animated_webp_uses_first_frame_and_reports_omission() {
    let result = convert(WEBP, target(ROOMY_CAP)).expect("converted animated WebP");
    assert!(matches!(
        result.notices.as_slice(),
        [ConversionNotice::AnimatedWebpFirstFrame]
    ));
    assert!(result.jpeg.len() as u64 <= ROOMY_CAP);
    let pixels = decode_jpeg(&result.jpeg);
    assert_eq!(pixels.dimensions(), (16, 16));
    assert_pixel_near(&pixels, 8, 8, [32, 48, 224]);
}

#[test]
fn multipage_tiff_uses_first_page_and_reports_omission() {
    let result = convert(TIFF, target(ROOMY_CAP)).expect("converted multipage TIFF");
    assert!(matches!(
        result.notices.as_slice(),
        [ConversionNotice::MultipageTiffFirstPage]
    ));
    assert!(result.jpeg.len() as u64 <= ROOMY_CAP);
    let pixels = decode_jpeg(&result.jpeg);
    assert_eq!(pixels.dimensions(), (16, 16));
    assert_pixel_near(&pixels, 8, 8, [32, 192, 48]);
}

#[test]
fn single_image_webp_and_tiff_convert_without_omission_notices() {
    let color = [52, 140, 212];
    let source = RgbImage::from_pixel(16, 16, Rgb(color));
    let mut webp = Vec::new();
    let mut tiff = Cursor::new(Vec::new());
    WebPEncoder::new_lossless(&mut webp)
        .write_image(&source, 16, 16, ExtendedColorType::Rgb8)
        .unwrap();
    TiffEncoder::new(&mut tiff)
        .write_image(&source, 16, 16, ExtendedColorType::Rgb8)
        .unwrap();

    for input in [webp, tiff.into_inner()] {
        let result = convert(&input, target(ROOMY_CAP)).unwrap();
        assert!(result.notices.is_empty());
        let pixels = decode_jpeg(&result.jpeg);
        assert_eq!(pixels.dimensions(), (16, 16));
        assert_pixel_near(&pixels, 8, 8, color);
    }
}

#[test]
fn corrupt_jpeg_under_cap_is_not_passed_through() {
    // Keep the JPEG signature, but end partway through the first segment.
    let truncated = &JPEG[..12];
    assert_eq!(image::guess_format(truncated).unwrap(), ImageFormat::Jpeg);
    assert!(convert(truncated, target(ROOMY_CAP)).is_err());
}

#[test]
fn unrecognized_input_is_rejected() {
    assert!(convert(b"not an image", target(ROOMY_CAP)).is_err());
}

#[test]
fn impossible_cap_returns_a_valid_jpeg_with_actual_size_notice() {
    let cap = 1;
    let result = convert(PNG, target(cap)).expect("oversized fallback JPEG");
    let actual = result.jpeg.len() as u64;
    assert!(actual > cap);
    assert!(matches!(
        result.notices.as_slice(),
        [ConversionNotice::Oversized { target_bytes, actual_bytes }]
            if *target_bytes == cap && *actual_bytes == actual
    ));
    decode_jpeg(&result.jpeg);
}
