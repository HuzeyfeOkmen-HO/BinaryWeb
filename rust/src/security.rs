// BWA security module (Rust) — constant-time compare + secure zero,
// backed by hand-written x86_64 / ARM64 assembly for the hot memory paths.

#[cfg(target_arch = "x86_64")]
mod asm_impl {
    unsafe extern "C" {
        fn bw_ct_memcmp_x86_64(a: *const u8, b: *const u8, n: usize) -> i32;
        fn bw_secure_zero_x86_64(ptr: *mut u8, n: usize);
    }
    pub fn ct_memcmp(a: &[u8], b: &[u8]) -> i32 {
        let n = a.len().min(b.len());
        unsafe { bw_ct_memcmp_x86_64(a.as_ptr(), b.as_ptr(), n) }
    }
    pub fn secure_zero(buf: &mut [u8]) {
        unsafe { bw_secure_zero_x86_64(buf.as_mut_ptr(), buf.len()) }
    }
}

#[cfg(target_arch = "aarch64")]
mod asm_impl {
    unsafe extern "C" {
        fn bw_ct_memcmp_arm64(a: *const u8, b: *const u8, n: usize) -> i32;
    }
    pub fn ct_memcmp(a: &[u8], b: &[u8]) -> i32 {
        let n = a.len().min(b.len());
        unsafe { bw_ct_memcmp_arm64(a.as_ptr(), b.as_ptr(), n) }
    }
    pub fn secure_zero(buf: &mut [u8]) {
        for x in buf.iter_mut() { *x = 0; }
        std::sync::atomic::compiler_fence(std::sync::atomic::Ordering::SeqCst);
    }
}

#[cfg(not(any(target_arch = "x86_64", target_arch = "aarch64")))]
mod asm_impl {
    pub fn ct_memcmp(a: &[u8], b: &[u8]) -> i32 {
        let n = a.len().min(b.len());
        let mut r = 0u8;
        for i in 0..n { r |= a[i] ^ b[i]; }
        r as i32
    }
    pub fn secure_zero(buf: &mut [u8]) {
        for x in buf.iter_mut() { *x = 0; }
        std::sync::atomic::compiler_fence(std::sync::atomic::Ordering::SeqCst);
    }
}

/// Constant-time equality check. Returns true if equal.
pub fn ct_eq(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() { return false; }
    asm_impl::ct_memcmp(a, b) == 0
}

/// Securely zero a buffer (non-elidable).
pub fn secure_zero(buf: &mut [u8]) {
    asm_impl::secure_zero(buf);
}

/// Hardware-accelerated CRC32C (Castagnoli), asm-backed where available.
#[cfg(target_arch = "x86_64")]
pub fn crc32(data: &[u8]) -> u32 {
    unsafe extern "C" {
        fn bwa_crc32_x86_64(data: *const u8, len: usize) -> u32;
    }
    unsafe { bwa_crc32_x86_64(data.as_ptr(), data.len()) }
}

#[cfg(not(target_arch = "x86_64"))]
pub fn crc32(data: &[u8]) -> u32 {
    let mut c = 0xffffffffu32;
    for &b in data {
        c ^= b as u32;
        for _ in 0..8 { c = (c >> 1) ^ (0x82f63b78u32 & (0u32.wrapping_sub(c & 1))); }
    }
    !c
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn ct_eq_works() {
        assert!(ct_eq(b"hello", b"hello"));
        assert!(!ct_eq(b"hello", b"world"));
        assert!(!ct_eq(b"a", b"ab"));
    }
    #[test]
    fn zero_works() {
        let mut v = vec![1u8, 2, 3, 4];
        secure_zero(&mut v);
        assert_eq!(v, vec![0, 0, 0, 0]);
    }
}