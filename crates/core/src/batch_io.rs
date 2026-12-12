//! Filesystem boundaries for batch conversion and no-clobber publication.

use std::{
    ffi::{OsStr, OsString},
    fs::{self, File},
    io::{self, Read, Write},
    path::{Path, PathBuf},
};

use tempfile::{NamedTempFile, TempDir, TempPath};
use thiserror::Error;

use crate::{convert, decode::MAX_INPUT_BYTES, ConversionError, ConversionNotice, SizeTarget};

pub(crate) fn staging_dir() -> io::Result<TempDir> {
    let mut builder = tempfile::Builder::new();
    builder.prefix("image-compression-");
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        builder.permissions(fs::Permissions::from_mode(0o700));
    }
    builder.tempdir()
}

#[derive(Debug, Error)]
pub(crate) enum StageError {
    #[error("could not read input: {0}")]
    Read(#[source] io::Error),
    #[error("input is not a regular file")]
    NotAFile,
    #[error(transparent)]
    Convert(#[from] ConversionError),
    #[error("could not prepare temporary JPEG: {0}")]
    Stage(#[source] io::Error),
}

pub(crate) fn stage(
    source: &Path,
    target: SizeTarget,
    directory: &Path,
) -> Result<(TempPath, Vec<ConversionNotice>), StageError> {
    let bytes = read_input(source)?;
    let converted = convert(&bytes, target)?;
    let mut staged = NamedTempFile::new_in(directory).map_err(StageError::Stage)?;
    staged
        .write_all(&converted.jpeg)
        .map_err(StageError::Stage)?;
    Ok((staged.into_temp_path(), converted.notices))
}

pub(crate) fn read_input(source: &Path) -> Result<Vec<u8>, StageError> {
    // Reject non-files before opening them (e.g. a pipe that would block).
    checked_size(&fs::metadata(source).map_err(StageError::Read)?)?;
    let file = File::open(source).map_err(StageError::Read)?;
    let size = checked_size(&file.metadata().map_err(StageError::Read)?)?;
    let mut bytes = Vec::with_capacity(size);
    file.take(MAX_INPUT_BYTES as u64 + 1)
        .read_to_end(&mut bytes)
        .map_err(StageError::Read)?;
    if bytes.len() > MAX_INPUT_BYTES {
        return Err(input_too_large());
    }
    Ok(bytes)
}

fn checked_size(metadata: &fs::Metadata) -> Result<usize, StageError> {
    if !metadata.is_file() {
        return Err(StageError::NotAFile);
    }
    if metadata.len() > MAX_INPUT_BYTES as u64 {
        return Err(input_too_large());
    }
    Ok(metadata.len() as usize)
}

fn input_too_large() -> StageError {
    ConversionError::InputSizeLimit {
        max_bytes: MAX_INPUT_BYTES,
    }
    .into()
}

pub(crate) fn output_directory(destination: &Path) -> io::Result<PathBuf> {
    if destination.as_os_str().is_empty() {
        return Err(io::Error::new(
            io::ErrorKind::InvalidInput,
            "no destination was selected",
        ));
    }
    let output = destination.join("Compress");
    let check = || -> io::Result<()> {
        match fs::create_dir(&output) {
            Ok(()) => Ok(()),
            Err(error) if error.kind() == io::ErrorKind::AlreadyExists => {
                // Do not intentionally follow a pre-existing Compress symlink.
                if fs::symlink_metadata(&output)?.file_type().is_dir() {
                    Ok(())
                } else {
                    Err(io::Error::new(
                        io::ErrorKind::NotADirectory,
                        "Compress exists but is not a real directory",
                    ))
                }
            }
            Err(error) => Err(error),
        }
    };
    check().map_err(|error| {
        io::Error::new(
            error.kind(),
            format!("could not use {}: {error}", output.display()),
        )
    })?;
    Ok(output)
}

pub(crate) fn publish(staged: &Path, source: &Path, output: &Path) -> io::Result<PathBuf> {
    // Copy to the destination filesystem first; staging may live on a different
    // volume. A failed copy or sync drops the temp file, never the staged bytes.
    let mut prepared = tempfile::Builder::new()
        .prefix(".image-compression-")
        .tempfile_in(output)?;
    io::copy(&mut File::open(staged)?, prepared.as_file_mut())?;
    prepared.as_file().sync_all()?;

    let stem = source.file_stem().unwrap_or_else(|| OsStr::new("image"));
    for suffix in 1..=u32::MAX {
        let path = output.join(output_name(stem, suffix));
        match prepared.persist_noclobber(&path) {
            Ok(_) => return Ok(path),
            Err(error) if error.error.kind() == io::ErrorKind::AlreadyExists => {
                prepared = error.file
            }
            Err(error) => {
                return Err(io::Error::new(
                    error.error.kind(),
                    format!("could not save {}: {}", path.display(), error.error),
                ))
            }
        }
    }
    Err(io::Error::new(
        io::ErrorKind::AlreadyExists,
        "ran out of unique JPEG names",
    ))
}

fn output_name(stem: &OsStr, suffix: u32) -> OsString {
    let mut name = stem.to_os_string();
    if suffix != 1 {
        name.push(format!(" ({suffix})"));
    }
    name.push(".jpg");
    name
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn concurrent_publishers_do_not_replace_each_others_files() {
        let root = tempfile::tempdir().unwrap();
        let output = output_directory(root.path()).unwrap();
        let first = root.path().join("first.jpg");
        let second = root.path().join("second.jpg");
        fs::write(&first, b"first").unwrap();
        fs::write(&second, b"second").unwrap();
        let stem = Path::new("same.png");
        let barrier = std::sync::Barrier::new(2);
        let (a, b) = std::thread::scope(|scope| {
            let a = scope.spawn(|| {
                barrier.wait();
                publish(&first, stem, &output).unwrap()
            });
            let b = scope.spawn(|| {
                barrier.wait();
                publish(&second, stem, &output).unwrap()
            });
            (a.join().unwrap(), b.join().unwrap())
        });
        assert_ne!(a, b);
        assert_eq!(fs::read(a).unwrap(), b"first");
        assert_eq!(fs::read(b).unwrap(), b"second");
        assert_eq!(fs::read_dir(output).unwrap().count(), 2);
    }

    #[cfg(unix)]
    #[test]
    fn rejects_a_compress_symlink_and_does_not_follow_output_symlinks() {
        let root = tempfile::tempdir().unwrap();
        let outside = tempfile::tempdir().unwrap();
        let output = root.path().join("Compress");
        std::os::unix::fs::symlink(outside.path(), &output).unwrap();
        assert!(output_directory(root.path()).is_err());
        assert_eq!(fs::read_dir(outside.path()).unwrap().count(), 0);
        fs::remove_file(&output).unwrap();
        let output = output_directory(root.path()).unwrap();
        let never_create = outside.path().join("missing.jpg");
        std::os::unix::fs::symlink(&never_create, output.join("same.jpg")).unwrap();
        let bytes = root.path().join("stage.jpg");
        fs::write(&bytes, b"content").unwrap();
        let published = publish(&bytes, Path::new("same.png"), &output).unwrap();
        assert_eq!(published, output.join("same (2).jpg"));
        assert!(!never_create.exists());
        assert_eq!(
            fs::read_link(output.join("same.jpg")).unwrap(),
            never_create
        );
    }
}
