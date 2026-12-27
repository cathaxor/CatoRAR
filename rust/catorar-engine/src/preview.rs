use crate::hasher;
use crate::types::HashResult;
use serde::{Deserialize, Serialize};
use std::path::Path;

pub const DEFAULT_MAX_PREVIEW_BYTES: u64 = 2 * 1024 * 1024;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[repr(i32)]
pub enum PreviewKind {
    Empty = 0,
    PlainText = 1,
    SourceCode = 2,
    Json = 3,
    Xml = 4,
    Markdown = 5,
    Image = 6,
    BinaryHex = 7,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PreviewPayload {
    pub kind: PreviewKind,
    pub filename: String,
    pub mime_hint: String,
    pub total_size: u64,
    pub truncated: bool,
    pub text_content: String,
    pub hex_dump: String,
    pub raw_image_bytes: Vec<u8>,
    pub hashes: HashResult,
}

pub fn format_hex_dump(data: &[u8], max_bytes: usize) -> String {
    let limit = data.len().min(max_bytes);
    let mut out = String::with_capacity(limit * 4);
    for (row, chunk) in data[..limit].chunks(16).enumerate() {
        use std::fmt::Write;
        let _ = write!(&mut out, "{:08X}  ", row * 16);
        for i in 0..16 {
            if i < chunk.len() {
                let _ = write!(&mut out, "{:02X} ", chunk[i]);
            } else {
                out.push_str("   ");
            }
            if i == 7 {
                out.push(' ');
            }
        }
        out.push_str(" |");
        for &b in chunk {
            if (0x20..=0x7E).contains(&b) {
                out.push(b as char);
            } else {
                out.push('.');
            }
        }
        out.push_str("|\n");
    }
    if data.len() > limit {
        out.push_str(&format!("\n... ({} more bytes omitted)", data.len() - limit));
    }
    out
}

fn looks_like_text(bytes: &[u8]) -> bool {
    if bytes.is_empty() {
        return true;
    }
    let sample = &bytes[..bytes.len().min(8192)];
    if sample.contains(&0) {
        return false;
    }
    let ctrl = sample
        .iter()
        .filter(|&&b| b < 0x20 && !matches!(b, b'\t' | b'\n' | b'\r'))
        .count();
    (ctrl * 100) / sample.len().max(1) < 3
}

pub fn build_preview(filename: &str, bytes: &[u8], original_size: u64) -> PreviewPayload {
    let total = if original_size > 0 {
        original_size
    } else {
        bytes.len() as u64
    };
    let truncated = total > bytes.len() as u64;
    let hashes = hasher::hash_buffer(bytes);
    let hex_dump = format_hex_dump(bytes, 4096);

    let ext = Path::new(filename)
        .extension()
        .and_then(|s| s.to_str())
        .unwrap_or("")
        .to_ascii_lowercase();

    let is_image_magic = bytes.starts_with(b"\x89PNG\r\n\x1A\n")
        || bytes.starts_with(&[0xFF, 0xD8, 0xFF])
        || bytes.starts_with(b"GIF8")
        || (bytes.len() >= 12 && &bytes[0..4] == b"RIFF" && &bytes[8..12] == b"WEBP")
        || bytes.starts_with(b"BM");

    if is_image_magic || matches!(ext.as_str(), "png" | "jpg" | "jpeg" | "gif" | "webp" | "bmp" | "ico") {
        return PreviewPayload {
            kind: PreviewKind::Image,
            filename: filename.to_string(),
            mime_hint: format!("image/{}", if ext.is_empty() { "unknown" } else { &ext }),
            total_size: total,
            truncated,
            text_content: String::new(),
            hex_dump,
            raw_image_bytes: bytes.to_vec(),
            hashes,
        };
    }

    if bytes.is_empty() {
        return PreviewPayload {
            kind: PreviewKind::Empty,
            filename: filename.to_string(),
            mime_hint: "empty".into(),
            total_size: 0,
            truncated: false,
            text_content: String::new(),
            hex_dump,
            raw_image_bytes: Vec::new(),
            hashes,
        };
    }

    if !looks_like_text(bytes) {
        return PreviewPayload {
            kind: PreviewKind::BinaryHex,
            filename: filename.to_string(),
            mime_hint: "application/octet-stream".into(),
            total_size: total,
            truncated,
            text_content: String::new(),
            hex_dump,
            raw_image_bytes: Vec::new(),
            hashes,
        };
    }

    let (kind, mime) = match ext.as_str() {
        "json" => (PreviewKind::Json, "application/json"),
        "xml" | "svg" | "xaml" | "html" | "htm" | "plist" => (PreviewKind::Xml, "application/xml"),
        "md" | "markdown" => (PreviewKind::Markdown, "text/markdown"),
        "rs" | "c" | "cc" | "cpp" | "cxx" | "h" | "hpp" | "py" | "js" | "ts" | "tsx" | "jsx"
        | "java" | "cs" | "go" | "ps1" | "sh" | "bat" | "cmd" | "cmake" | "toml" | "yaml"
        | "yml" | "ini" | "cfg" | "sql" | "css" | "scss" => (PreviewKind::SourceCode, "text/x-source"),
        _ => (PreviewKind::PlainText, "text/plain"),
    };

    let cap = bytes.len().min(256 * 1024);
    let text_content = String::from_utf8_lossy(&bytes[..cap]).into_owned();

    PreviewPayload {
        kind,
        filename: filename.to_string(),
        mime_hint: mime.into(),
        total_size: total,
        truncated: truncated || bytes.len() > cap,
        text_content,
        hex_dump,
        raw_image_bytes: Vec::new(),
        hashes,
    }
}
