//! Cargo entry point for the CMake/Qt desktop build.

use std::{
    env,
    ffi::OsString,
    path::Path,
    process::{self, Command},
};

const USAGE: &str = "Usage: cargo xtask build | cargo xtask run [-- <app arguments>]\n\
                     With no arguments, build and launch the app (also available as `cargo run`).";

fn main() {
    match run() {
        Ok(code) => process::exit(code),
        Err(error) => {
            eprintln!("xtask: {error}");
            process::exit(1);
        }
    }
}

fn run() -> Result<i32, String> {
    let mut args = env::args_os().skip(1);
    let task = args.next();
    let mut app_args: Vec<_> = args.collect();
    let launch = match task.as_deref() {
        None => true,
        Some(arg) if arg == "run" => true,
        Some(arg) if arg == "build" && app_args.is_empty() => false,
        Some(arg) if arg == "help" || arg == "--help" || arg == "-h" => {
            println!("{USAGE}");
            return Ok(0);
        }
        _ => return Err(USAGE.into()),
    };
    if app_args.first().is_some_and(|arg| arg == "--") {
        app_args.remove(0);
    }

    let workspace = Path::new(env!("CARGO_MANIFEST_DIR"))
        .parent()
        .expect("xtask is directly inside the workspace");
    let cargo_target = match env::var_os("CARGO_TARGET_DIR") {
        Some(dir) => env::current_dir()
            .map_err(|error| format!("could not resolve CARGO_TARGET_DIR: {error}"))?
            .join(dir),
        None => workspace.join("target"),
    };
    let build = cargo_target.join("xtask/desktop");
    let bin = build.join("bin");

    let mut runtime_directory = OsString::from("CMAKE_RUNTIME_OUTPUT_DIRECTORY:PATH=");
    runtime_directory.push(&bin);
    cmake(
        Command::new("cmake")
            .current_dir(workspace)
            .arg("-S")
            .arg(workspace)
            .arg("-B")
            .arg(&build)
            .args([
                "-G",
                "Ninja",
                "-DCMAKE_BUILD_TYPE=Release",
                "-DBUILD_TESTING=OFF",
                "-DIMAGE_COMPRESSION_STANDALONE=OFF",
                "-D",
            ])
            .arg(runtime_directory),
        "configure",
    )?;
    cmake(
        Command::new("cmake")
            .arg("--build")
            .arg(&build)
            .args(["--target", "image-compression"]),
        "build",
    )?;

    let app = bin.join(format!("image-compression{}", env::consts::EXE_SUFFIX));
    if !launch {
        println!("Built {}", app.display());
        return Ok(0);
    }
    let mut command = Command::new(&app);
    command.args(app_args);
    #[cfg(windows)]
    add_qt_runtime_to_path(&mut command, &build)?;
    let status = command
        .status()
        .map_err(|error| format!("could not launch {}: {error}", app.display()))?;
    Ok(status.code().unwrap_or(1))
}

fn cmake(command: &mut Command, step: &str) -> Result<(), String> {
    let status = command.status().map_err(|error| {
        format!("could not start CMake: {error}. Install CMake and Ninja and put them on PATH.")
    })?;
    if status.success() {
        return Ok(());
    }
    let hint = if step == "configure" {
        " Check that Ninja and Qt 6.8+ Widgets are installed; set CMAKE_PREFIX_PATH to the Qt prefix if needed. On Windows, use an MSYS2 UCRT64 shell with matching Qt and Rust, or a VS 2022 x64 developer prompt with MSVC Qt."
    } else {
        ""
    };
    Err(format!("CMake {step} failed ({status}).{hint}"))
}

#[cfg(windows)]
fn add_qt_runtime_to_path(command: &mut Command, build: &Path) -> Result<(), String> {
    let qt_dir = std::fs::read_to_string(build.join("qt-runtime-dir.txt"))
        .map_err(|error| format!("could not locate the configured Qt DLL directory: {error}"))?;
    let qt_dir = Path::new(qt_dir.trim_end_matches(['\r', '\n'])).to_path_buf();
    let old_path = env::var_os("PATH").unwrap_or_default();
    let path = env::join_paths(std::iter::once(qt_dir).chain(env::split_paths(&old_path)))
        .map_err(|error| format!("could not add the Qt DLL directory to PATH: {error}"))?;
    command.env("PATH", path);
    Ok(())
}
