mod coff;
mod image;
mod profile;
mod translate;
use std::{env, fs, path::Path};

fn main() -> Result<(), Box<dyn std::error::Error>> {
    let args: Vec<_> = env::args_os().collect();
    if !(3..=4).contains(&args.len()) {
        return Err("usage: gmv-aot <GangstarMV executable> <output.obj> [text-size.dat]".into());
    }
    let bytes = fs::read(&args[1])?;
    if profile::sha256(&bytes)? != profile::MAIN_SHA {
        return Err("Unrecognized i386 build".into());
    }
    let image = image::Image::new(&bytes);
    let object = translate::build(&image);
    coff::write_object(Path::new(&args[2]), &object.code, &object.index)?;
    if let Some(path) = args.get(3) {
        // The game-free link needs only the byte count, never the code.
        fs::write(path, u32::try_from(object.code.len())?.to_le_bytes())?;
    }
    Ok(())
}
