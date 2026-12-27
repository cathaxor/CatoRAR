use crate::types::ArchiveFormat;
use serde::{Deserialize, Serialize};
use std::fs::File;
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct DetectionResult {
    pub format: ArchiveFormat,
    pub embedded_format: ArchiveFormat,
    pub detected_by_signature: bool,
    pub is_multi_volume: bool,
    pub signature_description: String,
    pub volume_siblings: Vec<String>,
}

fn lower_filename(path: &str) -> String {
    Path::new(path)
        .file_name()
        .and_then(|s| s.to_str())
        .unwrap_or(path)
        .to_ascii_lowercase()
}

fn starts_with(data: &[u8], sig: &[u8]) -> bool {
    data.len() >= sig.len() && &data[..sig.len()] == sig
}

fn strip_volume_suffix(lower: &str) -> String {
    if let Some(pos) = lower.rfind(".part") {
        if lower.ends_with(".rar") {
            let digits = &lower[pos + 5..lower.len() - 4];
            if !digits.is_empty() && digits.bytes().all(|b| b.is_ascii_digit()) {
                return format!("{}.rar", &lower[..pos]);
            }
        }
    }
    if lower.len() > 4 {
        let tail = &lower[lower.len() - 4..];
        if tail.starts_with('.') && tail[1..].bytes().all(|b| b.is_ascii_digit()) {
            return lower[..lower.len() - 4].to_string();
        }
    }
    lower.to_string()
}

pub fn infer_creation_format_from_path(path: &Path) -> ArchiveFormat {
    let low = lower_filename(&path.to_string_lossy());
    if low.ends_with(".tar.gz") || low.ends_with(".tgz") {
        return ArchiveFormat::TarGz;
    }
    if low.ends_with(".tar.bz2") || low.ends_with(".tbz2") || low.ends_with(".tbz") {
        return ArchiveFormat::TarBz2;
    }
    if low.ends_with(".tar.xz") || low.ends_with(".txz") {
        return ArchiveFormat::TarXz;
    }
    if low.ends_with(".tar.zst") || low.ends_with(".tzst") || low.ends_with(".tar.zstd") {
        return ArchiveFormat::TarZst;
    }
    if low.ends_with(".7z") {
        return ArchiveFormat::SevenZip;
    }
    if low.ends_with(".zip") {
        return ArchiveFormat::Zip;
    }
    if low.ends_with(".tar") {
        return ArchiveFormat::Tar;
    }
    if low.ends_with(".gz") {
        return ArchiveFormat::Gzip;
    }
    if low.ends_with(".bz2") {
        return ArchiveFormat::Bzip2;
    }
    if low.ends_with(".xz") {
        return ArchiveFormat::Xz;
    }
    if low.ends_with(".zst") || low.ends_with(".zstd") {
        return ArchiveFormat::Zstd;
    }
    if low.ends_with(".lz4") {
        return ArchiveFormat::Lz4;
    }
    if low.ends_with(".wim") {
        return ArchiveFormat::Wim;
    }
    if low.ends_with(".rar") {
        return ArchiveFormat::Rar5;
    }
    ArchiveFormat::Unknown
}

