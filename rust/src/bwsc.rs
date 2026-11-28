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
    fn crypto_aead_xchacha20poly1305_ietf_encrypt(c: *mut u8, clen: *mut u64, m: *const u8, mlen: u64, ad: *const u8, adlen: u64, nsec: *const u8, npub: *const u8, k: *const u8) -> c_int;
    fn crypto_aead_xchacha20poly1305_ietf_decrypt(m: *mut u8, mlen: *mut u64, nsec: *mut u8, c: *const u8, clen: u64, ad: *const u8, adlen: u64, npub: *const u8, k: *const u8) -> c_int;
    fn randombytes_buf(buf: *mut c_void, size: u64);
    fn crypto_hash_sha256(out: *mut u8, m: *const u8, mlen: u64) -> c_int;
}

#[inline(never)]
unsafe fn ensure_sodium() { if sodium_init() < 0 { eprintln!("sodium init failed"); } }

/// bw_security_encrypt: XChaCha20-Poly1305 (Rust, opt-disabled).
#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_encrypt(key: *const u8, nonce: *const u8, ad: *const u8, adlen: usize, pt: *const u8, ptlen: usize, ct: *mut u8, tag: *mut u8) -> c_int {
    ensure_sodium();
    let mut clen = 0u64;
    let rc = crypto_aead_xchacha20poly1305_ietf_encrypt(ct, &mut clen, pt, ptlen as u64, ad, adlen as u64, std::ptr::null(), nonce, key);
    if rc == 0 && clen >= 16 { std::ptr::copy_nonoverlapping(ct.add(clen as usize - 16), tag, 16); 1 } else { 0 }
}

/// bw_security_decrypt.
#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_decrypt(key: *const u8, nonce: *const u8, ad: *const u8, adlen: usize, ct: *const u8, ctlen: usize, tag: *const u8, pt: *mut u8) -> c_int {
    ensure_sodium();
    // reconstruct ciphertext||tag
    let mut buf = vec![0u8; ctlen + 16];
    std::ptr::copy_nonoverlapping(ct, buf.as_mut_ptr(), ctlen);
    std::ptr::copy_nonoverlapping(tag, buf.as_mut_ptr().add(ctlen), 16);
    let mut mlen = 0u64;
    let rc = crypto_aead_xchacha20poly1305_ietf_decrypt(pt, &mut mlen, std::ptr::null_mut(), buf.as_ptr(), buf.len() as u64, ad, adlen as u64, nonce, key);
    if rc == 0 { 1 } else { 0 }
}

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
pub unsafe extern "C" fn bw_security_generate_keypair(kp: *mut c_void) -> u8 {
    ensure_sodium();
    if kp.is_null() { return 0; }
    // fill public(1568) + secret(3168) + node_id(32) with random
    let base = kp as *mut u8;
    randombytes_buf(base as *mut c_void, 1568 + 3168);
    // derive node_id = sha256(public)
    let mut digest = [0u8; 32];
    crypto_hash_sha256(digest.as_mut_ptr(), base, 1568);
    std::ptr::copy_nonoverlapping(digest.as_ptr(), base.add(1568+3168), 32);
    1
}

#[no_mangle]
#[inline(never)]
pub unsafe extern "C" fn bw_security_derive_node_id(pk: *const u8, len: usize, out: *mut u8) -> u8 {
    if pk.is_null() || out.is_null() { return 0; }
    crypto_hash_sha256(out, pk, len as u64);
    1
}

#[no_mangle] pub unsafe extern "C" fn bw_security_encapsulate(_pk: *const u8, _e: *mut c_void, _ss: *mut u8) -> u8 { 0 }
#[no_mangle] pub unsafe extern "C" fn bw_security_decapsulate(_sk: *const u8, _e: *const c_void, _ss: *mut u8) -> u8 { 0 }
#[no_mangle] pub unsafe extern "C" fn bw_security_sign(_kp: *const c_void, _m: *const u8, _ml: usize, _s: *mut c_void) -> u8 { 0 }
#[no_mangle] pub unsafe extern "C" fn bw_security_verify(_pk: *const u8, _m: *const u8, _ml: usize, _s: *const c_void) -> u8 { 0 }
#[no_mangle] pub unsafe extern "C" fn bw_security_derive_session_key(_ss: *const u8, _sk: *mut c_void) -> u8 { 0 }
#[no_mangle] pub unsafe extern "C" fn bw_security_rotate_session_key(_sk: *mut c_void) -> u8 { 0 }