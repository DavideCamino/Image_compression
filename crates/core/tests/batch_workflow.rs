use std::{fs, path::Path};

use image_compression_core::{Batch, ConversionNotice, ConversionWarning, RowState, SizeTarget};
use tempfile::tempdir;

const JPEG: &[u8] = include_bytes!("fixtures/orientation-6.jpg");
const PNG: &[u8] = include_bytes!("fixtures/alpha.png");
const WEBP: &[u8] = include_bytes!("fixtures/two-frames.webp");

fn target(bytes: u64) -> SizeTarget {
    SizeTarget::from_bytes(bytes).expect("positive byte target")
}

fn assert_jpeg(bytes: &[u8]) {
    assert_eq!(
        image::guess_format(bytes).unwrap(),
        image::ImageFormat::Jpeg
    );
    image::load_from_memory(bytes).expect("saved JPEG should decode");
}

#[test]
fn duplicate_stems_skip_existing_outputs_and_never_overwrite_an_original() {
    let input = tempdir().unwrap();
    let destination = tempdir().unwrap();
    let compress = destination.path().join("Compress");
    fs::create_dir(&compress).unwrap();
    let original = compress.join("photo.jpg");
    let prior_output = compress.join("photo (2).jpg");
    let duplicate = input.path().join("photo.png");
    fs::write(&original, JPEG).unwrap();
    fs::write(&prior_output, b"prior output").unwrap();
    fs::write(&duplicate, PNG).unwrap();

    let mut batch = Batch::new().unwrap();
    let original_id = batch.add(original.clone());
    let duplicate_id = batch.add(duplicate.clone());
    assert_ne!(original_id, duplicate_id);
    assert_eq!(batch.rows().len(), 2);
    assert!(batch
        .rows()
        .iter()
        .all(|row| matches!(row.state(), RowState::Queued)));

    batch.convert(target(JPEG.len() as u64));
    batch.save(destination.path()).unwrap();

    let mut outputs = Vec::new();
    for row in batch.rows() {
        let RowState::Saved { path } = row.state() else {
            panic!("expected a saved result for {}", row.source().display());
        };
        let bytes = fs::read(path).unwrap();
        if row.id() == original_id {
            assert_eq!(row.source(), original.as_path());
            assert_eq!(bytes, JPEG);
        } else {
            assert_eq!(row.id(), duplicate_id);
            assert_eq!(row.source(), duplicate.as_path());
            assert_jpeg(&bytes);
            assert_ne!(bytes, JPEG);
        }
        outputs.push(path.clone());
    }
    outputs.sort();
    assert_eq!(
        outputs,
        [
            compress.join("photo (3).jpg"),
            compress.join("photo (4).jpg")
        ]
    );
    assert_eq!(fs::read(&original).unwrap(), JPEG);
    assert_eq!(fs::read(&prior_output).unwrap(), b"prior output");
    assert_eq!(fs::read(&duplicate).unwrap(), PNG);
    assert_eq!(fs::read_dir(compress).unwrap().count(), 4);
}

#[test]
fn cancel_leaves_jpeg_staged_and_later_save_uses_those_bytes_only_once() {
    let input = tempdir().unwrap();
    let destination = tempdir().unwrap();
    let source = input.path().join("photo.jpg");
    fs::write(&source, JPEG).unwrap();
    let mut batch = Batch::new().unwrap();
    let id = batch.add(source.clone());

    batch.convert(target(JPEG.len() as u64));
    // Canceling the picker means not calling save at all.
    assert_eq!(fs::read_dir(destination.path()).unwrap().count(), 0);
    assert_eq!(fs::read_dir(input.path()).unwrap().count(), 1);
    assert_eq!(fs::read(&source).unwrap(), JPEG);
    assert_eq!(batch.clear_saved(), 0);
    assert!(matches!(batch.rows()[0].state(), RowState::Staged));

    // Retrying at the same target, or going directly to Save, must use staging.
    // Explicitly converting with a different target is a new conversion request.
    fs::write(&source, b"no longer an image").unwrap();
    batch.convert(target(JPEG.len() as u64));
    assert!(matches!(batch.rows()[0].state(), RowState::Staged));
    batch.save(destination.path()).unwrap();
    let output = destination.path().join("Compress/photo.jpg");
    assert_saved(batch.rows()[0].state(), &output);
    assert_eq!(batch.rows()[0].id(), id);
    assert_eq!(fs::read(&output).unwrap(), JPEG);

    batch.convert(target(1));
    batch.save(destination.path()).unwrap();
    assert_saved(batch.rows()[0].state(), &output);
    assert_eq!(fs::read(&output).unwrap(), JPEG);
    assert_eq!(fs::read_dir(output.parent().unwrap()).unwrap().count(), 1);
}

