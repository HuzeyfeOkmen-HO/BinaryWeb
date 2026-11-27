// BWA sandbox module (Rust) — Landlock-based filesystem/network sandboxing.
// Restricts a thread/process to an allowlist of paths and (optionally) network.

use std::os::unix::io::AsRawFd;

#[repr(C)]
struct LandlockRulesetAttr {
    handled_access_fs: u64,
}

#[repr(C)]
struct LandlockPathBeneathAttr {
    allowed_access: u64,
    parent_fd: i32,
}

const LANDLOCK_ACCESS_FS_EXECUTE: u64 = 1 << 0;
const LANDLOCK_ACCESS_FS_WRITE_FILE: u64 = 1 << 1;
const LANDLOCK_ACCESS_FS_READ_FILE: u64 = 1 << 2;
const LANDLOCK_ACCESS_FS_READ_DIR: u64 = 1 << 3;
const LANDLOCK_ACCESS_FS_REMOVE_DIR: u64 = 1 << 4;
const LANDLOCK_ACCESS_FS_REMOVE_FILE: u64 = 1 << 5;
const LANDLOCK_ACCESS_FS_MAKE_CHAR: u64 = 1 << 6;
const LANDLOCK_ACCESS_FS_MAKE_DIR: u64 = 1 << 7;
const LANDLOCK_ACCESS_FS_MAKE_REG: u64 = 1 << 8;
const LANDLOCK_ACCESS_FS_MAKE_SOCK: u64 = 1 << 9;
const LANDLOCK_ACCESS_FS_MAKE_FIFO: u64 = 1 << 10;
const LANDLOCK_ACCESS_FS_MAKE_BLOCK: u64 = 1 << 11;
const LANDLOCK_ACCESS_FS_MAKE_SYM: u64 = 1 << 12;
const LANDLOCK_ACCESS_FS_REFER: u64 = 1 << 13;
const LANDLOCK_ACCESS_FS_TRUNCATE: u64 = 1 << 14;

extern "C" {
    fn syscall(num: i64, ...) -> i64;
    fn close(fd: i32) -> i32;
}

const SYS_LANDLOCK_CREATE_RULESET: i64 = 444;
const SYS_LANDLOCK_ADD_RULE: i64 = 445;
const SYS_LANDLOCK_RESTRICT_SELF: i64 = 446;
const PR_SET_NO_NEW_PRIVS: i64 = 38;
const SYS_PRCTL: i64 = 157;

fn landlock_create_ruleset(attr: &LandlockRulesetAttr) -> i64 {
    unsafe { syscall(SYS_LANDLOCK_CREATE_RULESET, attr as *const _, std::mem::size_of::<LandlockRulesetAttr>(), 0u32) }
}

fn landlock_add_rule(ruleset_fd: i32, rule_type: u32, attr: *const std::ffi::c_void, flags: u32) -> i64 {
    unsafe { syscall(SYS_LANDLOCK_ADD_RULE, ruleset_fd, rule_type, attr, flags) }
}

fn landlock_restrict_self(ruleset_fd: i32) -> i64 {
    unsafe { syscall(SYS_LANDLOCK_RESTRICT_SELF, ruleset_fd, 0u32) }
}

fn no_new_privs() -> bool {
    unsafe { syscall(SYS_PRCTL, PR_SET_NO_NEW_PRIVS, 1u64, 0u64, 0u64) == 0 }
}

/// Sandbox policy: allowed read-only paths and read-write paths.
/// Networking uses BW Protocol (UDP); Landlock only gates TCP, so UDP/BW
/// traffic is inherently allowed and no TCP ports are opened.
pub struct Sandbox {
    read_only: Vec<String>,
    read_write: Vec<String>,
}

impl Sandbox {
    pub fn new() -> Self {
        Sandbox { read_only: Vec::new(), read_write: Vec::new() }
    }
    pub fn allow_read(mut self, path: &str) -> Self { self.read_only.push(path.to_string()); self }
    pub fn allow_write(mut self, path: &str) -> Self { self.read_write.push(path.to_string()); self }

