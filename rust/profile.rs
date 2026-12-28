use std::ffi::c_void;
use std::ptr;

pub const MAIN_SHA: &str = "3f8a8b3f7ff91f65e9f207fe5892e1bc37a1fa79d4b34abc9ee1d9b954c41933";

#[link(name = "bcrypt")]
extern "system" {
    fn BCryptHash(
        alg: *mut c_void,
        secret: *const u8,
        secret_len: u32,
        data: *const u8,
        len: u32,
        dst: *mut u8,
        outlen: u32,
    ) -> i32;
}

pub fn sha256(data: &[u8]) -> Result<String, String> {
    let mut hash = [0u8; 32];
    let len = u32::try_from(data.len()).map_err(|_| "输入太大")?;
    // BCRYPT_SHA256_ALG_HANDLE from Windows SDK bcrypt.h.
    let rc = unsafe {
        BCryptHash(
            0x41usize as *mut c_void,
            ptr::null(),
            0,
            data.as_ptr(),
            len,
            hash.as_mut_ptr(),
            32,
        )
    };
    if rc < 0 {
        return Err(format!("Windows SHA-256 failed (0x{rc:08x})"));
    }
    Ok(hash.iter().map(|b| format!("{b:02x}")).collect())
}
