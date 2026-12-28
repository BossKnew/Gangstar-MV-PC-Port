//! First launch for the Windows ZIP. appcheck has already verified the
//! complete Mac 1.0.0 bundle, including the exact input image digest.
use crate::{image, profile::sha256, translate};
use std::ffi::OsStr;
use std::fs::{self, OpenOptions};
use std::io::{self, Read, Write};
use std::os::windows::ffi::OsStrExt;
use std::os::windows::fs::OpenOptionsExt;
use std::path::Path;

const PREFIX: &[u8] = include_bytes!(concat!(env!("GMV_LAYOUT"), "/prefix.dat"));
const MIDDLE: &[u8] = include_bytes!(concat!(env!("GMV_LAYOUT"), "/middle.dat"));
const SUFFIX: &[u8] = include_bytes!(concat!(env!("GMV_LAYOUT"), "/suffix.dat"));
const DIGEST: &str = include_str!(concat!(env!("GMV_LAYOUT"), "/host.sha256"));
const TEXT: usize = u32::from_le_bytes(*include_bytes!(concat!(
    env!("GMV_LAYOUT"),
    "/text-size.dat"
))) as usize;
const SIZE: usize = PREFIX.len() + TEXT + MIDDLE.len() + image::LIMIT * 4 + SUFFIX.len();

fn ready(host: &Path) -> Result<bool, String> {
    let mut file = match OpenOptions::new().read(true).share_mode(1).open(host) {
        Ok(file) => file,
        Err(e) if e.kind() == io::ErrorKind::NotFound => return Ok(false),
        Err(e) => return Err(format!("Cannot open GMV.AOT64.exe: {e}")),
    };
    let mut bytes = Vec::with_capacity(SIZE);
    Read::by_ref(&mut file)
        .take(SIZE as u64 + 1)
        .read_to_end(&mut bytes)
        .map_err(|e| e.to_string())?;
    if bytes.len() != SIZE || sha256(&bytes)? != DIGEST {
        return Err("GMV.AOT64.exe belongs to a different build or is incomplete. Extract the ZIP into a new folder.".into());
    }
    Ok(true)
}

// MoveFileW never replaces another launch's output or an existing user file.
fn publish(tmp: &Path, host: &Path) -> io::Result<()> {
    #[link(name = "kernel32")]
    extern "system" {
        fn MoveFileW(from: *const u16, to: *const u16) -> i32;
    }
    fn wide(s: &OsStr) -> Vec<u16> {
        s.encode_wide().chain(Some(0)).collect()
    }
    let from = wide(tmp.as_os_str());
    let to = wide(host.as_os_str());
    if unsafe { MoveFileW(from.as_ptr(), to.as_ptr()) } == 0 {
        return Err(io::Error::last_os_error());
    }
    Ok(())
}

pub fn prepare(verified_image: &[u8]) -> Result<(), String> {
    let host = std::env::current_exe()
        .map_err(|e| e.to_string())?
        .with_file_name("GMV.AOT64.exe");
    if ready(&host)? {
        return Ok(());
    }
    // This port's AOT sections have no relocations. Reuse the normal
    // translator and the game-free portions of the MSVC link layout.
    let output = translate::build(&image::Image::new(verified_image));
    if output.code.len() != TEXT || output.index.len() != image::LIMIT {
        return Err("Unexpected translation size for Mac 1.0.0".into());
    }
    let mut bytes = Vec::with_capacity(SIZE);
    bytes.extend_from_slice(PREFIX);
    bytes.extend_from_slice(&output.code);
    bytes.extend_from_slice(MIDDLE);
    for address in output.index {
        bytes.extend_from_slice(&address.to_le_bytes());
    }
    bytes.extend_from_slice(SUFFIX);
    if bytes.len() != SIZE || sha256(&bytes)? != DIGEST {
        return Err("The local build did not match the tested Windows host.".into());
    }

    let tmp = host.with_file_name(format!("GMV.AOT64.{}.tmp", std::process::id()));
    let mut file = OpenOptions::new()
        .write(true)
        .create_new(true)
        .share_mode(0)
        .open(&tmp)
        .map_err(|e| format!("Extract the ZIP into a writable folder. {e}"))?;
    let saved = file.write_all(&bytes).and_then(|_| file.sync_all());
    drop(file);
    if let Err(e) = saved.and_then(|_| publish(&tmp, &host)) {
        let _ = fs::remove_file(&tmp);
        if !ready(&host)? {
            return Err(format!(
                "Cannot save GMV.AOT64.exe next to GangstarMV.exe. {e}"
            ));
        }
    }
    Ok(())
}