    /// Apply the sandbox to the current process. Irreversible.
    pub fn apply(&self) -> Result<(), String> {
        let mut handled_fs: u64 = 0;
        for &a in &[
            LANDLOCK_ACCESS_FS_EXECUTE, LANDLOCK_ACCESS_FS_WRITE_FILE,
            LANDLOCK_ACCESS_FS_READ_FILE, LANDLOCK_ACCESS_FS_READ_DIR,
            LANDLOCK_ACCESS_FS_REMOVE_DIR, LANDLOCK_ACCESS_FS_REMOVE_FILE,
            LANDLOCK_ACCESS_FS_MAKE_CHAR, LANDLOCK_ACCESS_FS_MAKE_DIR,
            LANDLOCK_ACCESS_FS_MAKE_REG, LANDLOCK_ACCESS_FS_MAKE_SOCK,
            LANDLOCK_ACCESS_FS_MAKE_FIFO, LANDLOCK_ACCESS_FS_MAKE_BLOCK,
            LANDLOCK_ACCESS_FS_MAKE_SYM, LANDLOCK_ACCESS_FS_REFER,
            LANDLOCK_ACCESS_FS_TRUNCATE,
        ] { handled_fs |= a; }

        let attr = LandlockRulesetAttr { handled_access_fs: handled_fs };
        let fd = landlock_create_ruleset(&attr);
        if fd < 0 { return Err("landlock_create_ruleset failed (kernel too old?)".into()); }
        let ruleset_fd = fd as i32;

        let ro = LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_READ_DIR | LANDLOCK_ACCESS_FS_EXECUTE;
        for p in &self.read_only {
            let f = std::fs::File::open(p).map_err(|e| format!("open {p}: {e}"))?;
            let a = LandlockPathBeneathAttr { allowed_access: ro, parent_fd: f.as_raw_fd() };
            if landlock_add_rule(ruleset_fd, 1, &a as *const _ as *const _, 0) < 0 {
                unsafe { close(ruleset_fd); }
                return Err(format!("add read rule {p} failed"));
            }
        }
        let rw = ro | LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_TRUNCATE
            | LANDLOCK_ACCESS_FS_REMOVE_DIR | LANDLOCK_ACCESS_FS_REMOVE_FILE
            | LANDLOCK_ACCESS_FS_MAKE_DIR | LANDLOCK_ACCESS_FS_MAKE_REG
            | LANDLOCK_ACCESS_FS_MAKE_SOCK | LANDLOCK_ACCESS_FS_MAKE_FIFO
            | LANDLOCK_ACCESS_FS_MAKE_SYM | LANDLOCK_ACCESS_FS_REFER;
        for p in &self.read_write {
            let f = std::fs::File::open(p).map_err(|e| format!("open {p}: {e}"))?;
            let a = LandlockPathBeneathAttr { allowed_access: rw, parent_fd: f.as_raw_fd() };
            if landlock_add_rule(ruleset_fd, 1, &a as *const _ as *const _, 0) < 0 {
                unsafe { close(ruleset_fd); }
                return Err(format!("add write rule {p} failed"));
            }
        }

        if !no_new_privs() {
            unsafe { close(ruleset_fd); }
            return Err("prctl(PR_SET_NO_NEW_PRIVS) failed".into());
        }
        if landlock_restrict_self(ruleset_fd) < 0 {
            unsafe { close(ruleset_fd); }
            return Err("landlock_restrict_self failed".into());
        }
        unsafe { close(ruleset_fd); }
        Ok(())
    }
}

/// Query the Landlock ABI version supported by the kernel (0 = unsupported).
pub fn abi_version() -> i32 {
    let v = unsafe { syscall(SYS_LANDLOCK_CREATE_RULESET, 0 as *const std::ffi::c_void, 0usize, 1u32) };
    if v < 0 { 0 } else { v as i32 }
}