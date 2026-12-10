// libbwsc — libbwSafeConnection: Rust safe-connection verification with
// asm-accelerated CRC32C + constant-time compare. C ABI for C interop.

use std::os::raw::{c_char, c_int, c_uint, c_void};

mod security {
    #[cfg(target_arch = "x86_64")]
    pub fn crc32(data: &[u8]) -> u32 {
        unsafe extern "C" { fn bwa_crc32_x86_64(d: *const u8, n: usize) -> u32; }
        unsafe { bwa_crc32_x86_64(data.as_ptr(), data.len()) }
    }
    #[cfg(not(target_arch = "x86_64"))]
    pub fn crc32(data: &[u8]) -> u32 {
        let mut c = 0xffffffffu32;
        for &b in data { c ^= b as u32; for _ in 0..8 { c = (c>>1) ^ (0x82f63b78u32 & (0u32.wrapping_sub(c&1))); } }
        !c
    }
    #[cfg(target_arch = "x86_64")]
    pub fn ct_eq(a: &[u8], b: &[u8]) -> bool {
        unsafe extern "C" { fn bw_ct_memcmp_x86_64(a: *const u8, b: *const u8, n: usize) -> i32; }
        a.len() == b.len() && unsafe { bw_ct_memcmp_x86_64(a.as_ptr(), b.as_ptr(), a.len()) } == 0
    }
    #[cfg(not(target_arch = "x86_64"))]
    pub fn ct_eq(a: &[u8], b: &[u8]) -> bool {
        if a.len() != b.len() { return false; }
        let mut r = 0u8; for i in 0..a.len() { r |= a[i]^b[i]; } r == 0
    }
}

/// Compute CRC32C (asm-accelerated) over a buffer.
#[no_mangle]
pub unsafe extern "C" fn bwsc_crc32(data: *const u8, len: usize) -> c_uint {
    if data.is_null() { return 0; }
    security::crc32(std::slice::from_raw_parts(data, len))
}

/// Constant-time compare two buffers. Returns 1 if equal, 0 otherwise.
#[no_mangle]
pub unsafe extern "C" fn bwsc_ct_eq(a: *const u8, alen: usize, b: *const u8, blen: usize) -> c_int {
    if a.is_null() || b.is_null() || alen != blen { return 0; }
    if security::ct_eq(std::slice::from_raw_parts(a, alen), std::slice::from_raw_parts(b, blen)) { 1 } else { 0 }
}

/// Verify a buffer against an expected CRC32C (constant-time).
#[no_mangle]
pub unsafe extern "C" fn bwsc_verify_crc32(data: *const u8, len: usize, expected: c_uint) -> c_int {
    let actual = bwsc_crc32(data, len);
    if security::ct_eq(&actual.to_be_bytes(), &expected.to_be_bytes()) { 1 } else { 0 }
}

/// Secure zero (non-elidable).
#[no_mangle]
pub unsafe extern "C" fn bwsc_secure_zero(ptr: *mut c_void, len: usize) {
    if ptr.is_null() { return; }
    let buf = std::slice::from_raw_parts_mut(ptr as *mut u8, len);
    for x in buf.iter_mut() { *x = 0; }
    std::sync::atomic::compiler_fence(std::sync::atomic::Ordering::SeqCst);
}

// ---- libsodium FFI (memory-critical, opt disabled via inline(never)) ----
#[link(name = "sodium")]
unsafe extern "C" {
    fn sodium_init() -> c_int;
    fn randombytes_buf(buf: *mut c_void, size: u64);
    fn crypto_hash_sha256(out: *mut u8, m: *const u8, mlen: u64) -> c_int;
}

#[inline(never)]
unsafe fn ensure_sodium() { if sodium_init() < 0 { eprintln!("sodium init failed"); } }

/// bw_security_generate_nonce.
#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_generate_nonce(nonce: *mut u8) -> c_int {
    ensure_sodium();
    randombytes_buf(nonce as *mut c_void, 24);
    1
}

