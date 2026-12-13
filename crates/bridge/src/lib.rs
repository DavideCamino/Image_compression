use std::{collections::HashMap, io, path::PathBuf};

use image_compression_core::{
    Batch, ConversionNotice, ConversionWarning, RowId, RowState, SizeTarget, SizeTargetError,
    SizeUnit, DEFAULT_TARGET_BYTES,
};

#[cxx::bridge(namespace = "image_compression")]
mod ffi {
    enum DesktopState {
        Queued,
        Staged,
        ConversionFailed,
        Saved,
        SaveFailed,
    }

    struct DesktopRow {
        id: u64,
        source: String,
        state: DesktopState,
        detail: String,
        warned: bool,
    }

    enum DesktopWarningKind {
        AnimatedWebpFirstFrame,
        MultipageTiffFirstPage,
        Oversized,
        ConversionFailed,
    }

    struct DesktopWarning {
        source: String,
        kind: DesktopWarningKind,
        target_bytes: u64,
        actual_bytes: u64,
        detail: String,
    }

    struct DesktopPreview {
        width: u32,
        height: u32,
        rgb: Vec<u8>,
    }

    extern "Rust" {
        fn default_target_bytes() -> u64;
        fn parse_target(text: &str, megabytes: bool) -> Result<u64>;

        type DesktopBatch;
        fn new_batch() -> Result<Box<DesktopBatch>>;
        fn add(self: &mut DesktopBatch, path: &[u8]) -> Result<u64>;
        fn remove(self: &mut DesktopBatch, id: u64) -> bool;
        fn convert_row(self: &mut DesktopBatch, id: u64, target_bytes: u64) -> Result<()>;
        fn save(self: &mut DesktopBatch, destination: &[u8]) -> Result<()>;
        fn rows(self: &DesktopBatch) -> Vec<DesktopRow>;
        fn preview(self: &DesktopBatch, id: u64) -> Result<DesktopPreview>;
        fn warnings(self: &DesktopBatch) -> Vec<DesktopWarning>;
        fn has_pending_saves(self: &DesktopBatch) -> bool;
        fn clear_saved(self: &mut DesktopBatch) -> usize;
    }
}

fn default_target_bytes() -> u64 {
    DEFAULT_TARGET_BYTES
}

fn parse_target(text: &str, megabytes: bool) -> Result<u64, SizeTargetError> {
    let unit = if megabytes {
        SizeUnit::Megabytes
    } else {
        SizeUnit::Kilobytes
    };
    SizeTarget::parse(text, unit).map(SizeTarget::bytes)
}

struct DesktopBatch {
    batch: Batch,
    // Bridge IDs are zero-based, increase in insertion order, and are never reused.
    next_id: u64,
    core_ids: HashMap<u64, RowId>,
    desktop_ids: HashMap<RowId, u64>,
}

fn new_batch() -> io::Result<Box<DesktopBatch>> {
    Ok(Box::new(DesktopBatch {
        batch: Batch::new()?,
        next_id: 0,
        core_ids: HashMap::new(),
        desktop_ids: HashMap::new(),
    }))
}

impl DesktopBatch {
    fn add(&mut self, path: &[u8]) -> io::Result<u64> {
        let source = native_path(path)?;
        let id = self.next_id;
        self.next_id = id
            .checked_add(1)
            .ok_or_else(|| io::Error::other("no more batch row IDs are available"))?;
        let core_id = self.batch.add(source);
        self.core_ids.insert(id, core_id);
        self.desktop_ids.insert(core_id, id);
        Ok(id)
    }

    fn remove(&mut self, id: u64) -> bool {
        let Some(core_id) = self.core_ids.remove(&id) else {
            return false;
        };
        self.desktop_ids.remove(&core_id);
        self.batch.remove(core_id)
    }

