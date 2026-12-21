use std::{env, fs, path::PathBuf};

fn main() {
    println!("cargo:rerun-if-env-changed=SOAK_CYCLES");
    let cycles: usize = env::var("SOAK_CYCLES")
        .expect("SOAK_CYCLES is required from scenario limits")
        .parse()
        .expect("SOAK_CYCLES must be an integer");
    assert!((1..=1024).contains(&cycles), "unsupported SOAK_CYCLES");
    let output = PathBuf::from(env::var_os("OUT_DIR").expect("OUT_DIR"));
    fs::write(output.join("manifest_values.rs"), format!("pub const SOAK_CYCLES: usize = {cycles};\n"))
        .expect("write SOAK manifest values");
}
