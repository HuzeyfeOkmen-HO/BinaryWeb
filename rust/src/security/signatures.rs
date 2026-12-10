//! ML-DSA-65 Digital Signatures
//!
//! Post-quantum digital signatures using ML-DSA-65 (FIPS 204)
//! Implemented via OpenSSL 3.5+ EVP API (same patterns as `crate::bwsc`,
//! which remains the C FFI provider).

use std::os::raw::{c_char, c_void};

#[link(name = "crypto")]
unsafe extern "C" {
    fn EVP_PKEY_CTX_new_from_name(libctx: *const c_void, keytype: *const c_char, propq: *const c_char) -> *mut c_void;
    fn EVP_PKEY_keygen_init(ctx: *mut c_void) -> i32;
    fn EVP_PKEY_keygen(ctx: *mut c_void, ppkey: *mut *mut c_void) -> i32;
    fn EVP_PKEY_CTX_free(ctx: *mut c_void);
    fn EVP_PKEY_get_raw_public_key(pkey: *const c_void, out: *mut u8, len: *mut usize) -> i32;
    fn EVP_PKEY_get_raw_private_key(pkey: *const c_void, out: *mut u8, len: *mut usize) -> i32;
    fn EVP_PKEY_new_raw_public_key_ex(libctx: *const c_void, keytype: *const c_char, propq: *const c_char, key: *const u8, keylen: usize) -> *mut c_void;
    fn EVP_PKEY_new_raw_private_key_ex(libctx: *const c_void, keytype: *const c_char, propq: *const c_char, key: *const u8, keylen: usize) -> *mut c_void;
    fn EVP_MD_CTX_new() -> *mut c_void;
    fn EVP_MD_CTX_free(ctx: *mut c_void);
    fn EVP_DigestSignInit(ctx: *mut c_void, pctx: *mut *mut c_void, type_: *const c_void, e: *mut c_void, pkey: *const c_void) -> i32;
    fn EVP_DigestSign(ctx: *mut c_void, sig: *mut u8, siglen: *mut usize, tbs: *const u8, tbslen: usize) -> i32;
    fn EVP_DigestVerifyInit(ctx: *mut c_void, pctx: *mut *mut c_void, type_: *const c_void, e: *mut c_void, pkey: *const c_void) -> i32;
    fn EVP_DigestVerify(ctx: *mut c_void, sig: *const u8, siglen: usize, tbs: *const u8, tbslen: usize) -> i32;
    fn EVP_PKEY_free(pkey: *mut c_void);
}

pub const MLDSA_PK_LEN: usize = 1952;
pub const MLDSA_SK_LEN: usize = 4032;
pub const MLDSA_SIG_LEN: usize = 3309;

const MLDSA_KEYTYPE: &[u8] = b"ML-DSA-65\0";

#[derive(Debug, Clone, Copy)]
#[repr(C)]
pub struct SigningKeyPair {
    pub public_key: [u8; MLDSA_PK_LEN],
    pub secret_key: [u8; MLDSA_SK_LEN],
}

#[derive(Debug, Clone)]
#[repr(C)]
pub struct Signature {
    pub bytes: [u8; MLDSA_SIG_LEN],
    pub length: usize,
}

fn keygen_raw(out_pub: *mut u8, out_pub_len: &mut usize, out_sec: *mut u8, out_sec_len: &mut usize) -> bool {
    unsafe {
        let ctx = EVP_PKEY_CTX_new_from_name(std::ptr::null(), MLDSA_KEYTYPE.as_ptr() as *const c_char, std::ptr::null());
        if ctx.is_null() { return false; }
        if EVP_PKEY_keygen_init(ctx) != 1 { EVP_PKEY_CTX_free(ctx); return false; }
        let mut pkey: *mut c_void = std::ptr::null_mut();
        if EVP_PKEY_keygen(ctx, &mut pkey) != 1 { EVP_PKEY_CTX_free(ctx); return false; }
        EVP_PKEY_CTX_free(ctx);
        let ok1 = EVP_PKEY_get_raw_public_key(pkey, out_pub, out_pub_len) == 1;
        let ok2 = EVP_PKEY_get_raw_private_key(pkey, out_sec, out_sec_len) == 1;
        EVP_PKEY_free(pkey);
        ok1 && ok2
    }
}

