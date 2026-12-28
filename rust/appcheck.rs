//! Verify the Mac 1.0.0 bundle before preparing a local Windows host.
//! Inspection never writes files. Only the portable launch path builds a host.
use std::ffi::{c_void, OsString};
use std::fs::{self, File, OpenOptions};
use std::io::{Read, Seek};
use std::os::windows::{ffi::OsStringExt, fs::OpenOptionsExt, io::IntoRawHandle};
use std::path::{Path, PathBuf};
use std::ptr;

#[cfg(feature = "portable")]
mod image;
#[cfg(feature = "portable")]
mod portable;
mod profile;
#[cfg(feature = "portable")]
mod translate;
use profile::{sha256, MAIN_SHA};
const INTRO_SHA: &str = "971f3a7755a46c16f8953510d6a1b3f32b5a1f00a2841dfc3034b6a2c6c0eefd";
const MAIN_NIB_SHA: &str = "c8c9359d1ce382a4b31cca17b1ad50b944533a039cca06183acbbf74ea1c625e";
// SHA-256 of sorted (u32 file number, u64 byte size) keys, in little-endian order.
const INDEX_SHA: &str = "dc4413b42c84a3f7918174add58f6864d877fe025a9b73ee41c565e5a7ec4702";
// Presence bits for sparse numeric IDs. Contains no game content.
const PRESENT: [u64; 53] = [
    0xfdfffe3ffff676bd,
    0xed5fddfff937fbe3,
    0x3fde7fef7e9ffbfe,
    0xffeff93ffb3f317b,
    0x5f99f7cffffdedd9,
    0x70f9bef97f7cedce,
    0xfcffffcf57ffffff,
    0xdf7ef5fdbafeafdb,
    0x63777afffdfbf9b9,
    0x9ffffff7ef7ef6ff,
    0xbd69d77fefc97fff,
    0x4dffbf9dddffbf67,
    0xefe5f9fe5fbebffd,
    0xe6bd9dfffeefdfea,
    0xd8eefffbf6f6be1f,
    0xfb7fefe77ffdfecf,
    0xdffef5bd4ffb7fdf,
    0xb7ffffd7fffbfbfc,
    0xedfbffffffeafdfe,
    0xfeaf3bffdffbff57,
    0xffe33fbdbfffb573,
    0x6ddef7deeff9b4bf,
    0xfefee9d5b3779dd6,
    0xdfbdfff755fffcdf,
    0xf6fbdbff71ffd7bd,
    0x3ef7ed67ff7efffc,
    0x5d7385dffbffbd7f,
    0xfdf7bfffefff9bcf,
    0xfbbbfbfbd7ffafff,
    0xfb7f7e7e777d77b7,
    0xf7dbfbfff7bf1fae,
    0x7fffafb79ff8f59f,
    0xefffbbddff9fbdff,
    0xfbff37fcfb54ded3,
    0xbf395eefff9b90fe,
    0x2edfbfef0ddfffbf,
    0xff65cfeffdfb7ffe,
    0xdffffffb7bed93ef,
    0xbf9fbdf4bfefefdf,
    0xefdffab77bfdef98,
    0xf7dd9fa6cebbe5fd,
    0xff7ffffefeff7dff,
    0x3efbe34bbf8ffa8c,
    0xb3fa6ffeff5fedef,
    0xb4ed7bffffbabffe,
    0xffdf39e5ffffdd3f,
    0xef756fffa76fa75f,
    0xfed5fe75fdef7eef,
    0x68bef4c4fbfcefbc,
    0x7bfd7ffef5ffecfa,
    0x39d9dbb57ffcfce5,
    0xfefff56f3affbff9,
    0x000003e7fab1fbf7,
];

fn read_locked(path: &Path, max: u64) -> Result<(File, Vec<u8>), String> {
    let read = || -> std::io::Result<_> {
        let mut file = OpenOptions::new().read(true).share_mode(1).open(path)?;
        let mut bytes = Vec::new();
        (&mut file).take(max + 1).read_to_end(&mut bytes)?;
        file.rewind()?;
        Ok((file, bytes))
    };
    let (f, buf) = read().map_err(|e| format!("无法读取 {} ({e})", path.display()))?;
    if buf.len() as u64 > max {
        return Err(format!("文件大小异常 {}", path.display()));
    }
    Ok((f, buf))
}

