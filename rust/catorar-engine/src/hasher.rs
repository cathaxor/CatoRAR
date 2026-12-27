use crate::types::{EngineError, EngineResult, HashResult, OperationControl, ProgressCallback, ProgressSnapshot};
use sha2::{Digest, Sha256};
use std::fs::File;
use std::io::Read;
use std::path::Path;
use std::time::Instant;

pub fn to_hex_u32(value: u32) -> String {
    format!("{value:08X}")
}

pub fn to_hex_bytes(bytes: &[u8]) -> String {
    let mut out = String::with_capacity(bytes.len() * 2);
    for b in bytes {
        use std::fmt::Write;
        let _ = write!(&mut out, "{b:02x}");
    }
    out
}

pub fn crc32_buffer(data: &[u8], seed: u32) -> u32 {
    let mut h = crc32fast::Hasher::new_with_initial(seed);
    h.update(data);
    h.finalize()
}

pub fn hash_buffer(data: &[u8]) -> HashResult {
    let crc = crc32_buffer(data, 0);
    let digest = Sha256::digest(data);
    HashResult {
        crc32: crc,
        crc32_hex: to_hex_u32(crc),
        sha256_hex: to_hex_bytes(&digest),
        bytes_processed: data.len() as u64,
    }
}

pub fn hash_file(
    path: &Path,
    control: Option<&OperationControl>,
    progress: Option<ProgressCallback<'_>>,
) -> EngineResult<HashResult> {
    let mut file = File::open(path).map_err(|e| {
        EngineError::make(1001, "Failed to open file for hashing", format!("{}: {e}", path.display()))
    })?;
    let total_size = file.metadata().map(|m| m.len()).unwrap_or(0);

    let mut crc = crc32fast::Hasher::new();
    let mut sha = Sha256::new();
    let mut buf = vec![0u8; 256 * 1024];
    let mut processed = 0u64;
    let started = Instant::now();
    let item_name = path
        .file_name()
        .and_then(|s| s.to_str())
        .unwrap_or("")
        .to_string();

    loop {
        if let Some(ctrl) = control {
            if !ctrl.wait_if_paused() {
                return Err(EngineError::make(1002, "Hashing cancelled", ""));
            }
        }
        let n = file.read(&mut buf).map_err(|e| {
            EngineError::make(1003, "I/O error while reading file for hashing", e.to_string())
        })?;
        if n == 0 {
            break;
        }
        crc.update(&buf[..n]);
        sha.update(&buf[..n]);
        processed += n as u64;

        if let Some(cb) = progress {
            let elapsed = started.elapsed().as_secs_f64();
            let speed = if elapsed > 0.001 {
                processed as f64 / elapsed
            } else {
                0.0
            };
            let eta = if speed > 1.0 && total_size > processed {
                (total_size - processed) as f64 / speed
            } else {
                0.0
            };
            cb(&ProgressSnapshot {
                current_item: item_name.clone(),
                current_file_bytes_done: processed,
                current_file_bytes_total: total_size,
                total_bytes_done: processed,
                total_bytes_expected: total_size,
                files_processed: if processed >= total_size { 1 } else { 0 },
                total_files: 1,
                current_speed_bytes_per_sec: speed,
                average_speed_bytes_per_sec: speed,
                elapsed_seconds: elapsed,
                estimated_remaining_seconds: eta,
                compression_ratio: 0.0,
                active_threads: 1,
                status_text: "Computing CRC32 & SHA-256 (Rust)...".to_string(),
                supports_pause: true,
            });
        }
    }

    let crc_val = crc.finalize();
    let digest = sha.finalize();
    Ok(HashResult {
        crc32: crc_val,
        crc32_hex: to_hex_u32(crc_val),
        sha256_hex: to_hex_bytes(&digest),
        bytes_processed: processed,
    })
}