pub fn detect_buffer(data: &[u8], filename_hint: &str) -> DetectionResult {
    let mut res = DetectionResult::default();
    let low = strip_volume_suffix(&lower_filename(filename_hint));

    if data.len() >= 8 && starts_with(data, b"Rar!\x1A\x07\x01\x00") {
        res.format = ArchiveFormat::Rar5;
        res.detected_by_signature = true;
        res.signature_description = "RAR5 signature (52 61 72 21 1A 07 01 00)".into();
        return res;
    }
    if data.len() >= 7 && starts_with(data, b"Rar!\x1A\x07\x00") {
        res.format = ArchiveFormat::Rar;
        res.detected_by_signature = true;
        res.signature_description = "RAR4 signature (52 61 72 21 1A 07 00)".into();
        return res;
    }
    if data.len() >= 6 && starts_with(data, b"7z\xBC\xAF\x27\x1C") {
        res.format = ArchiveFormat::SevenZip;
        res.detected_by_signature = true;
        res.signature_description = "7-Zip signature (37 7A BC AF 27 1C)".into();
        return res;
    }
    if data.len() >= 4
        && (starts_with(data, b"PK\x03\x04")
            || starts_with(data, b"PK\x05\x06")
            || starts_with(data, b"PK\x07\x08"))
    {
        res.detected_by_signature = true;
        res.signature_description = "ZIP PK signature".into();
        res.format = if low.ends_with(".zipx") {
            ArchiveFormat::Zipx
        } else if low.ends_with(".apk") {
            ArchiveFormat::Apk
        } else if low.ends_with(".jar") {
            ArchiveFormat::Jar
        } else if low.ends_with(".war") {
            ArchiveFormat::War
        } else if low.ends_with(".ear") {
            ArchiveFormat::Ear
        } else {
            ArchiveFormat::Zip
        };
        return res;
    }
    if data.len() >= 2 && data[0] == 0x1F && data[1] == 0x8B {
        res.detected_by_signature = true;
        res.signature_description = "GZIP signature (1F 8B)".into();
        res.format = if low.ends_with(".tar.gz") || low.ends_with(".tgz") {
            res.embedded_format = ArchiveFormat::Tar;
            ArchiveFormat::TarGz
        } else {
            ArchiveFormat::Gzip
        };
        return res;
    }
    if data.len() >= 3 && starts_with(data, b"BZh") {
        res.detected_by_signature = true;
        res.signature_description = "BZIP2 signature (42 5A 68)".into();
        res.format = if low.ends_with(".tar.bz2") || low.ends_with(".tbz2") || low.ends_with(".tbz")
        {
            res.embedded_format = ArchiveFormat::Tar;
            ArchiveFormat::TarBz2
        } else {
            ArchiveFormat::Bzip2
        };
        return res;
    }
    if data.len() >= 6 && starts_with(data, b"\xFD7zXZ\x00") {
        res.detected_by_signature = true;
        res.signature_description = "XZ signature (FD 37 7A 58 5A 00)".into();
        res.format = if low.ends_with(".tar.xz") || low.ends_with(".txz") {
            res.embedded_format = ArchiveFormat::Tar;
            ArchiveFormat::TarXz
        } else {
            ArchiveFormat::Xz
        };
        return res;
    }
    if data.len() >= 4 && starts_with(data, &[0x28, 0xB5, 0x2F, 0xFD]) {
        res.detected_by_signature = true;
        res.signature_description = "Zstandard frame signature (28 B5 2F FD)".into();
        res.format = if low.ends_with(".tar.zst") || low.ends_with(".tzst") || low.ends_with(".tar.zstd")
        {
            res.embedded_format = ArchiveFormat::Tar;
            ArchiveFormat::TarZst
        } else {
            ArchiveFormat::Zstd
        };
        return res;
    }
    if data.len() >= 4 && starts_with(data, &[0x04, 0x22, 0x4D, 0x18]) {
        res.detected_by_signature = true;
        res.format = ArchiveFormat::Lz4;
        res.signature_description = "LZ4 frame signature (04 22 4D 18)".into();
        return res;
    }
    if data.len() >= 4 && starts_with(data, b"MSCF") {
        res.detected_by_signature = true;
        res.format = ArchiveFormat::Cab;
        res.signature_description = "Microsoft CAB signature (MSCF)".into();
        return res;
    }
    if data.len() >= 8 && starts_with(data, b"MSWIM\0\0\0") {
        res.detected_by_signature = true;
        res.format = ArchiveFormat::Wim;
        res.signature_description = "Microsoft WIM signature (MSWIM)".into();
        return res;
    }
    if data.len() >= 4 && starts_with(data, b"xar!") {
        res.detected_by_signature = true;
        res.format = ArchiveFormat::Xar;
        res.signature_description = "XAR signature (xar!)".into();
        return res;
    }
    if data.len() >= 4 && starts_with(data, &[0xED, 0xAB, 0xEE, 0xDB]) {
        res.detected_by_signature = true;
        res.format = ArchiveFormat::Rpm;
        res.signature_description = "RPM package signature".into();
        return res;
    }
    if data.len() >= 8 && starts_with(data, b"!<arch>\n") {
        res.detected_by_signature = true;
        res.format = if low.ends_with(".deb") {
            ArchiveFormat::Deb
        } else {
            ArchiveFormat::Cpio
        };
        res.signature_description = "AR/DEB archive signature".into();
        return res;
    }
    if data.len() >= 6 && (starts_with(data, b"070701") || starts_with(data, b"070702") || starts_with(data, b"070707")) {
        res.detected_by_signature = true;
        res.format = ArchiveFormat::Cpio;
        res.signature_description = "CPIO ASCII header".into();
        return res;
    }
    if data.len() >= 2 && data[0] == 0x60 && data[1] == 0xEA {
        res.detected_by_signature = true;
        res.format = ArchiveFormat::Arj;
        res.signature_description = "ARJ signature (60 EA)".into();
        return res;
    }
    if data.len() >= 7 && data[2] == b'-' && data[3] == b'l' && data[4] == b'h' && data[6] == b'-' {
        res.detected_by_signature = true;
        res.format = ArchiveFormat::Lzh;
        res.signature_description = "LZH/LHA header (-lh?-)".into();
        return res;
    }
    if data.len() >= 8 && starts_with(data, b"vhdxfile") {
        res.detected_by_signature = true;
        res.format = ArchiveFormat::Vhdx;
        res.signature_description = "Hyper-V VHDX signature".into();
        return res;
    }
    if data.len() >= 265 && &data[257..262] == b"ustar" {
        res.detected_by_signature = true;
        res.format = ArchiveFormat::Tar;
        res.signature_description = "POSIX TAR ustar header".into();
        return res;
    }

    // Extension fallback
    if low.ends_with(".iso") {
        res.format = ArchiveFormat::Iso;
    } else if low.ends_with(".udf") {
        res.format = ArchiveFormat::Udf;
    } else if low.ends_with(".dmg") {
        res.format = ArchiveFormat::Dmg;
    } else if low.ends_with(".vhd") {
        res.format = ArchiveFormat::Vhd;
    } else if low.ends_with(".vhdx") {
        res.format = ArchiveFormat::Vhdx;
    } else if low.ends_with(".wim") || low.ends_with(".esd") || low.ends_with(".swm") {
        res.format = ArchiveFormat::Wim;
    } else if low.ends_with(".cab") {
        res.format = ArchiveFormat::Cab;
    } else if low.ends_with(".rar") {
        res.format = ArchiveFormat::Rar5;
    } else {
        res.format = infer_creation_format_from_path(Path::new(&low));
    }
    res
}

