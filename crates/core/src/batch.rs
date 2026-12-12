//! Batch state machine. A caller owns the batch and runs I/O off its UI thread.

use std::{
    io,
    path::{Path, PathBuf},
};

use tempfile::{TempDir, TempPath};

use crate::{batch_io, ConversionNotice, SizeTarget};

/// Stable for the lifetime of a batch, even when other rows are removed.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct RowId(u64);

#[derive(Debug, PartialEq, Eq)]
pub enum RowState {
    Queued,
    Staged,
    ConversionFailed { message: String },
    Saved { path: PathBuf },
    SaveFailed { message: String },
}

#[derive(Debug)]
struct Staged {
    bytes: TempPath,
    target: SizeTarget,
}

#[derive(Debug)]
pub struct BatchRow {
    id: RowId,
    source: PathBuf,
    state: RowState,
    notices: Vec<ConversionNotice>,
    staged: Option<Staged>,
}

impl BatchRow {
    pub fn id(&self) -> RowId {
        self.id
    }

    pub fn source(&self) -> &Path {
        &self.source
    }

    pub fn state(&self) -> &RowState {
        &self.state
    }

    pub fn notices(&self) -> &[ConversionNotice] {
        &self.notices
    }

    fn convert(&mut self, target: SizeTarget, directory: &Path) {
        if matches!(self.state, RowState::Saved { .. })
            || self
                .staged
                .as_ref()
                .is_some_and(|staged| staged.target == target)
        {
            return;
        }
        self.staged = None;
        self.notices.clear();
        match batch_io::stage(&self.source, target, directory) {
            Ok((bytes, notices)) => {
                self.staged = Some(Staged { bytes, target });
                self.notices = notices;
                self.state = RowState::Staged;
            }
            Err(error) => {
                self.state = RowState::ConversionFailed {
                    message: error.to_string(),
                }
            }
        }
    }

    fn save(&mut self, output: &Path) {
        let Some(staged) = &self.staged else { return };
        match batch_io::publish(&staged.bytes, &self.source, output) {
            Ok(path) => {
                self.staged = None;
                self.state = RowState::Saved { path };
            }
            Err(error) => {
                self.state = RowState::SaveFailed {
                    message: error.to_string(),
                }
            }
        }
    }
}

/// A pre-save warning, annotated with its source row. Only `Failed` means
/// there is no JPEG for that row; `Notice` outputs can still be saved.
#[derive(Debug)]
pub enum ConversionWarning<'a> {
    Notice {
        row: &'a BatchRow,
        notice: &'a ConversionNotice,
    },
    Failed {
        row: &'a BatchRow,
        message: &'a str,
    },
}

#[derive(Debug)]
pub struct Batch {
    rows: Vec<BatchRow>,
    next_id: u64,
    // Drop the rows' temporary paths before removing their containing directory.
    staging: TempDir,
}

impl Batch {
    pub fn new() -> io::Result<Self> {
        Ok(Self {
            rows: Vec::new(),
            next_id: 0,
            staging: batch_io::staging_dir()?,
        })
    }

    pub fn add(&mut self, source: impl Into<PathBuf>) -> RowId {
        let id = RowId(self.next_id);
        self.next_id += 1;
        self.rows.push(BatchRow {
            id,
            source: source.into(),
            state: RowState::Queued,
            notices: Vec::new(),
            staged: None,
        });
        id
    }

    pub fn rows(&self) -> &[BatchRow] {
        &self.rows
    }

    /// Discard this row and its staged output, if any. Never delete a source or saved file.
    pub fn remove(&mut self, id: RowId) -> bool {
        let Some(index) = self.rows.iter().position(|row| row.id == id) else {
            return false;
        };
        self.rows.remove(index);
        true
    }

    /// Convert unsaved rows serially. Retry conversion failures but reuse staged
    /// output at the same target, including after a directory picker cancellation
    /// or failed write. A changed target replaces only unsaved staged outputs.
    pub fn convert(&mut self, target: SizeTarget) {
        for row in &mut self.rows {
            row.convert(target, self.staging.path());
        }
    }

    /// As `convert`, but for one row, so a caller can emit progress between jobs.
    /// Returns false if the ID no longer exists.
    pub fn convert_row(&mut self, id: RowId, target: SizeTarget) -> bool {
        let Some(row) = self.rows.iter_mut().find(|row| row.id == id) else {
            return false;
        };
        row.convert(target, self.staging.path());
        true
    }

