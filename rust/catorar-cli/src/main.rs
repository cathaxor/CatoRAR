//! CatoRAR Pure Rust Command-Line Companion (`catorar-cli.exe`).
//! Shares 100% of `catorar-engine` (Rust codecs, 7-Zip COM FFI, ExtractionGuard, Hasher).

use catorar_engine::detector::{detect_file, infer_creation_format_from_path};
use catorar_engine::engine::ArchiveEngine;
use catorar_engine::hasher;
use catorar_engine::security::ExtractionGuard;
use catorar_engine::types::{
    ArchiveFormat, CompressionLevel, CreateOptions, EncryptionMethod, ExtractOptions,
    OverwritePolicy, APP_DEVELOPER, APP_NAME, APP_VERSION, APP_WEBSITE,
};
use std::io::{self, Write};
use std::path::{Path, PathBuf};
use std::process::ExitCode;

fn print_help() {
    println!(
        "{APP_NAME} CLI v{APP_VERSION} (100% Rust Engine) — {APP_DEVELOPER} ({APP_WEBSITE})\n\n\
Usage:\n  \
catorar-cli <command> [arguments] [options]\n\n\
Commands:\n  \
add <archive> <input1> [input2...]   Create an archive (ZIP, 7Z, TAR.*, GZ, BZ2, XZ, ZST, LZ4, WIM)\n  \
extract <archive> [--output <dir>]   Safely extract archive (Zip Slip & archive-bomb protected)\n  \
list <archive>                       List archive entries\n  \
test <archive>                       Verify archive integrity\n  \
info <archive>                       Show detailed archive metadata & format detection\n  \
hash <file>                          Compute CRC32 and SHA-256 checksums\n  \
convert <src> <dst>                  Convert archive to another writable format\n  \
benchmark [--threads N]              Run real Rust codec compression/decompression benchmarks\n  \
formats                              Display format capability matrix\n\n\
Options:\n  \
-o, --output <dir>                   Destination folder for extraction\n  \
-p, --password <pass>                Archive password (or --ask-password for masked prompt)\n  \
--ask-password                       Prompt securely on console without echoing\n  \
--level <0|1|3|5|7|9>                Compression level (Store..Ultra)\n  \
--encrypt <none|aes256|zipcrypto>    Encryption algorithm\n  \
--encrypt-headers                    Encrypt filenames/headers (7Z)\n  \
--threads <N>                        CPU thread count\n  \
--split <MB>                         Split into volumes of N MiB (7Z/ZIP)\n  \
--overwrite <ask|all|skip|rename|older>\n  \
--test-after                         Verify archive integrity after creation\n  \
--json                               Emit machine-readable JSON output\n  \
-v, --version                        Show version & backend details\n  \
-h, --help                           Show this help"
    );
}

#[cfg(windows)]
fn prompt_password_masked(prompt: &str) -> Option<String> {
    use windows_sys::Win32::System::Console::{
        GetConsoleMode, GetStdHandle, SetConsoleMode, ENABLE_ECHO_INPUT, STD_INPUT_HANDLE,
    };
    eprint!("{prompt}");
    let _ = io::stderr().flush();
    unsafe {
        let h = GetStdHandle(STD_INPUT_HANDLE);
        let mut mode: u32 = 0;
        let has_mode = GetConsoleMode(h, &mut mode) != 0;
        if has_mode {
            SetConsoleMode(h, mode & !ENABLE_ECHO_INPUT);
        }
        let mut line = String::new();
        let res = io::stdin().read_line(&mut line);
        if has_mode {
            SetConsoleMode(h, mode);
        }
        eprintln!();
        res.ok().map(|_| line.trim_end_matches(&['\r', '\n'][..]).to_string())
    }
}

#[cfg(not(windows))]
fn prompt_password_masked(prompt: &str) -> Option<String> {
    eprint!("{prompt}");
    let _ = io::stderr().flush();
    let mut line = String::new();
    io::stdin().read_line(&mut line).ok()?;
    Some(line.trim_end_matches(&['\r', '\n'][..]).to_string())
}

fn parse_level(v: &str) -> CompressionLevel {
    match v {
        "0" | "store" => CompressionLevel::Store,
        "1" | "fastest" => CompressionLevel::Fastest,
        "3" | "fast" => CompressionLevel::Fast,
        "7" | "max" | "maximum" => CompressionLevel::Maximum,
        "9" | "ultra" => CompressionLevel::Ultra,
        _ => CompressionLevel::Normal,
    }
}