fn detect_pe_sfx_overlay(file: &mut File, header: &[u8]) -> Option<ArchiveFormat> {
    if header.len() < 0x40 || header[0] != b'M' || header[1] != b'Z' {
        return None;
    }
    let pe_off = u32::from_le_bytes([header[0x3C], header[0x3D], header[0x3E], header[0x3F]]) as u64;
    let file_len = file.metadata().ok()?.len();
    if pe_off + 24 >= file_len {
        return None;
    }

    let mut pe_hdr = [0u8; 24];
    file.seek(SeekFrom::Start(pe_off)).ok()?;
    file.read_exact(&mut pe_hdr).ok()?;
    if &pe_hdr[0..4] != b"PE\0\0" {
        return None;
    }
    let num_sections = u16::from_le_bytes([pe_hdr[6], pe_hdr[7]]) as usize;
    let opt_size = u16::from_le_bytes([pe_hdr[20], pe_hdr[21]]) as u64;
    let sec_table_off = pe_off + 24 + opt_size;

    let mut max_end = 0u64;
    for i in 0..num_sections.min(96) {
        let mut sh = [0u8; 40];
        if file.seek(SeekFrom::Start(sec_table_off + (i as u64) * 40)).is_err() {
            break;
        }
        if file.read_exact(&mut sh).is_err() {
            break;
        }
        let raw_size = u32::from_le_bytes([sh[16], sh[17], sh[18], sh[19]]) as u64;
        let raw_ptr = u32::from_le_bytes([sh[20], sh[21], sh[22], sh[23]]) as u64;
        max_end = max_end.max(raw_ptr.saturating_add(raw_size));
    }

    if max_end == 0 || max_end >= file_len {
        return None;
    }
    let scan_len = (file_len - max_end).min(256 * 1024) as usize;
    let mut overlay = vec![0u8; scan_len];
    file.seek(SeekFrom::Start(max_end)).ok()?;
    let n = file.read(&mut overlay).ok()?;
    let slice = &overlay[..n];

    if slice.windows(8).any(|w| w == b"Rar!\x1A\x07\x01\x00") {
        return Some(ArchiveFormat::Rar5);
    }
    if slice.windows(7).any(|w| w == b"Rar!\x1A\x07\x00") {
        return Some(ArchiveFormat::Rar);
    }
    if slice.windows(6).any(|w| w == b"7z\xBC\xAF\x27\x1C") {
        return Some(ArchiveFormat::SevenZip);
    }
    if slice.windows(4).any(|w| w == b"PK\x03\x04") {
        return Some(ArchiveFormat::Zip);
    }
    None
}