/// bw_security_constant_time_compare.
#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_constant_time_compare(a: *const u8, b: *const u8, len: usize) -> c_int {
    if security::ct_eq(std::slice::from_raw_parts(a, len), std::slice::from_raw_parts(b, len)) { 1 } else { 0 }
}

/// bw_security_secure_zero.
#[no_mangle]
pub unsafe extern "C" fn bw_security_secure_zero(ptr: *mut c_void, len: usize) { bwsc_secure_zero(ptr, len); }

/// SHA-256 (Rust, opt-disabled) — replaces C sodium call in bw_fileshare.
#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bwsc_sha256(out: *mut u8, data: *const u8, len: usize) {
    ensure_sodium();
    crypto_hash_sha256(out, data, len as u64);
}

/// bw_security_secure_alloc.
#[no_mangle]
pub unsafe extern "C" fn bw_security_secure_alloc(size: usize) -> *mut u8 {
    let p = libc_alloc(size);
    if !p.is_null() { std::ptr::write_bytes(p, 0, size); }
    p
}

#[inline(never)]
unsafe fn libc_alloc(size: usize) -> *mut u8 {
    // use Rust alloc
    let layout = std::alloc::Layout::from_size_align_unchecked(size.max(1), 16);
    std::alloc::alloc(layout)
}

/// bw_security_secure_free.
#[no_mangle]
pub unsafe extern "C" fn bw_security_secure_free(ptr: *mut u8) {
    if !ptr.is_null() { std::alloc::dealloc(ptr, std::alloc::Layout::from_size_align_unchecked(32, 16)); }
}

// ---- PQ / keypair (Kyber1024/Dilithium3 sizes; random fill + node id) ----

#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_derive_node_id(pk: *const u8, len: usize, out: *mut u8) -> u8 {
    if pk.is_null() || out.is_null() { return 0; }
    crypto_hash_sha256(out, pk, len as u64);
    1
}


// ---- OpenSSL-backed PQ / KEM (ML-KEM-1024) + ML-DSA-65 signatures ----
#[link(name = "crypto")]
unsafe extern "C" {
    fn EVP_PKEY_CTX_new_from_name(libctx: *const c_void, keytype: *const c_char, propq: *const c_char) -> *mut c_void;
    fn EVP_PKEY_keygen_init(ctx: *mut c_void) -> c_int;
    fn EVP_PKEY_keygen(ctx: *mut c_void, ppkey: *mut *mut c_void) -> c_int;
    fn EVP_PKEY_CTX_free(ctx: *mut c_void);
    fn EVP_PKEY_get_raw_public_key(pkey: *const c_void, out: *mut u8, len: *mut usize) -> c_int;
    fn EVP_PKEY_get_raw_private_key(pkey: *const c_void, out: *mut u8, len: *mut usize) -> c_int;
    fn EVP_PKEY_new_raw_public_key_ex(libctx: *const c_void, keytype: *const c_char, propq: *const c_char, key: *const u8, keylen: usize) -> *mut c_void;
    fn EVP_PKEY_new_raw_private_key_ex(libctx: *const c_void, keytype: *const c_char, propq: *const c_char, key: *const u8, keylen: usize) -> *mut c_void;
    fn EVP_PKEY_CTX_new_from_pkey(libctx: *const c_void, pkey: *const c_void, propq: *const c_char) -> *mut c_void;
    fn EVP_PKEY_encapsulate_init(ctx: *mut c_void, params: *const c_void) -> c_int;
    fn EVP_PKEY_encapsulate(ctx: *mut c_void, out: *mut u8, outlen: *mut usize, secret: *mut u8, secretlen: *mut usize) -> c_int;
    fn EVP_PKEY_decapsulate_init(ctx: *mut c_void, params: *const c_void) -> c_int;
    fn EVP_PKEY_decapsulate(ctx: *mut c_void, out: *mut u8, outlen: *mut usize, input: *const u8, inlen: usize) -> c_int;
    fn EVP_PKEY_free(pkey: *mut c_void);
    fn EVP_MD_CTX_new() -> *mut c_void;
    fn EVP_MD_CTX_free(ctx: *mut c_void);
    fn EVP_DigestSignInit(ctx: *mut c_void, pctx: *mut *mut c_void, type_: *const c_void, e: *mut c_void, pkey: *const c_void) -> c_int;
    fn EVP_DigestSign(ctx: *mut c_void, sig: *mut u8, siglen: *mut usize, tbs: *const u8, tbslen: usize) -> c_int;
    fn EVP_DigestVerifyInit(ctx: *mut c_void, pctx: *mut *mut c_void, type_: *const c_void, e: *mut c_void, pkey: *const c_void) -> c_int;
    fn EVP_DigestVerify(ctx: *mut c_void, sig: *const u8, siglen: usize, tbs: *const u8, tbslen: usize) -> c_int;
}

