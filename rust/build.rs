use std::env;
use std::path::Path;

fn main() {
    let arch = env::var("CARGO_CFG_TARGET_ARCH").unwrap_or_default();
    let sources: &[&str] = match arch.as_str() {
        "x86_64" => &["asm/crc32_x86_64.S", "asm/ct_memcmp_x86_64.S", "asm/secure_zero_x86_64.S"],
        "aarch64" => &["asm/crc32_arm64.S", "asm/ct_memcmp_arm64.S"],
        _ => {
            println!("cargo:rustc-cfg=no_asm_crc32");
            return;
        }
    };
    let out = env::var("OUT_DIR").unwrap();
    let cc = env::var("CC").unwrap_or_else(|_| "cc".to_string());
    for asm in sources {
        let src = Path::new(asm);
        println!("cargo:rerun-if-changed={}", src.display());
        let obj = Path::new(&out).join(format!("{}.o", src.file_stem().unwrap().to_string_lossy()));
        let status = std::process::Command::new(&cc)
            .arg("-c").arg(src).arg("-o").arg(&obj)
            .status().expect("failed to run C compiler for asm");
        assert!(status.success(), "assembly compile failed: {asm}");
        println!("cargo:rustc-link-arg={}", obj.display());
    }
}