pub fn find_volume_siblings(path: &Path) -> Vec<PathBuf> {
    let parent = match path.parent() {
        Some(p) if !p.as_os_str().is_empty() => p,
        _ => Path::new("."),
    };
    let fname = match path.file_name().and_then(|s| s.to_str()) {
        Some(f) => f,
        None => return vec![path.to_path_buf()],
    };
    let low = fname.to_ascii_lowercase();
    let mut siblings: Vec<PathBuf> = Vec::new();

    // Pattern 1: name.ext.001, .002, ...
    if low.len() > 4 {
        let tail = &low[low.len() - 4..];
        if tail.starts_with('.') && tail[1..].bytes().all(|b| b.is_ascii_digit()) {
            let prefix = &fname[..fname.len() - 4];
            for i in 1..=999 {
                let cand = parent.join(format!("{prefix}.{i:03}"));
                if cand.exists() {
                    siblings.push(cand);
                } else if !siblings.is_empty() {
                    break;
                }
            }
            if !siblings.is_empty() {
                return siblings;
            }
        }
    }

    // Pattern 2: name.part1.rar / name.part01.rar
    if let Some(pos) = low.rfind(".part") {
        if low.ends_with(".rar") {
            let digits = &low[pos + 5..low.len() - 4];
            if !digits.is_empty() && digits.bytes().all(|b| b.is_ascii_digit()) {
                let prefix = &fname[..pos + 5];
                let width = digits.len();
                for i in 1..=999 {
                    let cand = parent.join(format!("{prefix}{i:0width$}.rar"));
                    if cand.exists() {
                        siblings.push(cand);
                    } else if !siblings.is_empty() {
                        break;
                    }
                }
                if !siblings.is_empty() {
                    return siblings;
                }
            }
        }
    }

    // Pattern 3: name.rar + .r00, .r01, ...
    if low.ends_with(".rar") {
        let stem = &fname[..fname.len() - 4];
        let mut found = vec![path.to_path_buf()];
        for i in 0..=99 {
            let cand = parent.join(format!("{stem}.r{i:02}"));
            if cand.exists() {
                found.push(cand);
            } else {
                break;
            }
        }
        if found.len() > 1 {
            return found;
        }
    }

    vec![path.to_path_buf()]
}

pub fn detect_file(path: &Path) -> DetectionResult {
    let hint = path.to_string_lossy().into_owned();
    let mut file = match File::open(path) {
        Ok(f) => f,
        Err(_) => return detect_buffer(&[], &hint),
    };
    let mut buf = vec![0u8; 4096];
    let n = file.read(&mut buf).unwrap_or(0);
    buf.truncate(n);

    let mut res = detect_buffer(&buf, &hint);

    // Check ISO9660 signature at offset 32769 ("CD001")
    if res.format == ArchiveFormat::Unknown || res.format == ArchiveFormat::Iso {
        let mut cd = [0u8; 5];
        if file.seek(SeekFrom::Start(32769)).is_ok() && file.read_exact(&mut cd).is_ok() && &cd == b"CD001" {
            res.format = ArchiveFormat::Iso;
            res.detected_by_signature = true;
            res.signature_description = "ISO 9660 CD001 primary volume descriptor".into();
        }
    }

    // Check PE SFX overlay
    if res.format == ArchiveFormat::Unknown {
        if let Some(embedded) = detect_pe_sfx_overlay(&mut file, &buf) {
            res.format = ArchiveFormat::Sfx;
            res.embedded_format = embedded;
            res.detected_by_signature = true;
            res.signature_description = format!("PE Self-Extracting Archive (embedded {:?})", embedded);
        }
    }

    let vols = find_volume_siblings(path);
    res.is_multi_volume = vols.len() > 1;
    res.volume_siblings = vols
        .into_iter()
        .map(|p| p.to_string_lossy().into_owned())
        .collect();
    res
}

pub fn is_likely_archive(path: &Path) -> bool {
    if !path.is_file() {
        return false;
    }
    let det = detect_file(path);
    det.format != ArchiveFormat::Unknown
}