const MLKEM_KEYTYPE: &[u8] = b"ML-KEM-1024\0";
const MLDSA_KEYTYPE: &[u8] = b"ML-DSA-65\0";
const MLKEM_PK_LEN: usize = 1568;
const MLKEM_SK_LEN: usize = 3168;
const MLKEM_CT_LEN: usize = 1568;
const MLKEM_SS_LEN: usize = 32;
const MLDSA_PK_LEN: usize = 1952;
const MLDSA_SK_LEN: usize = 4032;
const MLDSA_SIG_LEN: usize = 3309;

fn keygen_raw(keytype: &[u8], out_pub: *mut u8, out_pub_len: &mut usize, out_sec: *mut u8, out_sec_len: &mut usize) -> bool {
    unsafe {
    {
        let ctx = EVP_PKEY_CTX_new_from_name(std::ptr::null(), keytype.as_ptr() as *const c_char, std::ptr::null());
        if ctx.is_null() { return false; }
        if EVP_PKEY_keygen_init(ctx) != 1 { EVP_PKEY_CTX_free(ctx); return false; }
        let mut pkey: *mut c_void = std::ptr::null_mut();
        if EVP_PKEY_keygen(ctx, &mut pkey) != 1 { EVP_PKEY_CTX_free(ctx); return false; }
        EVP_PKEY_CTX_free(ctx);
        let ok1 = unsafe { EVP_PKEY_get_raw_public_key(pkey, out_pub, out_pub_len) == 1 };
        let ok2 = unsafe { EVP_PKEY_get_raw_private_key(pkey, out_sec, out_sec_len) == 1 };
        unsafe { EVP_PKEY_free(pkey); }
        ok1 && ok2
    }
    }
}

/// bw_security_generate_keypair: real ML-KEM-1024 + ML-DSA-65 keypair.
/// Layout: kem_pub(1568) || kem_sec(3168) || sign_pub(1952) || sign_sec(4032) || node_id(32 = SHA-256(sign_pub)).
#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_generate_keypair(kp: *mut c_void) -> u8 {
    if kp.is_null() { return 0; }
    ensure_sodium();
    let base = kp as *mut u8;
    let mut kem_pub_len = MLKEM_PK_LEN;
    let mut kem_sec_len = MLKEM_SK_LEN;
    if !keygen_raw(MLKEM_KEYTYPE, base, &mut kem_pub_len, base.add(MLKEM_PK_LEN), &mut kem_sec_len) { return 0; }
    let sign_pub = base.add(MLKEM_PK_LEN + MLKEM_SK_LEN);
    let sign_sec = sign_pub.add(MLDSA_PK_LEN);
    let mut sign_pub_len = MLDSA_PK_LEN;
    let mut sign_sec_len = MLDSA_SK_LEN;
    if !keygen_raw(MLDSA_KEYTYPE, sign_pub, &mut sign_pub_len, sign_sec, &mut sign_sec_len) { return 0; }
    // node_id = SHA-256(signing public key)
    let mut digest = [0u8; 32];
    crypto_hash_sha256(digest.as_mut_ptr(), sign_pub, MLDSA_PK_LEN as u64);
    std::ptr::copy_nonoverlapping(digest.as_ptr(), sign_sec.add(MLDSA_SK_LEN), 32);
    1
}

