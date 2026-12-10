//! Security module for BinaryWeb
//!
//! Provides cryptographic primitives and integrity checks:
//! - AEAD: AES-256-GCM (AES-NI) and XChaCha20-Poly1305 (portable / NEON)
//! - KEM: ML-KEM-1024 (via OpenSSL)
//! - Signatures: ML-DSA-65 (via OpenSSL)
//! - Hash: SHA-256, CRC32C (hardware accelerated where available)
//! - Memory protection: secure zero / locked buffers for sensitive key material
//!
//! This module is the Rust-native API surface. The C FFI entry points
//! (`bw_security_*`) live in `crate::bwsc` and are the only exported
//! symbols; this tree intentionally exports no duplicate FFI.
//!
//! Legacy helpers used across the crate (`crc32`, `ct_eq`, `secure_zero`
//! with `&mut [u8]` slices) are preserved at this root and backed by the
//! hand-written assembly in `rust/asm/` where available.

pub mod aead;
pub mod alloc;
pub mod arch;
pub mod hash;
pub mod kem;
pub mod signatures;

// ASM fast paths for the legacy slice-based helpers (moved from the
// former single-file `security.rs`; implementations unchanged).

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

#[cfg(not(target_arch = "x86_64"))]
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

// Re-exports. Note: `secure_zero` (slice form, above) is the canonical
// root helper; the pointer forms remain available as
// `hash::secure_zero` / `alloc::secure_zero` and are deliberately not
// re-exported here to avoid ambiguous names.
pub use aead::{AeadCipher, Aes256Gcm, XChaCha20Poly1305};
pub use alloc::{secure_alloc, secure_free, secure_wipe};
pub use hash::{constant_time_eq, crc32c, sha256, verify_crc32};
pub use kem::{
    decapsulate, derive_session_key, encapsulate, rotate_session_key, EncapsulatedSecret,
    KemKeyPair, SharedSecret,
};
pub use kem::generate_keypair as generate_kem_keypair;
pub use signatures::{
    sign, sign_raw, verify, verify_raw, Signature, SigningKeyPair,
};
pub use signatures::generate_keypair as generate_signing_keypair;

/// Supported AEAD ciphers
#[repr(C)]
#[derive(Copy, Clone, Debug, PartialEq, Eq)]
pub enum CipherType {
    Aes256Gcm = 1,
    XChaCha20Poly1305 = 2,
}

/// AEAD encryption with cipher selection
pub fn encrypt_aead(cipher: CipherType, key: &[u8], nonce: &[u8], ad: &[u8], pt: &[u8], ct: &mut [u8], tag: &mut [u8]) -> Result<(), &'static str> {
    match cipher {
        CipherType::Aes256Gcm => Aes256Gcm::encrypt(key, nonce, ad, pt, ct, tag),
        CipherType::XChaCha20Poly1305 => XChaCha20Poly1305::encrypt(key, nonce, ad, pt, ct, tag),
    }
}

/// AEAD decryption with cipher selection
pub fn decrypt_aead(cipher: CipherType, key: &[u8], nonce: &[u8], ad: &[u8], ct: &[u8], tag: &[u8], pt: &mut [u8]) -> Result<(), &'static str> {
    match cipher {
        CipherType::Aes256Gcm => Aes256Gcm::decrypt(key, nonce, ad, ct, tag, pt),
        CipherType::XChaCha20Poly1305 => XChaCha20Poly1305::decrypt(key, nonce, ad, ct, tag, pt),
    }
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

    #[test]
    fn crc32c_check_value() {
        // CRC-32C check value for "123456789" (Castagnoli polynomial).
        assert_eq!(crc32(b"123456789"), 0xe306_9283);
        assert_eq!(crc32(b""), 0);
    }
}