// Narrow parser for this build's flat plist. Never expand entities or fetch a DTD.
fn plist(bytes: &[u8]) -> Result<(), String> {
    let s = std::str::from_utf8(bytes).map_err(|_| "Info.plist 必须为 UTF-8")?;
    let (head, body) = s.split_once("<dict>").ok_or("Info.plist 缺少 dict")?;
    if !head.trim_end().ends_with("<plist version=\"1.0\">") {
        return Err("Info.plist 头部不匹配".into());
    }
    let mut body = body.trim_start();
    let keys = [
        ("CFBundleIdentifier", "com.gameloft.gangstar2mac"),
        ("CFBundleExecutable", "GangstarMV"),
        ("CFBundleShortVersionString", "1.0.0"),
    ];
    let mut seen = [false; 3];
    while let Some(pair) = body.strip_prefix("<key>") {
        let (key, val) = pair.split_once("</key>").ok_or("Info.plist 字段不完整")?;
        let val = val.trim_start();
        let (value, tail) = if let Some(t) = val.strip_prefix("<string>") {
            t.split_once("</string>").ok_or("Info.plist 字符串不完整")?
        } else if let Some(t) = val.strip_prefix("<array/>") {
            ("", t)
        } else {
            return Err(format!("不支持的 Info.plist 字段 {key}"));
        };
        if key.contains('<') || value.contains('<') {
            return Err("Info.plist 结构异常".into());
        }
        for (i, (name, want)) in keys.iter().enumerate() {
            if key == *name {
                if seen[i] || value != *want {
                    return Err(format!("Info.plist 不匹配或重复字段 {key}"));
                }
                seen[i] = true;
            }
        }
        body = tail.trim_start();
    }
    if !seen.iter().all(|b| *b) || body.strip_prefix("</dict>").map(str::trim) != Some("</plist>") {
        return Err("Info.plist 格式或应用标识不匹配".into());
    }
    Ok(())
}

fn required_ids() -> impl Iterator<Item = u32> {
    (0..PRESENT.len() as u32 * 64)
        .filter(|n| PRESENT[(*n / 64) as usize] & (1u64 << (*n % 64)) != 0)
}

fn index(dir: &Path) -> Result<(), String> {
    // Windows provides size and file type with each directory entry. Collect
    // those in one enumeration instead of opening 2,660 files before the intro.
    // Keep the same sorted manifest, reject links and never cache across runs.
    let mut sizes = vec![None; PRESENT.len() * 64];
    let listing = fs::read_dir(dir).map_err(|e| format!("无法读取 _packMac ({e})"))?;
    for item in listing {
        let item = item.map_err(|e| format!("无法枚举 _packMac ({e})"))?;
        let name = item.file_name();
        let Some(digits) = name
            .to_str()
            .and_then(|s| s.strip_prefix("file"))
            .and_then(|s| s.strip_suffix(".dat"))
            .filter(|s| s.len() == 6 && s.bytes().all(|c| c.is_ascii_digit()))
        else {
            continue;
        };
        if let Ok(id) = digits.parse::<usize>() {
            if let Some(slot) = sizes.get_mut(id) {
                let meta = item
                    .metadata()
                    .map_err(|e| format!("无法读取 file{digits}.dat ({e})"))?;
                *slot = Some(if meta.is_file() { meta.len() } else { 0 });
            }
        }
    }
    let mut entries = Vec::new();
    for id in required_ids() {
        let len = sizes[id as usize].ok_or_else(|| format!("缺少或无法读取 file{id:06}.dat"))?;
        if len == 0 {
            return Err(format!("资源异常 file{id:06}.dat"));
        }
        entries.extend_from_slice(&id.to_le_bytes());
        entries.extend_from_slice(&len.to_le_bytes());
    }
    if sha256(&entries)? != INDEX_SHA {
        return Err("资源文件大小与支持的构建不符".into());
    }
    Ok(())
}