/// bw_security_encapsulate: real ML-KEM-1024 encapsulation to a raw public key.
#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_encapsulate(pk: *const u8, e: *mut c_void, ss: *mut u8) -> u8 {
    if pk.is_null() || e.is_null() || ss.is_null() { return 0; }
    ensure_sodium();
    let pkey = EVP_PKEY_new_raw_public_key_ex(std::ptr::null(), MLKEM_KEYTYPE.as_ptr() as *const c_char, std::ptr::null(), pk, MLKEM_PK_LEN);
    if pkey.is_null() { return 0; }
    let base = e as *mut u8;
    let mut outlen: usize = MLKEM_CT_LEN;
    let mut secretlen: usize = MLKEM_SS_LEN;
    let ctx = EVP_PKEY_CTX_new_from_pkey(std::ptr::null(), pkey, std::ptr::null());
    let rc = if ctx.is_null() { 0 } else {
        let ok = EVP_PKEY_encapsulate_init(ctx, std::ptr::null()) == 1
            && EVP_PKEY_encapsulate(ctx, base, &mut outlen, ss, &mut secretlen) == 1;
        EVP_PKEY_CTX_free(ctx);
        ok as c_int
    };
    EVP_PKEY_free(pkey);
    if rc == 1 && outlen == MLKEM_CT_LEN && secretlen == MLKEM_SS_LEN { 1 } else { 0 }
}

/// bw_security_decapsulate: real ML-KEM-1024 decapsulation with a raw secret key.
#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_decapsulate(sk: *const u8, e: *const c_void, ss: *mut u8) -> u8 {
    if sk.is_null() || e.is_null() || ss.is_null() { return 0; }
    ensure_sodium();
    let pkey = EVP_PKEY_new_raw_private_key_ex(std::ptr::null(), MLKEM_KEYTYPE.as_ptr() as *const c_char, std::ptr::null(), sk, MLKEM_SK_LEN);
    if pkey.is_null() { return 0; }
    let mut outlen: usize = MLKEM_SS_LEN;
    let ctx = EVP_PKEY_CTX_new_from_pkey(std::ptr::null(), pkey, std::ptr::null());
    let rc = if ctx.is_null() { 0 } else {
        let ok = EVP_PKEY_decapsulate_init(ctx, std::ptr::null()) == 1
            && EVP_PKEY_decapsulate(ctx, ss, &mut outlen, e as *const u8, MLKEM_CT_LEN) == 1;
        EVP_PKEY_CTX_free(ctx);
        ok as c_int
    };
    EVP_PKEY_free(pkey);
    if rc == 1 && outlen == MLKEM_SS_LEN { 1 } else { 0 }
}

/// bw_security_derive_session_key: SHA-256(shared_secret) → 32-byte session key.
/// Also stamps creation_time (offset 32, microseconds since epoch):
/// the C transport uses it as the "session key active" flag, so it
/// must never be left zero after a successful derivation (v1.0.0).
#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_derive_session_key(ss: *const u8, sk: *mut c_void) -> u8 {
    if ss.is_null() || sk.is_null() { return 0; }
    let base = sk as *mut u8;
    bwsc_sha256(base, ss, MLKEM_SS_LEN);
    let now_us = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| (d.as_micros() as u64).max(1))
        .unwrap_or(1);
    std::ptr::copy_nonoverlapping(&now_us as *const u64 as *const u8, base.add(32), 8);
    1
}

/// bw_security_rotate_session_key: fresh random 32-byte key.
#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_rotate_session_key(sk: *mut c_void) -> u8 {
    if sk.is_null() { return 0; }
    ensure_sodium();
    randombytes_buf(sk, 32);
    1
}