    /// Use for the combined warning before the destination picker. Saved rows
    /// are excluded; their notices remain available on the individual rows.
    pub fn conversion_warnings(&self) -> impl Iterator<Item = ConversionWarning<'_>> {
        self.rows
            .iter()
            .filter(|row| !matches!(row.state, RowState::Saved { .. }))
            .flat_map(|row| {
                let failed = match &row.state {
                    RowState::ConversionFailed { message } => {
                        Some(ConversionWarning::Failed { row, message })
                    }
                    _ => None,
                };
                row.notices
                    .iter()
                    .map(move |notice| ConversionWarning::Notice { row, notice })
                    .chain(failed)
            })
    }

    /// True if choosing a destination could save at least one result.
    pub fn has_pending_saves(&self) -> bool {
        self.rows.iter().any(|row| row.staged.is_some())
    }

    /// Publish all unsaved staged results into `destination/Compress`. A canceled
    /// picker should not call this method. If nothing is staged, no path is touched.
    /// Destination setup errors are returned and reflected in each eligible row;
    /// individual file errors are recorded in row state and do not abort the batch.
    pub fn save(&mut self, destination: &Path) -> io::Result<()> {
        if !self.has_pending_saves() {
            return Ok(());
        }
        let output = match batch_io::output_directory(destination) {
            Ok(output) => output,
            Err(error) => {
                for row in &mut self.rows {
                    if row.staged.is_some() {
                        row.state = RowState::SaveFailed {
                            message: error.to_string(),
                        };
                    }
                }
                return Err(error);
            }
        };
        for row in &mut self.rows {
            row.save(&output);
        }
        Ok(())
    }

    /// Remove only rows already published. This never deletes anything on disk
    /// at the chosen destination or any source path.
    pub fn clear_saved(&mut self) -> usize {
        let before = self.rows.len();
        self.rows
            .retain(|row| !matches!(row.state, RowState::Saved { .. }));
        before - self.rows.len()
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;

    #[test]
    fn removing_rows_and_dropping_the_batch_clean_up_private_staging() {
        let source_dir = tempfile::tempdir().unwrap();
        let source = source_dir.path().join("source.png");
        let input = include_bytes!("../tests/fixtures/alpha.png");
        fs::write(&source, input).unwrap();
        let staging_dir = {
            let mut batch = Batch::new().unwrap();
            let staging_dir = batch.staging.path().to_path_buf();
            let first = batch.add(&source);
            let second = batch.add(&source);
            batch.convert(SizeTarget::from_bytes(10_000).unwrap());
            assert_eq!(fs::read_dir(&staging_dir).unwrap().count(), 2);
            assert!(batch.remove(first));
            assert!(!batch.remove(first));
            assert_eq!(batch.rows()[0].id(), second);
            assert_eq!(fs::read_dir(&staging_dir).unwrap().count(), 1);
            staging_dir
        };
        assert!(!staging_dir.exists());
        assert_eq!(fs::read(source).unwrap(), input);
    }

    #[test]
    fn one_row_conversion_can_replace_a_staged_jpeg_at_a_new_target() {
        let source_dir = tempfile::tempdir().unwrap();
        let source = source_dir.path().join("source.png");
        fs::write(&source, include_bytes!("../tests/fixtures/alpha.png")).unwrap();
        let mut batch = Batch::new().unwrap();
        let first = batch.add(&source);
        let second = batch.add(&source);
        assert!(batch.convert_row(first, SizeTarget::from_bytes(10_000).unwrap()));
        assert_eq!(batch.rows()[1].state(), &RowState::Queued);
        assert!(batch.rows()[0].notices().is_empty());
        assert!(batch.convert_row(first, SizeTarget::from_bytes(1).unwrap()));
        assert!(matches!(
            batch.rows()[0].notices(),
            [ConversionNotice::Oversized {
                target_bytes: 1,
                ..
            }]
        ));
        assert_eq!(fs::read_dir(batch.staging.path()).unwrap().count(), 1);
        assert!(batch.remove(second));
        assert!(!batch.convert_row(second, SizeTarget::from_bytes(1).unwrap()));
    }
}
