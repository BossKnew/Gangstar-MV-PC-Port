//! A relocation-free AMD64 COFF object. All guest branches are position independent.
//! Only the address table and the code base are visible to the MASM entry wrapper.
use std::{
    fs::File,
    io::{self, BufWriter, Write},
    path::Path,
};

pub fn write_object(path: &Path, text: &[u8], index: &[u32]) -> io::Result<()> {
    let mut f = BufWriter::new(File::create(path)?);
    let code_size = text.len() as u32;
    let data_size = 4 * index.len() as u32;
    let headers = 20 + 2 * 40u32;
    f.write_all(&[0x64, 0x86, 2, 0, 0, 0, 0, 0])?;
    f.write_all(&(headers + code_size + data_size).to_le_bytes())?;
    f.write_all(&[3, 0, 0, 0, 0, 0, 0, 0])?;
    // Plain RX text and R-only offsets, no W+X section or runtime fixups.
    for (name, size, pos, flags) in [
        (b".text\0\0\0", code_size, headers, 0x60500020u32),
        (b".rdata\0\0", data_size, headers + code_size, 0x40300040u32),
    ] {
        f.write_all(name)?;
        f.write_all(&[0; 8])?;
        f.write_all(&size.to_le_bytes())?;
        f.write_all(&pos.to_le_bytes())?;
        f.write_all(&[0; 12])?;
        f.write_all(&flags.to_le_bytes())?;
    }
    f.write_all(text)?;
    for offset in index {
        f.write_all(&offset.to_le_bytes())?;
    }
    for (name, section, value) in [
        (b"GmvCode\0", 1u8, 0),
        (b"GmvEnd\0\0", 1, code_size),
        (b"GmvIndex", 2, 0),
    ] {
        f.write_all(name)?;
        f.write_all(&value.to_le_bytes())?;
        f.write_all(&[section, 0, 0, 0, 2, 0])?;
    }
    f.write_all(&4u32.to_le_bytes())?;
    f.flush()
}