fn main() -> ExitCode {
    ExtractionGuard::harden_process_dll_search_order();
    let args: Vec<String> = std::env::args().skip(1).collect();
    if args.is_empty() || args.iter().any(|a| a == "-h" || a == "--help") {
        print_help();
        return ExitCode::SUCCESS;
    }

    let json_mode = args.iter().any(|a| a == "--json");
    let engine = ArchiveEngine::new();

    if args.iter().any(|a| a == "-v" || a == "--version") {
        if json_mode {
            println!(
                "{}",
                serde_json::to_string_pretty(&serde_json::json!({
                    "app": APP_NAME,
                    "version": APP_VERSION,
                    "engine": "Rust (catorar-engine)",
                    "developer": APP_DEVELOPER,
                    "website": APP_WEBSITE,
                    "backends": engine.backend_statuses(),
                }))
                .unwrap()
            );
        } else {
            println!("{APP_NAME} CLI v{APP_VERSION} (Rust Engine) — {APP_DEVELOPER} ({APP_WEBSITE})");
            for b in engine.backend_statuses() {
                println!(
                    "  Backend: {} [{}] ({}) — {}",
                    b.name,
                    if b.available { "Available" } else { "Unavailable" },
                    b.version,
                    b.detail
                );
            }
        }
        return ExitCode::SUCCESS;
    }

    let cmd = args[0].to_ascii_lowercase();
    let mut positional: Vec<String> = Vec::new();
    let mut output_dir = String::new();
    let mut password = String::new();
    let mut ask_password = false;
    let mut level = CompressionLevel::Normal;
    let mut encryption = EncryptionMethod::None;
    let mut encrypt_headers = false;
    let mut threads: u32 = 0;
    let mut split_mb: u64 = 0;
    let mut overwrite = OverwritePolicy::OverwriteAll;
    let mut test_after = false;

    let mut i = 1;
    while i < args.len() {
        let a = &args[i];
        match a.as_str() {
            "--json" => {}
            "--ask-password" => ask_password = true,
            "--encrypt-headers" => encrypt_headers = true,
            "--test-after" => test_after = true,
            "-o" | "--output" if i + 1 < args.len() => {
                i += 1;
                output_dir = args[i].clone();
            }
            "-p" | "--password" if i + 1 < args.len() => {
                i += 1;
                password = args[i].clone();
            }
            "--level" if i + 1 < args.len() => {
                i += 1;
                level = parse_level(&args[i].to_ascii_lowercase());
            }
            "--encrypt" if i + 1 < args.len() => {
                i += 1;
                encryption = match args[i].to_ascii_lowercase().as_str() {
                    "aes256" | "aes" => EncryptionMethod::Aes256,
                    "zipcrypto" => EncryptionMethod::ZipCrypto,
                    _ => EncryptionMethod::None,
                };
            }
            "--threads" if i + 1 < args.len() => {
                i += 1;
                threads = args[i].parse().unwrap_or(0);
            }
            "--split" if i + 1 < args.len() => {
                i += 1;
                split_mb = args[i].parse().unwrap_or(0);
            }
            "--overwrite" if i + 1 < args.len() => {
                i += 1;
                overwrite = match args[i].to_ascii_lowercase().as_str() {
                    "skip" => OverwritePolicy::SkipExisting,
                    "rename" => OverwritePolicy::AutoRename,
                    "older" => OverwritePolicy::ReplaceOlder,
                    "ask" => OverwritePolicy::Ask,
                    _ => OverwritePolicy::OverwriteAll,
                };
            }
            _ => positional.push(a.clone()),
        }
        i += 1;
    }

    if ask_password && password.is_empty() {
        if let Some(p) = prompt_password_masked("Password: ") {
            password = p;
        }
    }

    match cmd.as_str() {
        "formats" => {
            let caps = engine.format_capabilities();
            if json_mode {
                println!("{}", serde_json::to_string_pretty(&caps).unwrap());
            } else {
                println!("{:<10} {:<7} {:<7} {:<8} {:<24} {}", "FORMAT", "OPEN", "CREATE", "ENCRYPT", "BACKEND", "NOTES");
                for c in caps {
                    println!(
                        "{:<10} {:<7} {:<7} {:<8} {:<24} {}",
                        c.id,
                        if c.can_open { "Yes" } else { "No" },
                        if c.can_create { "Yes" } else { "No" },
                        if c.can_encrypt { "Yes" } else { "No" },
                        c.preferred_backend,
                        c.notes
                    );
                }
            }
            ExitCode::SUCCESS
        }
        "hash" => {
            if positional.is_empty() {
                eprintln!("Error: missing file path for 'hash'");
                return ExitCode::from(2);
            }
            match hasher::hash_file(Path::new(&positional[0]), None, None) {
                Ok(h) => {
                    if json_mode {
                        println!("{}", serde_json::to_string_pretty(&h).unwrap());
                    } else {
                        println!("File:   {}", positional[0]);
                        println!("Size:   {} bytes", h.bytes_processed);
                        println!("CRC32:  {}", h.crc32_hex);
                        println!("SHA256: {}", h.sha256_hex);
                    }
                    ExitCode::SUCCESS
                }
                Err(e) => {
                    eprintln!("Error [{}]: {} {}", e.code, e.message, e.detail);
                    ExitCode::from(1)
                }
            }
        }
        "benchmark" => match ArchiveEngine::run_benchmark(threads, 16 * 1024 * 1024, None, None) {
            Ok(results) => {
                if json_mode {
                    println!("{}", serde_json::to_string_pretty(&results).unwrap());
                } else {
                    println!("{:<32} {:>7} {:>12} {:>12} {:>8}", "ALGORITHM", "THREADS", "COMPRESS", "DECOMPRESS", "RATIO");
                    for r in results {
                        println!(
                            "{:<32} {:>7} {:>9.1} MB/s {:>9.1} MB/s {:>7.1}%",
                            r.method_name,
                            r.threads_used,
                            r.compress_mb_per_sec,
                            r.decompress_mb_per_sec,
                            r.compression_ratio_percent
                        );
                    }
                }
                ExitCode::SUCCESS
            }
            Err(e) => {
                eprintln!("Error [{}]: {}", e.code, e.message);
                ExitCode::from(1)
            }
        },
        "info" => {
            if positional.is_empty() {
                eprintln!("Error: missing archive path for 'info'");
                return ExitCode::from(2);
            }
            let p = Path::new(&positional[0]);
            let det = detect_file(p);
            match engine.open_and_list(p, &password, None, None) {
                Ok((info, _)) => {
                    if json_mode {
                        println!(
                            "{}",
                            serde_json::to_string_pretty(&serde_json::json!({ "detection": det, "info": info })).unwrap()
                        );
                    } else {
                        println!("Archive:      {}", info.file_path);
                        println!("Format:       {} ({})", info.format_name, det.signature_description);
                        println!("Backend:      {}", info.backend_name);
                        println!("Physical:     {} bytes", info.physical_size);
                        println!("Uncompressed: {} bytes", info.total_uncompressed_size);
                        println!("Files / Dirs: {} / {}", info.file_count, info.directory_count);
                        println!("Solid:        {}", if info.is_solid { "Yes" } else { "No" });
                        println!("Encrypted:    {}", if info.has_encrypted_entries { "Yes" } else { "No" });
                    }
                    ExitCode::SUCCESS
                }
                Err(e) => {
                    eprintln!("Error [{}]: {} {}", e.code, e.message, e.detail);
                    ExitCode::from(1)
                }
            }
        }
        "list" => {
            if positional.is_empty() {
                eprintln!("Error: missing archive path for 'list'");
                return ExitCode::from(2);
            }
            match engine.open_and_list(Path::new(&positional[0]), &password, None, None) {
                Ok((info, entries)) => {
                    if json_mode {
                        println!(
                            "{}",
                            serde_json::to_string_pretty(&serde_json::json!({ "info": info, "entries": entries })).unwrap()
                        );
                    } else {
                        println!("{:>12} {:>12} {:>8}  {}", "SIZE", "PACKED", "CRC32", "PATH");
                        for e in entries {
                            let crc = if e.has_crc { format!("{:08X}", e.crc32) } else { "--------".into() };
                            println!("{:>12} {:>12} {:>8}  {}", e.uncompressed_size, e.compressed_size, crc, e.path);
                        }
                    }
                    ExitCode::SUCCESS
                }
                Err(e) => {
                    eprintln!("Error [{}]: {} {}", e.code, e.message, e.detail);
                    ExitCode::from(1)
                }
            }
        }
        "test" => {
            if positional.is_empty() {
                eprintln!("Error: missing archive path for 'test'");
                return ExitCode::from(2);
            }
            match engine.test(Path::new(&positional[0]), &password, None, None, None) {
                Ok(rep) => {
                    if json_mode {
                        println!("{}", serde_json::to_string_pretty(&rep).unwrap());
                    } else {
                        println!(
                            "Result: {} (entries tested: {}, failed: {}, bytes: {}, backend: {})",
                            if rep.passed { "PASSED" } else { "FAILED" },
                            rep.entries_tested,
                            rep.entries_failed,
                            rep.bytes_verified,
                            rep.backend_name
                        );
                        for err in &rep.errors {
                            eprintln!("  - {err}");
                        }
                    }
                    if rep.passed { ExitCode::SUCCESS } else { ExitCode::from(3) }
                }
                Err(e) => {
                    eprintln!("Error [{}]: {} {}", e.code, e.message, e.detail);
                    ExitCode::from(1)
                }
            }
        }
        "extract" => {
            if positional.is_empty() {
                eprintln!("Error: missing archive path for 'extract'");
                return ExitCode::from(2);
            }
            let dest = if output_dir.is_empty() {
                std::env::current_dir()
                    .unwrap_or_else(|_| PathBuf::from("."))
                    .to_string_lossy()
                    .into_owned()
            } else {
                output_dir
            };
            let opts = ExtractOptions {
                destination_dir: dest.clone(),
                overwrite_policy: overwrite,
                password,
                ..Default::default()
            };
            let err = engine.extract(Path::new(&positional[0]), &opts, None, None, None, None);
            if err.ok() {
                if json_mode {
                    println!("{}", serde_json::json!({ "ok": true, "destination": dest }));
                } else {
                    println!("Extracted successfully to: {dest}");
                }
                ExitCode::SUCCESS
            } else {
                if json_mode {
                    println!("{}", serde_json::json!({ "ok": false, "error": err }));
                } else {
                    eprintln!("Error [{}]: {} {}", err.code, err.message, err.detail);
                }
                ExitCode::from(1)
            }
        }
        "add" => {
            if positional.len() < 2 {
                eprintln!("Error: usage: catorar-cli add <archive> <input1> [input2...]");
                return ExitCode::from(2);
            }
            let out = positional[0].clone();
            let inputs: Vec<PathBuf> = positional[1..].iter().map(PathBuf::from).collect();
            let fmt = infer_creation_format_from_path(Path::new(&out));
            if matches!(fmt, ArchiveFormat::Rar | ArchiveFormat::Rar5) {
                eprintln!("Error [4003]: RAR/RAR5 creation is permanently disabled (proprietary format).");
                return ExitCode::from(4);
            }
            let enc = if !password.is_empty() && encryption == EncryptionMethod::None {
                EncryptionMethod::Aes256
            } else {
                encryption
            };
            let opts = CreateOptions {
                output_path: out.clone(),
                format: fmt,
                level,
                thread_count: threads,
                split_volume_bytes: split_mb.saturating_mul(1024 * 1024),
                password,
                encryption: enc,
                encrypt_headers,
                test_after_creation: test_after,
                ..Default::default()
            };
            let err = engine.create(&inputs, &opts, None, None);
            if err.ok() {
                if json_mode {
                    println!("{}", serde_json::json!({ "ok": true, "archive": out }));
                } else {
                    println!("Created archive: {out}");
                }
                ExitCode::SUCCESS
            } else {
                if json_mode {
                    println!("{}", serde_json::json!({ "ok": false, "error": err }));
                } else {
                    eprintln!("Error [{}]: {} {}", err.code, err.message, err.detail);
                }
                ExitCode::from(1)
            }
        }
        "convert" => {
            if positional.len() < 2 {
                eprintln!("Error: usage: catorar-cli convert <source> <target>");
                return ExitCode::from(2);
            }
            let dst = positional[1].clone();
            let opts = CreateOptions {
                output_path: dst.clone(),
                format: infer_creation_format_from_path(Path::new(&dst)),
                level,
                thread_count: threads,
                test_after_creation: test_after,
                ..Default::default()
            };
            let err = engine.convert_archive(Path::new(&positional[0]), &opts, &password, None, None, None);
            if err.ok() {
                println!("Converted successfully to: {dst}");
                ExitCode::SUCCESS
            } else {
                eprintln!("Error [{}]: {} {}", err.code, err.message, err.detail);
                ExitCode::from(1)
            }
        }
        _ => {
            eprintln!("Unknown command '{cmd}'. Run with --help for usage.");
            ExitCode::from(2)
        }
    }
}
