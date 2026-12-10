//! AEAD (Authenticated Encryption with Associated Data) module
//!
//! Supports multiple ciphers with hardware acceleration:
//! - AES-256-GCM with AES-NI / ARM NEON acceleration
//! - XChaCha20-Poly1305 with portable + NEON optimized implementation

use std::os::raw::c_int;

use super::arch::{aes_gcm_decrypt, aes_gcm_encrypt, xchacha_decrypt, xchacha_encrypt};

/// AEAD cipher trait
pub trait AeadCipher {
    const KEY_LEN: usize;
    const NONCE_LEN: usize;
    const TAG_LEN: usize;
    const CIPHER_TYPE: super::CipherType;

    fn encrypt(key: &[u8], nonce: &[u8], ad: &[u8], pt: &[u8], ct: &mut [u8], tag: &mut [u8]) -> Result<(), &'static str>;
    fn decrypt(key: &[u8], nonce: &[u8], ad: &[u8], ct: &[u8], tag: &[u8], pt: &mut [u8]) -> Result<(), &'static str>;
}

/// AES-256-GCM with hardware acceleration (AES-NI / NEON)
pub struct Aes256Gcm;

impl AeadCipher for Aes256Gcm {
    const KEY_LEN: usize = 32;
    const NONCE_LEN: usize = 12;
    const TAG_LEN: usize = 16;
    const CIPHER_TYPE: super::CipherType = super::CipherType::Aes256Gcm;

    fn encrypt(key: &[u8], nonce: &[u8], ad: &[u8], pt: &[u8], ct: &mut [u8], tag: &mut [u8]) -> Result<(), &'static str> {
        if key.len() != Self::KEY_LEN || nonce.len() != Self::NONCE_LEN || pt.len() != ct.len() || tag.len() != Self::TAG_LEN {
            return Err("invalid parameter lengths");
        }
        unsafe {
            let mut written = 0;
            let ok = aes_gcm_encrypt(
                key.as_ptr(), nonce.as_ptr(),
                ad.as_ptr(), ad.len(),
                pt.as_ptr(), pt.len(),
                ct.as_mut_ptr(), ct.len(),
                tag.as_mut_ptr(), &mut written
            );
            if ok != 1 || written != pt.len() {
                return Err("AES-GCM encryption failed");
            }
        }
        Ok(())
    }

    fn decrypt(key: &[u8], nonce: &[u8], ad: &[u8], ct: &[u8], tag: &[u8], pt: &mut [u8]) -> Result<(), &'static str> {
        if key.len() != Self::KEY_LEN || nonce.len() != Self::NONCE_LEN || ct.len() != pt.len() || tag.len() != Self::TAG_LEN {
            return Err("invalid parameter lengths");
        }
        unsafe {
            let mut written = 0;
            let ok = aes_gcm_decrypt(
                key.as_ptr(), nonce.as_ptr(),
                ad.as_ptr(), ad.len(),
                ct.as_ptr(), ct.len(),
                tag.as_ptr(),
                pt.as_mut_ptr(), pt.len(),
                &mut written
            );
            if ok != 1 || written != ct.len() {
                return Err("AES-GCM decryption failed");
            }
        }
        Ok(())
    }
}

/// XChaCha20-Poly1305 with portable + NEON optimized implementation
pub struct XChaCha20Poly1305;

impl AeadCipher for XChaCha20Poly1305 {
    const KEY_LEN: usize = 32;
    const NONCE_LEN: usize = 24;
    const TAG_LEN: usize = 16;
    const CIPHER_TYPE: super::CipherType = super::CipherType::XChaCha20Poly1305;

    fn encrypt(key: &[u8], nonce: &[u8], ad: &[u8], pt: &[u8], ct: &mut [u8], tag: &mut [u8]) -> Result<(), &'static str> {
        if key.len() != Self::KEY_LEN || nonce.len() != Self::NONCE_LEN || pt.len() != ct.len() || tag.len() != Self::TAG_LEN {
            return Err("invalid parameter lengths");
        }
        unsafe {
            let mut written = 0;
            let ok = xchacha_encrypt(
                key.as_ptr(), nonce.as_ptr(),
                ad.as_ptr(), ad.len(),
                pt.as_ptr(), pt.len(),
                ct.as_mut_ptr(), ct.len(),
                tag.as_mut_ptr(), &mut written
            );
            if ok != 1 || written != pt.len() {
                return Err("XChaCha20-Poly1305 encryption failed");
            }
        }
        Ok(())
    }

    fn decrypt(key: &[u8], nonce: &[u8], ad: &[u8], ct: &[u8], tag: &[u8], pt: &mut [u8]) -> Result<(), &'static str> {
        if key.len() != Self::KEY_LEN || nonce.len() != Self::NONCE_LEN || ct.len() != pt.len() || tag.len() != Self::TAG_LEN {
            return Err("invalid parameter lengths");
        }
        unsafe {
            let mut written = 0;
            let ok = xchacha_decrypt(
                key.as_ptr(), nonce.as_ptr(),
                ad.as_ptr(), ad.len(),
                ct.as_ptr(), ct.len(),
                tag.as_ptr(),
                pt.as_mut_ptr(), pt.len(),
                &mut written
            );
            if ok != 1 || written != ct.len() {
                return Err("XChaCha20-Poly1305 decryption failed");
            }
        }
        Ok(())
    }
}