#[test]
fn partial_conversion_keeps_notices_and_retries_only_unsaved_rows() {
    let input = tempdir().unwrap();
    let destination = tempdir().unwrap();
    let corrupt = input.path().join("broken.jpg");
    let animated = input.path().join("animated.webp");
    fs::write(&corrupt, &JPEG[..12]).unwrap();
    fs::write(&animated, WEBP).unwrap();
    let mut batch = Batch::new().unwrap();
    let failed_id = batch.add(corrupt.clone());
    let warned_id = batch.add(animated.clone());

    batch.convert(target(1));
    let failed = batch
        .rows()
        .iter()
        .find(|row| row.id() == failed_id)
        .unwrap();
    assert!(
        matches!(failed.state(), RowState::ConversionFailed { message } if !message.is_empty())
    );
    let warned = batch
        .rows()
        .iter()
        .find(|row| row.id() == warned_id)
        .unwrap();
    assert!(matches!(warned.state(), RowState::Staged));
    let notices = warned.notices().to_vec();
    assert!(notices
        .iter()
        .any(|notice| matches!(notice, ConversionNotice::AnimatedWebpFirstFrame)));

    let warnings: Vec<_> = batch.conversion_warnings().collect();
    assert!(matches!(warnings.as_slice(), [
        ConversionWarning::Failed { row: failed, message },
        ConversionWarning::Notice { row: animated, notice: ConversionNotice::AnimatedWebpFirstFrame },
        ConversionWarning::Notice { row: oversized, notice: ConversionNotice::Oversized { .. } },
    ] if failed.id() == failed_id && !message.is_empty() && animated.id() == warned_id && oversized.id() == warned_id));
    assert!(batch.has_pending_saves());

    let queued_id = batch.add(animated.clone());
    batch.save(destination.path()).unwrap();
    let compress = destination.path().join("Compress");
    let output = compress.join("animated.jpg");
    let bytes = fs::read(&output).unwrap();
    assert_jpeg(&bytes);
    assert!(notices.iter().any(|notice| matches!(notice,
        ConversionNotice::Oversized { target_bytes: 1, actual_bytes } if *actual_bytes == bytes.len() as u64 && *actual_bytes > 1
    )));
    let warned = batch
        .rows()
        .iter()
        .find(|row| row.id() == warned_id)
        .unwrap();
    assert_saved(warned.state(), &output);
    assert_eq!(warned.notices(), notices);
    assert_eq!(batch.conversion_warnings().count(), 1);
    assert!(!batch.has_pending_saves());
    assert_eq!(fs::read_dir(&compress).unwrap().count(), 1);

    assert_eq!(batch.clear_saved(), 1);
    assert_eq!(batch.rows().len(), 2);
    let failed = batch
        .rows()
        .iter()
        .find(|row| row.id() == failed_id)
        .unwrap();
    assert!(matches!(failed.state(), RowState::ConversionFailed { .. }));
    let queued = batch
        .rows()
        .iter()
        .find(|row| row.id() == queued_id)
        .unwrap();
    assert!(matches!(queued.state(), RowState::Queued));
    assert_eq!(fs::read(&output).unwrap(), bytes);
    assert!(batch.remove(queued_id));
    assert!(!batch.remove(queued_id));
    assert_eq!(fs::read(&animated).unwrap(), WEBP);

    fs::write(&corrupt, JPEG).unwrap();
    batch.convert(target(JPEG.len() as u64));
    assert_eq!(batch.rows().len(), 1);
    assert_eq!(batch.rows()[0].id(), failed_id);
    assert!(matches!(batch.rows()[0].state(), RowState::Staged));
    batch.save(destination.path()).unwrap();
    let repaired = compress.join("broken.jpg");
    assert_saved(batch.rows()[0].state(), &repaired);
    assert_eq!(fs::read(repaired).unwrap(), JPEG);
    assert_eq!(fs::read(output).unwrap(), bytes);
    assert_eq!(fs::read_dir(compress).unwrap().count(), 2);
}

