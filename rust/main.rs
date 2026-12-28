mod coff;
mod image;
mod profile;
mod translate;
use std::{env, fs, path::Path};

fn main() -> Result<(), Box<dyn std::error::Error>> {
    let args: Vec<_> = env::args_os().collect();
    if args.len() != 3 {
        return Err("usage: gmv-aot <GangstarMV executable> <output.obj>".into());
    }
    let bytes = fs::read(&args[1])?;
    if profile::sha256(&bytes)? != profile::MAIN_SHA {
        return Err("Unrecognized i386 build".into());
    }
    let image = image::Image::new(&bytes);
    let object = translate::build(&image);
    coff::write_object(Path::new(&args[2]), &object.code, &object.index)?;
    Ok(())
}