fn check(root: &Path, _prepare: bool) -> Result<(File, File), String> {
    let contents = root.join("Contents");
    let (_, info) = read_locked(&contents.join("Info.plist"), 65536)?;
    plist(&info)?;
    let (exe, code) = read_locked(&contents.join("MacOS/GangstarMV"), 8345072)?;
    if code.len() != 8345072
        || !code.starts_with(&[0xce, 0xfa, 0xed, 0xfe, 7, 0, 0, 0])
        || sha256(&code)? != MAIN_SHA
    {
        return Err("主程序大小、架构或 SHA-256 不匹配，需要支持的 Mac i386 1.0.0 构建".into());
    }
    let res = contents.join("Resources");
    let (_, nib) = read_locked(&res.join("MainMenu.nib"), 65536)?;
    if sha256(&nib)? != MAIN_NIB_SHA {
        return Err("MainMenu.nib 构建不匹配".into());
    }
    let (movie, intro) = read_locked(&res.join("intro.mov"), 1518478)?;
    if sha256(&intro)? != INTRO_SHA {
        return Err("intro.mov 构建不匹配".into());
    }
    index(&res.join("_packMac"))?;
    #[cfg(feature = "portable")]
    if _prepare {
        portable::prepare(&code)?;
    }
    Ok((exe, movie))
}

/// Transfers the checked, read-only executable and optional movie handles to the caller.
/// In portable builds, a nonzero prepare flag also prepares the local host.
/// # Safety
/// path contains n readable UTF-16 units. err has cap writable bytes and cannot alias path.
/// movie_out must be null or point to a writable HANDLE.
/// Close all returned handles.
#[no_mangle]
pub unsafe extern "C" fn gmv_check(
    path: *const u16,
    n: usize,
    err: *mut u8,
    cap: usize,
    movie_out: *mut *mut c_void,
    prepare: u32,
) -> *mut c_void {
    if !movie_out.is_null() {
        *movie_out = ptr::null_mut();
    }
    if err.is_null() || cap == 0 {
        return ptr::null_mut();
    }
    *err = 0;
    if path.is_null() || n == 0 || n > 32767 {
        return ptr::null_mut();
    }
    let path = std::slice::from_raw_parts(path, n);
    let result =
        std::panic::catch_unwind(|| check(&PathBuf::from(OsString::from_wide(path)), prepare != 0))
            .unwrap_or_else(|_| Err("原包检查异常".into()));
    match result {
        Ok((exe, movie)) => {
            if !movie_out.is_null() {
                *movie_out = movie.into_raw_handle();
            }
            exe.into_raw_handle()
        }
        Err(msg) => {
            let mut end = (cap - 1).min(msg.len());
            while !msg.is_char_boundary(end) {
                end -= 1
            }
            ptr::copy_nonoverlapping(msg.as_ptr(), err, end);
            *err.add(end) = 0;
            ptr::null_mut()
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn layout() {
        assert_eq!(required_ids().count(), 2660);
        assert_eq!(required_ids().last(), Some(3369));
        assert_eq!(required_ids().take(4).collect::<Vec<_>>(), [0, 2, 3, 4]);
    }
    #[test]
    fn system_digest() {
        assert_eq!(
            sha256(b"abc").unwrap(),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        );
    }
    #[test]
    fn metadata() {
        let s = r#"<plist version="1.0"><dict>
         <key>CFBundleIdentifier</key><string>com.gameloft.gangstar2mac</string>
         <key>CFBundleExecutable</key><string>GangstarMV</string>
         <key>CFBundleShortVersionString</key><string>1.0.0</string></dict></plist>"#;
        assert!(plist(s.as_bytes()).is_ok());
        for bad in [
            s.replace("1.0.0", "2.0.0"),
            s.replace("GangstarMV", "other"),
            s.replace(
                "</dict>",
                "<key>CFBundleExecutable</key><string>GangstarMV</string></dict>",
            ),
            s.replace("</plist>", ""),
            s.replace("com.gameloft.", "invalid."),
        ] {
            assert!(plist(bad.as_bytes()).is_err())
        }
    }
    #[test]
    fn bounded_error() {
        let mut out = [255u8; 6];
        let input = [0u16; 1];
        let mut movie = std::ptr::dangling_mut();
        let result = unsafe { gmv_check(input.as_ptr(), 1, out.as_mut_ptr(), 5, &mut movie, 0) };
        assert!(movie.is_null());
        assert!(result.is_null() && out[..5].contains(&0) && out[5] == 255)
    }
}