/// Convenience functions for C FFI compatibility (1 = ok, 0 = error).
/// Buffers must be sized per the selected cipher: key 32 bytes,
/// nonce 12 (AES-GCM) / 24 (XChaCha20), tag 16, ct `ptlen` bytes.
pub fn encrypt_aead(cipher: super::CipherType, key: *const u8, nonce: *const u8, ad: *const u8, adlen: usize, pt: *const u8, ptlen: usize, ct: *mut u8, tag: *mut u8) -> c_int {
    if key.is_null() || nonce.is_null() || pt.is_null() || ct.is_null() || tag.is_null() {
        return 0;
    }
    let nonce_len = match cipher {
        super::CipherType::Aes256Gcm => Aes256Gcm::NONCE_LEN,
        super::CipherType::XChaCha20Poly1305 => XChaCha20Poly1305::NONCE_LEN,
    };
    let key_slice = unsafe { std::slice::from_raw_parts(key, 32) };
    let nonce_slice = unsafe { std::slice::from_raw_parts(nonce, nonce_len) };
    let ad_slice = if ad.is_null() { &[][..] } else { unsafe { std::slice::from_raw_parts(ad, adlen) } };
    let pt_slice = unsafe { std::slice::from_raw_parts(pt, ptlen) };
    let ct_slice = unsafe { std::slice::from_raw_parts_mut(ct, ptlen) };
    let tag_slice = unsafe { std::slice::from_raw_parts_mut(tag, 16) };

    let res = match cipher {
        super::CipherType::Aes256Gcm => Aes256Gcm::encrypt(key_slice, nonce_slice, ad_slice, pt_slice, ct_slice, tag_slice),
        super::CipherType::XChaCha20Poly1305 => XChaCha20Poly1305::encrypt(key_slice, nonce_slice, ad_slice, pt_slice, ct_slice, tag_slice),
    };
    match res { Ok(_) => 1, Err(_) => 0 }
}

/// Decrypt counterpart of `encrypt_aead` (1 = ok, 0 = error).
pub fn decrypt_aead(cipher: super::CipherType, key: *const u8, nonce: *const u8, ad: *const u8, adlen: usize, ct: *const u8, ctlen: usize, tag: *const u8, pt: *mut u8) -> c_int {
    if key.is_null() || nonce.is_null() || ct.is_null() || tag.is_null() || pt.is_null() {
        return 0;
    }
    let nonce_len = match cipher {
        super::CipherType::Aes256Gcm => Aes256Gcm::NONCE_LEN,
        super::CipherType::XChaCha20Poly1305 => XChaCha20Poly1305::NONCE_LEN,
    };
    let key_slice = unsafe { std::slice::from_raw_parts(key, 32) };
    let nonce_slice = unsafe { std::slice::from_raw_parts(nonce, nonce_len) };
    let ad_slice = if ad.is_null() { &[][..] } else { unsafe { std::slice::from_raw_parts(ad, adlen) } };
    let ct_slice = unsafe { std::slice::from_raw_parts(ct, ctlen) };
    let tag_slice = unsafe { std::slice::from_raw_parts(tag, 16) };
    let pt_slice = unsafe { std::slice::from_raw_parts_mut(pt, ctlen) };

    let res = match cipher {
        super::CipherType::Aes256Gcm => Aes256Gcm::decrypt(key_slice, nonce_slice, ad_slice, ct_slice, tag_slice, pt_slice),
        super::CipherType::XChaCha20Poly1305 => XChaCha20Poly1305::decrypt(key_slice, nonce_slice, ad_slice, ct_slice, tag_slice, pt_slice),
    };
    match res { Ok(_) => 1, Err(_) => 0 }
}