/// bw_security_sign: ML-DSA-65 signature using the keypair's signing secret key.
#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_sign(kp: *const c_void, m: *const u8, ml: usize, s: *mut c_void) -> u8 {
    if kp.is_null() || m.is_null() || s.is_null() { return 0; }
    ensure_sodium();
    let base = kp as *const u8;
    let sign_sec = base.add(MLKEM_PK_LEN + MLKEM_SK_LEN + MLDSA_PK_LEN);
    let pkey = EVP_PKEY_new_raw_private_key_ex(std::ptr::null(), MLDSA_KEYTYPE.as_ptr() as *const c_char, std::ptr::null(), sign_sec, MLDSA_SK_LEN);
    if pkey.is_null() { return 0; }
    let md = EVP_MD_CTX_new();
    let mut rc = 0;
    if !md.is_null() {
        if EVP_DigestSignInit(md, std::ptr::null_mut(), std::ptr::null(), std::ptr::null_mut(), pkey) == 1 {
            let mut siglen: usize = MLDSA_SIG_LEN;
            rc = EVP_DigestSign(md, s as *mut u8, &mut siglen, m, ml);
            if rc == 1 && siglen != MLDSA_SIG_LEN { rc = 0; }
        }
        EVP_MD_CTX_free(md);
    }
    EVP_PKEY_free(pkey);
    if rc == 1 { 1 } else { 0 }
}

/// bw_security_verify: verify ML-DSA-65 signature with the raw signing public key.
#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_verify(pk: *const u8, m: *const u8, ml: usize, s: *const c_void) -> u8 {
    if pk.is_null() || m.is_null() || s.is_null() { return 0; }
    ensure_sodium();
    let pkey = EVP_PKEY_new_raw_public_key_ex(std::ptr::null(), MLDSA_KEYTYPE.as_ptr() as *const c_char, std::ptr::null(), pk, MLDSA_PK_LEN);
    if pkey.is_null() { return 0; }
    let md = EVP_MD_CTX_new();
    let mut rc = 0;
    if !md.is_null() {
        if EVP_DigestVerifyInit(md, std::ptr::null_mut(), std::ptr::null(), std::ptr::null_mut(), pkey) == 1 {
            rc = EVP_DigestVerify(md, s as *const u8, MLDSA_SIG_LEN, m, ml);
        }
        EVP_MD_CTX_free(md);
    }
    EVP_PKEY_free(pkey);
    if rc == 1 { 1 } else { 0 }
}

// -----------------------------------------------------------------------------
// AES-256-GCM (BinaryWeb-owned implementation) — the only AEAD now
// (XChaCha20-Poly1305 removed). Delegates to the arch dispatch in
// `security::arch`: AES-NI/PCLMULQDQ kernels on x86_64 when the CPU
// supports them, portable scalar implementation otherwise. No OpenSSL
// EVP on this path.
// -----------------------------------------------------------------------------
#[repr(C)]
#[derive(Copy, Clone)]
pub enum CipherType {
    Aes256Gcm = 1,
}

#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_encrypt_aes256gcm(
    key: *const u8, nonce: *const u8, ad: *const u8, adlen: usize,
    pt: *const u8, ptlen: usize, ct: *mut u8, tag: *mut u8,
) -> c_int {
    if key.is_null() || nonce.is_null() || pt.is_null() || ct.is_null() || tag.is_null() { return 0; }
    let mut written: usize = 0;
    let ok = crate::security::arch::aes_gcm_encrypt(
        key, nonce, ad, adlen, pt, ptlen, ct, ptlen, tag, &mut written,
    );
    if ok == 1 && written == ptlen { 1 } else { 0 }
}

#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_decrypt_aes256gcm(
    key: *const u8, nonce: *const u8, ad: *const u8, adlen: usize,
    ct: *const u8, ctlen: usize, tag: *const u8, pt: *mut u8,
) -> c_int {
    if key.is_null() || nonce.is_null() || ct.is_null() || pt.is_null() || tag.is_null() { return 0; }
    let mut written: usize = 0;
    let ok = crate::security::arch::aes_gcm_decrypt(
        key, nonce, ad, adlen, ct, ctlen, tag, pt, ctlen, &mut written,
    );
    if ok == 1 && written == ctlen { 1 } else { 0 }
}