    fn convert_row(&mut self, id: u64, target_bytes: u64) -> io::Result<()> {
        let target = SizeTarget::from_bytes(target_bytes)
            .map_err(|error| io::Error::new(io::ErrorKind::InvalidInput, error))?;
        if self
            .core_ids
            .get(&id)
            .is_some_and(|&core_id| self.batch.convert_row(core_id, target))
        {
            Ok(())
        } else {
            Err(io::Error::new(
                io::ErrorKind::NotFound,
                format!("batch row {id} does not exist"),
            ))
        }
    }

    fn save(&mut self, destination: &[u8]) -> io::Result<()> {
        self.batch.save(&native_path(destination)?)
    }

    fn rows(&self) -> Vec<ffi::DesktopRow> {
        use ffi::DesktopState;

        self.batch
            .rows()
            .iter()
            .map(|row| {
                let (state, detail) = match row.state() {
                    RowState::Queued => (DesktopState::Queued, String::new()),
                    RowState::Staged => (DesktopState::Staged, String::new()),
                    RowState::ConversionFailed { message } => {
                        (DesktopState::ConversionFailed, message.clone())
                    }
                    RowState::Saved { path } => {
                        (DesktopState::Saved, path.to_string_lossy().into())
                    }
                    RowState::SaveFailed { message } => (DesktopState::SaveFailed, message.clone()),
                };
                ffi::DesktopRow {
                    id: self.desktop_ids[&row.id()],
                    source: row.source().to_string_lossy().into(),
                    state,
                    detail,
                    warned: !row.notices().is_empty(),
                }
            })
            .collect()
    }

    fn preview(&self, id: u64) -> io::Result<ffi::DesktopPreview> {
        let row = self
            .core_ids
            .get(&id)
            .and_then(|core_id| self.batch.rows().iter().find(|row| row.id() == *core_id))
            .ok_or_else(|| io::Error::new(io::ErrorKind::NotFound, "batch row does not exist"))?;
        let pixels = image_compression_core::preview(row.source())?;
        Ok(ffi::DesktopPreview {
            width: pixels.width(),
            height: pixels.height(),
            rgb: pixels.into_raw(),
        })
    }

    fn warnings(&self) -> Vec<ffi::DesktopWarning> {
        self.batch
            .conversion_warnings()
            .map(|warning| {
                use ffi::DesktopWarningKind as Kind;

                let (row, kind, target_bytes, actual_bytes, detail) = match warning {
                    ConversionWarning::Notice { row, notice } => {
                        let (kind, target, actual) = match *notice {
                            ConversionNotice::AnimatedWebpFirstFrame => {
                                (Kind::AnimatedWebpFirstFrame, 0, 0)
                            }
                            ConversionNotice::MultipageTiffFirstPage => {
                                (Kind::MultipageTiffFirstPage, 0, 0)
                            }
                            ConversionNotice::Oversized {
                                target_bytes,
                                actual_bytes,
                            } => (Kind::Oversized, target_bytes, actual_bytes),
                        };
                        (row, kind, target, actual, String::new())
                    }
                    ConversionWarning::Failed { row, message } => {
                        (row, Kind::ConversionFailed, 0, 0, message.to_owned())
                    }
                };
                ffi::DesktopWarning {
                    source: row.source().to_string_lossy().into(),
                    kind,
                    target_bytes,
                    actual_bytes,
                    detail,
                }
            })
            .collect()
    }

    fn has_pending_saves(&self) -> bool {
        self.batch.has_pending_saves()
    }

    fn clear_saved(&mut self) -> usize {
        for row in self.batch.rows() {
            if matches!(row.state(), RowState::Saved { .. }) {
                if let Some(id) = self.desktop_ids.remove(&row.id()) {
                    self.core_ids.remove(&id);
                }
            }
        }
        self.batch.clear_saved()
    }
}