#[test]
fn blocked_compress_path_can_be_retried_without_the_source() {
    let input = tempdir().unwrap();
    let destination = tempdir().unwrap();
    let source = input.path().join("retry.jpg");
    let compress = destination.path().join("Compress");
    fs::write(&source, JPEG).unwrap();
    fs::write(&compress, b"not a directory").unwrap();
    let mut batch = Batch::new().unwrap();
    batch.add(source.clone());
    batch.convert(target(JPEG.len() as u64));
    assert!(matches!(batch.rows()[0].state(), RowState::Staged));

    assert!(batch.save(destination.path()).is_err());
    assert!(
        matches!(batch.rows()[0].state(), RowState::SaveFailed { message } if !message.is_empty())
    );
    assert_eq!(batch.clear_saved(), 0);
    assert_eq!(fs::read(&compress).unwrap(), b"not a directory");

    fs::remove_file(source).unwrap();
    fs::remove_file(&compress).unwrap();
    batch.save(destination.path()).unwrap();
    let output = compress.join("retry.jpg");
    assert_saved(batch.rows()[0].state(), &output);
    assert_eq!(fs::read(output).unwrap(), JPEG);
}

#[cfg(target_os = "linux")]
#[test]
fn one_publish_failure_does_not_stop_later_rows_or_duplicate_them_on_retry() {
    let input = tempdir().unwrap();
    let destination = tempdir().unwrap();
    let compress = destination.path().join("Compress");
    fs::create_dir(&compress).unwrap();
    // On Linux filesystems with 255-byte components, the base name fits but the
    // collision suffix cannot be appended. This does not depend on permissions.
    let stem = "x".repeat(251);
    let name = format!("{stem}.jpg");
    let long_source = input.path().join(&name);
    let short_source = input.path().join("short.jpg");
    let collision = compress.join(name);
    let short_output = compress.join("short.jpg");
    fs::write(&long_source, JPEG).unwrap();
    fs::write(&short_source, JPEG).unwrap();
    fs::write(&collision, b"prior output").unwrap();

    let mut batch = Batch::new().unwrap();
    let failed_id = batch.add(long_source.clone());
    let saved_id = batch.add(short_source);
    batch.convert(target(JPEG.len() as u64));
    batch.save(destination.path()).unwrap();
    let failed = batch
        .rows()
        .iter()
        .find(|row| row.id() == failed_id)
        .unwrap();
    assert!(matches!(failed.state(), RowState::SaveFailed { message } if !message.is_empty()));
    let saved = batch
        .rows()
        .iter()
        .find(|row| row.id() == saved_id)
        .unwrap();
    assert_saved(saved.state(), &short_output);
    assert_eq!(fs::read(&short_output).unwrap(), JPEG);
    assert_eq!(fs::read(&collision).unwrap(), b"prior output");
    assert_eq!(fs::read_dir(&compress).unwrap().count(), 2);

    fs::remove_file(long_source).unwrap();
    fs::remove_file(&collision).unwrap();
    batch.save(destination.path()).unwrap();
    let retried = batch
        .rows()
        .iter()
        .find(|row| row.id() == failed_id)
        .unwrap();
    assert_saved(retried.state(), &collision);
    let saved = batch
        .rows()
        .iter()
        .find(|row| row.id() == saved_id)
        .unwrap();
    assert_saved(saved.state(), &short_output);
    assert_eq!(fs::read(collision).unwrap(), JPEG);
    assert_eq!(fs::read(short_output).unwrap(), JPEG);
    assert_eq!(fs::read_dir(compress).unwrap().count(), 2);
}

fn assert_saved(state: &RowState, expected: &Path) {
    assert!(matches!(state, RowState::Saved { path } if path == expected));
}