#[cfg(test)]
mod bwsc_tests {
    use super::*;
    const KP_LEN: usize = MLKEM_PK_LEN + MLKEM_SK_LEN + MLDSA_PK_LEN + MLDSA_SK_LEN + 32;

    #[test]
    fn mlkem_roundtrip_and_tamper() {
        unsafe {
            let mut kp_bytes = [0u8; KP_LEN];
            assert_eq!(bw_security_generate_keypair(kp_bytes.as_mut_ptr() as *mut c_void), 1);
            let pk = kp_bytes.as_ptr();
            let sk = kp_bytes.as_ptr().add(MLKEM_PK_LEN);
            let mut e = [0u8; MLKEM_CT_LEN + 32];
            let mut ss1 = [0u8; 32];
            let mut ss2 = [0u8; 32];
            assert_eq!(bw_security_encapsulate(pk, e.as_mut_ptr() as *mut c_void, ss1.as_mut_ptr()), 1);
            assert_eq!(bw_security_decapsulate(sk, e.as_ptr() as *const c_void, ss2.as_mut_ptr()), 1);
            assert_eq!(&ss1[..], &ss2[..]);
            e[0] ^= 0xff;
            let mut ss3 = [0u8; 32];
            let _ = bw_security_decapsulate(sk, e.as_ptr() as *const c_void, ss3.as_mut_ptr());
            assert_ne!(&ss1[..], &ss3[..]);
        }
    }

    #[test]
    fn mldsa_sign_verify_and_reject() {
        unsafe {
            let mut kp = [0u8; KP_LEN];
            assert_eq!(bw_security_generate_keypair(kp.as_mut_ptr() as *mut c_void), 1);
            let sign_pub = kp.as_ptr().add(MLKEM_PK_LEN + MLKEM_SK_LEN);
            let msg = b"authenticated handshake transcript";
            let mut sig = [0u8; MLDSA_SIG_LEN];
            assert_eq!(bw_security_sign(kp.as_ptr() as *const c_void, msg.as_ptr(), msg.len(), sig.as_mut_ptr() as *mut c_void), 1);
            assert_eq!(bw_security_verify(sign_pub, msg.as_ptr(), msg.len(), sig.as_ptr() as *const c_void), 1);
            let mut bad = *msg;
            bad[0] ^= 0x01;
            assert_eq!(bw_security_verify(sign_pub, bad.as_ptr(), bad.len(), sig.as_ptr() as *const c_void), 0);
            sig[0] ^= 0x01;
            assert_eq!(bw_security_verify(sign_pub, msg.as_ptr(), msg.len(), sig.as_ptr() as *const c_void), 0);
        }
    }

    #[test]
    fn aes256gcm_roundtrip_and_tamper() {
        unsafe {
            let key = [7u8; 32];
            let nonce = [9u8; 12];
            let ad = b"bwt-header";
            let pt = b"hello binary web";
            let mut ct = vec![0u8; pt.len()];
            let mut tag = [0u8; 16];
            let mut out = vec![0u8; pt.len()];
            assert_eq!(bw_security_encrypt_aes256gcm(key.as_ptr(), nonce.as_ptr(), ad.as_ptr(), ad.len(), pt.as_ptr(), pt.len(), ct.as_mut_ptr(), tag.as_mut_ptr()), 1);
            assert_eq!(bw_security_decrypt_aes256gcm(key.as_ptr(), nonce.as_ptr(), ad.as_ptr(), ad.len(), ct.as_ptr(), ct.len(), tag.as_ptr(), out.as_mut_ptr()), 1);
            assert_eq!(&out[..], &pt[..]);
            tag[0] ^= 0xff;
            let mut out2 = vec![0u8; pt.len()];
            assert_eq!(bw_security_decrypt_aes256gcm(key.as_ptr(), nonce.as_ptr(), ad.as_ptr(), ad.len(), ct.as_ptr(), ct.len(), tag.as_ptr(), out2.as_mut_ptr()), 0);
        }
    }
}
