//! ML-KEM-1024 Key Encapsulation Mechanism
//!
//! Post-quantum key encapsulation using ML-KEM-1024 (FIPS 203)
//! Implemented via OpenSSL 3.5+ EVP API (same patterns as `crate::bwsc`,
//! which remains the C FFI provider).

use std::os::raw::{c_char, c_void};

use super::arch::{secure_zero, sha256};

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
    fn EVP_PKEY_CTX_new_from_pkey(libctx: *const c_void, pkey: *const c_void, propq: *const c_char) -> *mut c_void;
    fn EVP_PKEY_encapsulate_init(ctx: *mut c_void, params: *const c_void) -> i32;
    fn EVP_PKEY_encapsulate(ctx: *mut c_void, out: *mut u8, outlen: *mut usize, secret: *mut u8, secretlen: *mut usize) -> i32;
    fn EVP_PKEY_decapsulate_init(ctx: *mut c_void, params: *const c_void) -> i32;
    fn EVP_PKEY_decapsulate(ctx: *mut c_void, out: *mut u8, outlen: *mut usize, input: *const u8, inlen: usize) -> i32;
    fn EVP_PKEY_free(pkey: *mut c_void);
}

pub const MLKEM_PK_LEN: usize = 1568;
pub const MLKEM_SK_LEN: usize = 3168;
pub const MLKEM_CT_LEN: usize = 1568;
pub const MLKEM_SS_LEN: usize = 32;

const MLKEM_KEYTYPE: &[u8] = b"ML-KEM-1024\0";

#[derive(Debug, Clone, Copy)]
#[repr(C)]
pub struct KemKeyPair {
    pub public_key: [u8; 1568],
    pub secret_key: [u8; 3168],
}

#[derive(Debug, Clone)]
#[repr(C)]
pub struct EncapsulatedSecret {
    pub ciphertext: [u8; 1568],
    pub ciphertext_length: usize,
}

#[derive(Debug, Clone, Copy)]
#[repr(C)]
pub struct SharedSecret {
    pub bytes: [u8; 32],
}

fn keygen_raw(keytype: &[u8], out_pub: *mut u8, out_pub_len: &mut usize, out_sec: *mut u8, out_sec_len: &mut usize) -> bool {
    unsafe {
        let ctx = EVP_PKEY_CTX_new_from_name(std::ptr::null(), keytype.as_ptr() as *const c_char, std::ptr::null());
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

pub fn generate_keypair() -> Option<KemKeyPair> {
    let mut kp = KemKeyPair {
        public_key: [0u8; 1568],
        secret_key: [0u8; 3168],
    };
    let mut pk_len = 1568;
    let mut sk_len = 3168;
    if keygen_raw(MLKEM_KEYTYPE, kp.public_key.as_mut_ptr(), &mut pk_len, kp.secret_key.as_mut_ptr(), &mut sk_len) {
        Some(kp)
    } else {
        None
    }
}

/// Encapsulate a fresh shared secret to the given ML-KEM-1024 public key.
pub fn encapsulate(public_key: &[u8; 1568]) -> Option<(EncapsulatedSecret, [u8; 32])> {
    unsafe {
        let pkey = EVP_PKEY_new_raw_public_key_ex(
            std::ptr::null(),
            MLKEM_KEYTYPE.as_ptr() as *const c_char,
            std::ptr::null(),
            public_key.as_ptr(),
            MLKEM_PK_LEN,
        );
        if pkey.is_null() { return None; }

        let mut ct = [0u8; MLKEM_CT_LEN];
        let mut ss = [0u8; MLKEM_SS_LEN];
        let mut outlen = MLKEM_CT_LEN;
        let mut sslen = MLKEM_SS_LEN;

        let ctx = EVP_PKEY_CTX_new_from_pkey(std::ptr::null(), pkey, std::ptr::null());
        let ok = if ctx.is_null() {
            false
        } else {
            let ok = EVP_PKEY_encapsulate_init(ctx, std::ptr::null()) == 1
                && EVP_PKEY_encapsulate(ctx, ct.as_mut_ptr(), &mut outlen, ss.as_mut_ptr(), &mut sslen) == 1;
            EVP_PKEY_CTX_free(ctx);
            ok
        };
        EVP_PKEY_free(pkey);

        if ok && outlen == MLKEM_CT_LEN && sslen == MLKEM_SS_LEN {
            Some((
                EncapsulatedSecret { ciphertext: ct, ciphertext_length: outlen },
                ss,
            ))
        } else {
            None
        }
    }
}

/// Decapsulate a ciphertext with the ML-KEM-1024 secret key.
pub fn decapsulate(secret_key: &[u8; 3168], ciphertext: &[u8; 1568]) -> Option<[u8; 32]> {
    unsafe {
        let pkey = EVP_PKEY_new_raw_private_key_ex(
            std::ptr::null(),
            MLKEM_KEYTYPE.as_ptr() as *const c_char,
            std::ptr::null(),
            secret_key.as_ptr(),
            MLKEM_SK_LEN,
        );
        if pkey.is_null() { return None; }

        let mut ss = [0u8; MLKEM_SS_LEN];
        let mut outlen = MLKEM_SS_LEN;

        let ctx = EVP_PKEY_CTX_new_from_pkey(std::ptr::null(), pkey, std::ptr::null());
        let ok = if ctx.is_null() {
            false
        } else {
            let ok = EVP_PKEY_decapsulate_init(ctx, std::ptr::null()) == 1
                && EVP_PKEY_decapsulate(ctx, ss.as_mut_ptr(), &mut outlen, ciphertext.as_ptr(), MLKEM_CT_LEN) == 1;
            EVP_PKEY_CTX_free(ctx);
            ok
        };
        EVP_PKEY_free(pkey);

        if ok && outlen == MLKEM_SS_LEN {
            Some(ss)
        } else {
            None
        }
    }
}

/// Derive a 32-byte session key: SHA-256(shared secret), matching
/// `bw_security_derive_session_key` in `crate::bwsc`.
pub fn derive_session_key(shared_secret: &[u8; 32]) -> [u8; 32] {
    let mut out = [0u8; 32];
    sha256(out.as_mut_ptr(), shared_secret.as_ptr(), 32);
    out
}

/// Rotate a session key: wipe it, then refill from `/dev/urandom`.
/// If the OS RNG is unavailable the key stays zeroed (fail-closed)
/// rather than keeping the old value.
pub fn rotate_session_key(session_key: &mut [u8; 32]) {
    secure_zero(session_key.as_mut_ptr(), 32);
    if let Ok(mut f) = std::fs::File::open("/dev/urandom") {
        use std::io::Read;
        let _ = f.read_exact(session_key);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn kem_round_trip() {
        let kp = generate_keypair().expect("ML-KEM-1024 keygen");
        let (ct, ss_enc) = encapsulate(&kp.public_key).expect("encapsulate");
        assert_eq!(ct.ciphertext_length, MLKEM_CT_LEN);
        let ss_dec = decapsulate(&kp.secret_key, &ct.ciphertext).expect("decapsulate");
        assert_eq!(ss_enc, ss_dec);
    }
}