fn native_path(bytes: &[u8]) -> io::Result<PathBuf> {
    #[cfg(unix)]
    {
        // QFile::encodeName supplies native filename bytes, not necessarily UTF-8.
        use std::{ffi::OsStr, os::unix::ffi::OsStrExt};
        Ok(PathBuf::from(OsStr::from_bytes(bytes)))
    }
    #[cfg(not(unix))]
    {
        // Windows sends the UTF-8 representation of a Unicode QString.
        let path = std::str::from_utf8(bytes)
            .map_err(|error| io::Error::new(io::ErrorKind::InvalidInput, error))?;
        Ok(PathBuf::from(path))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_exact_decimal_targets() {
        assert_eq!(parse_target("1", true), Ok(default_target_bytes()));
        assert_eq!(parse_target("0.001", false), Ok(1));
        assert_eq!(
            parse_target("0.0001", false),
            Err(SizeTargetError::FractionalByte)
        );
    }

    #[test]
    fn row_ids_are_stable_and_conversion_failures_are_reported_in_rows() {
        let mut batch = new_batch().unwrap();
        let removed = batch.add(b"").unwrap();
        let failed = batch.add(b"").unwrap();
        assert!(batch.remove(removed));
        assert!(!batch.remove(removed));
        assert_eq!(
            batch.convert_row(removed, 1).unwrap_err().kind(),
            io::ErrorKind::NotFound
        );
        assert_eq!(
            batch.convert_row(failed, 0).unwrap_err().kind(),
            io::ErrorKind::InvalidInput
        );
        batch.convert_row(failed, 1).unwrap();
        let queued = batch.add(b"").unwrap();
        assert_eq!((removed, failed, queued), (0, 1, 2));

        let rows = batch.rows();
        assert_eq!(rows.len(), 2);
        assert_eq!(rows[0].id, failed);
        assert!(rows[0].state == ffi::DesktopState::ConversionFailed);
        assert!(!rows[0].detail.is_empty());
        assert_eq!(rows[1].id, queued);
        assert!(rows[1].state == ffi::DesktopState::Queued);
        let warnings = batch.warnings();
        assert_eq!(warnings.len(), 1);
        assert_eq!(warnings[0].source, rows[0].source);
        assert!(warnings[0].kind == ffi::DesktopWarningKind::ConversionFailed);
        assert_eq!(warnings[0].detail, rows[0].detail);
        assert!(!batch.has_pending_saves());
        assert_eq!(batch.clear_saved(), 0);
    }

    #[test]
    fn staged_notices_survive_a_destination_error() {
        let mut batch = new_batch().unwrap();
        let source = concat!(
            env!("CARGO_MANIFEST_DIR"),
            "/../core/tests/fixtures/alpha.png"
        );
        let id = batch.add(source.as_bytes()).unwrap();
        batch.convert_row(id, 1).unwrap();
        assert!(batch.rows()[0].state == ffi::DesktopState::Staged);
        assert!(batch.rows()[0].warned);
        assert!(batch.has_pending_saves());
        let warnings = batch.warnings();
        assert_eq!(warnings.len(), 1);
        assert_eq!(warnings[0].source, source);
        assert!(warnings[0].kind == ffi::DesktopWarningKind::Oversized);
        assert_eq!(warnings[0].target_bytes, 1);
        assert!(warnings[0].actual_bytes > 1);
        assert!(warnings[0].detail.is_empty());

        let error = batch.save(b"").unwrap_err();
        assert_eq!(error.kind(), io::ErrorKind::InvalidInput);
        let rows = batch.rows();
        assert!(rows[0].state == ffi::DesktopState::SaveFailed);
        assert_eq!(rows[0].detail, error.to_string());
        assert!(rows[0].warned);
        assert!(batch.has_pending_saves());
    }

    #[cfg(unix)]
    #[test]
    fn preserves_non_utf8_unix_paths_but_displays_them_lossily() {
        use std::os::unix::ffi::OsStrExt;

        let mut batch = new_batch().unwrap();
        let path = b"photo-\xff.png";
        batch.add(path).unwrap();
        assert_eq!(batch.batch.rows()[0].source().as_os_str().as_bytes(), path);
        assert_eq!(batch.rows()[0].source, "photo-\u{fffd}.png");
    }
}