pub fn generate_keypair() -> Option<SigningKeyPair> {
    let mut kp = SigningKeyPair {
        public_key: [0u8; MLDSA_PK_LEN],
        secret_key: [0u8; MLDSA_SK_LEN],
    };
    let mut pk_len = MLDSA_PK_LEN;
    let mut sk_len = MLDSA_SK_LEN;
    if keygen_raw(kp.public_key.as_mut_ptr(), &mut pk_len, kp.secret_key.as_mut_ptr(), &mut sk_len) {
        Some(kp)
    } else {
        None
    }
}

/// Sign `message` with a raw ML-DSA-65 secret key.
pub fn sign_raw(secret_key: &[u8; MLDSA_SK_LEN], message: &[u8]) -> Option<[u8; MLDSA_SIG_LEN]> {
    unsafe {
        let pkey = EVP_PKEY_new_raw_private_key_ex(
            std::ptr::null(),
            MLDSA_KEYTYPE.as_ptr() as *const c_char,
            std::ptr::null(),
            secret_key.as_ptr(),
            MLDSA_SK_LEN,
        );
        if pkey.is_null() { return None; }

        let md = EVP_MD_CTX_new();
        let mut sig = [0u8; MLDSA_SIG_LEN];
        let mut rc = 0;
        if !md.is_null() {
            if EVP_DigestSignInit(md, std::ptr::null_mut(), std::ptr::null(), std::ptr::null_mut(), pkey) == 1 {
                let mut siglen = MLDSA_SIG_LEN;
                rc = EVP_DigestSign(md, sig.as_mut_ptr(), &mut siglen, message.as_ptr(), message.len());
                if rc == 1 && siglen != MLDSA_SIG_LEN { rc = 0; }
            }
            EVP_MD_CTX_free(md);
        }
        EVP_PKEY_free(pkey);

        if rc == 1 { Some(sig) } else { None }
    }
}

/// Verify an ML-DSA-65 signature with a raw public key.
pub fn verify_raw(public_key: &[u8; MLDSA_PK_LEN], message: &[u8], signature: &[u8]) -> bool {
    if signature.len() != MLDSA_SIG_LEN {
        return false;
    }
    unsafe {
        let pkey = EVP_PKEY_new_raw_public_key_ex(
            std::ptr::null(),
            MLDSA_KEYTYPE.as_ptr() as *const c_char,
            std::ptr::null(),
            public_key.as_ptr(),
            MLDSA_PK_LEN,
        );
        if pkey.is_null() { return false; }

        let md = EVP_MD_CTX_new();
        let mut rc = 0;
        if !md.is_null() {
            if EVP_DigestVerifyInit(md, std::ptr::null_mut(), std::ptr::null(), std::ptr::null_mut(), pkey) == 1 {
                rc = EVP_DigestVerify(md, signature.as_ptr(), signature.len(), message.as_ptr(), message.len());
            }
            EVP_MD_CTX_free(md);
        }
        EVP_PKEY_free(pkey);

        rc == 1
    }
}

pub fn sign(keypair: &SigningKeyPair, message: &[u8]) -> Option<Signature> {
    sign_raw(&keypair.secret_key, message).map(|bytes| Signature {
        bytes,
        length: MLDSA_SIG_LEN,
    })
}

pub fn verify(public_key: &[u8; MLDSA_PK_LEN], message: &[u8], signature: &Signature) -> bool {
    if signature.length != MLDSA_SIG_LEN {
        return false;
    }
    verify_raw(public_key, message, &signature.bytes[..signature.length])
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sign_verify_round_trip() {
        let kp = generate_keypair().expect("ML-DSA-65 keygen");
        let sig = sign(&kp, b"hello").expect("sign");
        assert_eq!(sig.length, MLDSA_SIG_LEN);
        assert!(verify(&kp.public_key, b"hello", &sig));
        assert!(!verify(&kp.public_key, b"hellp", &sig));
    }
}
