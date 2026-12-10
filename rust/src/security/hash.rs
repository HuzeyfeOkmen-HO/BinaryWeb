//! Hash and utility functions
//!
//! SHA-256, CRC32C (Castagnoli), constant-time comparison, secure zero.
//! Everything delegates to the unified cross-architecture API in
//! `super::arch`; allocation goes through `super::alloc` directly so
//! free always sees the matching layout/size.

/// SHA-256 hash (hardware accelerated when available)
pub fn sha256(out: *mut u8, data: *const u8, len: usize) {
    super::arch::sha256(out, data, len);
}

/// CRC32C (Castagnoli) - hardware accelerated where available
pub fn crc32c(data: *const u8, len: usize) -> u32 {
    super::arch::crc32c(data, len)
}

/// Constant-time memory comparison (1 = equal, 0 = not equal)
pub fn constant_time_eq(a: *const u8, alen: usize, b: *const u8, blen: usize) -> i32 {
    super::arch::constant_time_eq(a, alen, b, blen)
}

/// Secure zero (non-elidable)
pub fn secure_zero(ptr: *mut u8, len: usize) {
    super::arch::secure_zero(ptr, len)
}

/// Secure allocation (zeroed, 16-byte aligned)
pub fn secure_alloc(size: usize) -> *mut u8 {
    super::alloc::secure_alloc(size)
}

/// Secure free with zeroization; `size` must match `secure_alloc`.
pub fn secure_free(ptr: *mut u8, size: usize) {
    super::alloc::secure_free(ptr, size)
}

/// Verify CRC32C (1 = match, 0 = mismatch)
pub fn verify_crc32(data: *const u8, len: usize, expected: u32) -> i32 {
    let actual = crc32c(data, len);
    if super::arch::constant_time_eq(
        actual.to_be_bytes().as_ptr(),
        4,
        expected.to_be_bytes().as_ptr(),
        4,
    ) == 1 {
        1
    } else {
        0
    }
}
