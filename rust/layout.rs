//! Packaging only. Link a game-free host using the port's regular COFF writer.
//! The markers are never executed or shipped. Only the three intervening
//! spans from the linker are embedded in the portable launcher.
mod coff;
use std::{fs, io, path::Path};

const INDEX: usize = 0x5ef000;
const T: &[u8; 16] = b"GMV_TEXT_1.0.0__";
const I: &[u8; 16] = b"GMV_DATA_1.0.0__";

fn marker(file: &[u8], name: &[u8]) -> usize {
    let mut found = file
        .windows(name.len())
        .enumerate()
        .filter(|(_, w)| *w == name);
    let start = found.next().expect("missing host section").0;
    assert!(found.next().is_none(), "multiple host sections");
    start
}

fn main() -> io::Result<()> {
    let size = fs::read("text-size.dat")?;
    let text_size = u32::from_le_bytes(size.try_into().expect("invalid code size")) as usize;
    match std::env::args().nth(1).as_deref() {
        Some("object") => {
            let mut text = vec![0xcc; text_size];
            text[..T.len()].copy_from_slice(T);
            let mut index = vec![0u32; INDEX];
            for (slot, bytes) in index.iter_mut().zip(I.chunks_exact(4)) {
                *slot = u32::from_le_bytes(bytes.try_into().unwrap());
            }
            coff::write_object(Path::new("layout.obj"), &text, &index)
        }
        Some("split") => {
            let host = fs::read("layout.exe")?;
            let text = marker(&host, T);
            let index = marker(&host, I);
            assert!(text + text_size <= index && index + INDEX * 4 <= host.len());
            assert!(host[text + T.len()..text + text_size]
                .iter()
                .all(|&b| b == 0xcc));
            assert!(host[index + I.len()..index + INDEX * 4]
                .iter()
                .all(|&b| b == 0));
            fs::write("prefix.dat", &host[..text])?;
            fs::write("middle.dat", &host[text + text_size..index])?;
            fs::write("suffix.dat", &host[index + INDEX * 4..])?;
            println!(
                "Host layout: {} linker bytes, {} local code bytes, {} local index bytes",
                host.len() - text_size - INDEX * 4,
                text_size,
                INDEX * 4
            );
            Ok(())
        }
        _ => panic!("layout object | split"),
    }
}
