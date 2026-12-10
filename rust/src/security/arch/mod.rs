//! Architecture-specific cryptographic implementations
//!
//! Provides hardware-accelerated crypto for different architectures:
//! - x86_64: AES-NI, CLMUL (PCLMULQDQ), CRC32C (SSE4.2), SHA-NI
//! - Fallback: portable Rust implementations
//!
//! The per-arch modules provide the low-level intrinsics kernels
//! (`aes_gcm_*`, `xchacha_*`, `crc32c_sse42`). This module
//! adds the unified, cross-architecture API consumed by the rest of the
//! security tree — `sha256`, `crc32c`, `constant_time_eq`, `secure_zero`,
//! `secure_alloc`, `secure_free` — so callers never cfg on the target.

#[cfg(target_arch = "x86_64")]
mod x86_64;

/// Portable (scalar) implementations of AES-256-GCM and
/// XChaCha20-Poly1305, compiled on every architecture. On x86_64 the
/// dispatch functions below prefer the AES-NI/PCLMULQDQ kernels when
/// the CPU supports them and fall back to this module otherwise;
/// XChaCha20-Poly1305 always runs here (correct on every target).
#[allow(dead_code)]
mod fallback;

// Re-export constants (single definition site; per-arch files do not
// redefine these).
pub const AES_GCM_KEY_LEN: usize = 32;
pub const AES_GCM_NONCE_LEN: usize = 12;
pub const AES_GCM_TAG_LEN: usize = 16;
pub const XCHACHA_KEY_LEN: usize = 32;
pub const XCHACHA_NONCE_LEN: usize = 24;
pub const XCHACHA_TAG_LEN: usize = 16;

// ---------------------------------------------------------------------------
// AEAD dispatch (unified signature consumed by `aead` and `bwsc`)
// ---------------------------------------------------------------------------
//
// All four functions return 1 on success (and set `*written`), 0 on
// failure. On x86_64 the AES-NI kernels run only when every feature
// they need is present at runtime; otherwise the portable scalar
// implementations in `fallback` are used. Both paths produce
// byte-identical output (asserted by tests in each kernel module).
// XChaCha20-Poly1305 is always the portable implementation.

/// AES-256-GCM encryption. `ptlen` must be ≤ `ctcap`; writes `ptlen`
/// ciphertext bytes to `ct`, the 16-byte tag to `tag`, `ptlen` to
/// `*written`. Returns 1 on success, 0 on failure.
pub unsafe fn aes_gcm_encrypt(
    key: *const u8,
    nonce: *const u8,
    ad: *const u8,
    adlen: usize,
    pt: *const u8,
    ptlen: usize,
    ct: *mut u8,
    ctcap: usize,
    tag: *mut u8,
    written: *mut usize,
) -> i32 {
    #[cfg(target_arch = "x86_64")]
    {
        if std::is_x86_feature_detected!("aes")
            && std::is_x86_feature_detected!("pclmulqdq")
            && std::is_x86_feature_detected!("sse4.1")
            && std::is_x86_feature_detected!("ssse3")
        {
            return unsafe {
                x86_64::aes_gcm_encrypt(key, nonce, ad, adlen, pt, ptlen, ct, ctcap, tag, written)
            };
        }
    }
    #[allow(unreachable_code)]
    unsafe { fallback::aes_gcm_encrypt(key, nonce, ad, adlen, pt, ptlen, ct, ctcap, tag, written) }
}

/// AES-256-GCM decryption. Verifies the tag before producing any
/// plaintext; returns 1 on success (plaintext in `pt`, `ctlen` in
/// `*written`), 0 on failure.
pub unsafe fn aes_gcm_decrypt(
    key: *const u8,
    nonce: *const u8,
    ad: *const u8,
    adlen: usize,
    ct: *const u8,
    ctlen: usize,
    tag: *const u8,
    pt: *mut u8,
    ptcap: usize,
    written: *mut usize,
) -> i32 {
    #[cfg(target_arch = "x86_64")]
    {
        if std::is_x86_feature_detected!("aes")
            && std::is_x86_feature_detected!("pclmulqdq")
            && std::is_x86_feature_detected!("sse4.1")
            && std::is_x86_feature_detected!("ssse3")
        {
            return unsafe {
                x86_64::aes_gcm_decrypt(key, nonce, ad, adlen, ct, ctlen, tag, pt, ptcap, written)
            };
        }
    }
    #[allow(unreachable_code)]
    unsafe { fallback::aes_gcm_decrypt(key, nonce, ad, adlen, ct, ctlen, tag, pt, ptcap, written) }
}

/// XChaCha20-Poly1305 encryption (portable implementation on every
/// architecture). Returns 1 on success, 0 on failure.
pub unsafe fn xchacha_encrypt(
    key: *const u8,
    nonce: *const u8,
    ad: *const u8,
    adlen: usize,
    pt: *const u8,
    ptlen: usize,
    ct: *mut u8,
    ctcap: usize,
    tag: *mut u8,
    written: *mut usize,
) -> i32 {
    unsafe { fallback::xchacha_encrypt(key, nonce, ad, adlen, pt, ptlen, ct, ctcap, tag, written) }
}

/// XChaCha20-Poly1305 decryption (portable implementation on every
/// architecture). Returns 1 on success, 0 on failure.
pub unsafe fn xchacha_decrypt(
    key: *const u8,
    nonce: *const u8,
    ad: *const u8,
    adlen: usize,
    ct: *const u8,
    ctlen: usize,
    tag: *const u8,
    pt: *mut u8,
    ptcap: usize,
    written: *mut usize,
) -> i32 {
    unsafe { fallback::xchacha_decrypt(key, nonce, ad, adlen, ct, ctlen, tag, pt, ptcap, written) }
}

// ---------------------------------------------------------------------------
// Unified cross-architecture API
// ---------------------------------------------------------------------------

/// Portable CRC32C (Castagnoli) reference loop, used when no hardware
/// CRC32C path is available at runtime/target.
fn crc32c_portable(data: *const u8, len: usize) -> u32 {
    let mut crc = 0xffffffffu32;
    for i in 0..len {
        crc ^= unsafe { *data.add(i) } as u32;
        for _ in 0..8 {
            // Mask is 0xFFFF_FFFF when the LSB is set, else 0.
            let mask = 0u32.wrapping_sub(crc & 1);
            crc = (crc >> 1) ^ (0x82f63b78u32 & mask);
        }
    }
    !crc
}

/// Unified CRC32C: SSE4.2 on x86_64 (runtime-detected), portable
/// loop elsewhere. The result is the standard finalized CRC-32C
/// (init/final XOR applied), matching `crc32` in the crate root.
pub fn crc32c(data: *const u8, len: usize) -> u32 {
    #[cfg(target_arch = "x86_64")]
    {
        if std::is_x86_feature_detected!("sse4.2") {
            return unsafe { !x86_64::crc32c_sse42(data, len, 0xffffffff) };
        }
    }
    #[allow(unreachable_code)]
    crc32c_portable(data, len)
}

/// Unified constant-time comparison over raw pointers.
/// Returns 1 when the slices are equal, 0 otherwise.
pub fn constant_time_eq(a: *const u8, alen: usize, b: *const u8, blen: usize) -> i32 {
    if alen != blen {
        return 0;
    }
    #[cfg(target_arch = "x86_64")]
    {
        unsafe extern "C" {
            fn bw_ct_memcmp_x86_64(a: *const u8, b: *const u8, n: usize) -> i32;
        }
        return if unsafe { bw_ct_memcmp_x86_64(a, b, alen) } == 0 { 1 } else { 0 };
    }
    #[allow(unreachable_code)]
    {
        let mut diff = 0u8;
        for i in 0..alen {
            diff |= unsafe { *a.add(i) ^ *b.add(i) };
        }
        if diff == 0 { 1 } else { 0 }
    }
}

/// Unified secure zero over a raw pointer (non-elidable).
pub fn secure_zero(ptr: *mut u8, len: usize) {
    #[cfg(target_arch = "x86_64")]
    {
        unsafe extern "C" {
            fn bw_secure_zero_x86_64(ptr: *mut u8, n: usize);
        }
        unsafe { bw_secure_zero_x86_64(ptr, len) }
        return;
    }
    #[cfg(not(target_arch = "x86_64"))]
    {
        for i in 0..len {
            unsafe { *ptr.add(i) = 0; }
        }
        core::sync::atomic::compiler_fence(core::sync::atomic::Ordering::SeqCst);
    }
}

/// Secure allocation (zeroed, 16-byte aligned). Delegates to
/// `crate::security::alloc` so alloc/free always agree on layout.
pub fn secure_alloc(size: usize) -> *mut u8 {
    crate::security::alloc::secure_alloc(size)
}

/// Secure free with zeroization. `size` must match the allocation size
/// passed to `secure_alloc`.
pub fn secure_free(ptr: *mut u8, size: usize) {
    crate::security::alloc::secure_free(ptr, size)
}

// ---------------------------------------------------------------------------
// Portable SHA-256 (FIPS 180-4)
// ---------------------------------------------------------------------------

const SHA256_K: [u32; 64] = [
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
];

fn sha256_compress(h: &mut [u32; 8], block: &[u8]) {
    debug_assert_eq!(block.len(), 64);
    let mut w = [0u32; 64];
    for i in 0..16 {
        w[i] = u32::from_be_bytes([block[i * 4], block[i * 4 + 1], block[i * 4 + 2], block[i * 4 + 3]]);
    }
    for i in 16..64 {
        let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
        let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16]
            .wrapping_add(s0)
            .wrapping_add(w[i - 7])
            .wrapping_add(s1);
    }

    let (mut a, mut b, mut c, mut d, mut e, mut f, mut g, mut hh) =
        (h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7]);

    for i in 0..64 {
        let s1 = e.rotate_right(6) ^ e.rotate_right(11) ^ e.rotate_right(25);
        let ch = (e & f) ^ ((!e) & g);
        let t1 = hh
            .wrapping_add(s1)
            .wrapping_add(ch)
            .wrapping_add(SHA256_K[i])
            .wrapping_add(w[i]);
        let s0 = a.rotate_right(2) ^ a.rotate_right(13) ^ a.rotate_right(22);
        let maj = (a & b) ^ (a & c) ^ (b & c);
        let t2 = s0.wrapping_add(maj);

        hh = g;
        g = f;
        f = e;
        e = d.wrapping_add(t1);
        d = c;
        c = b;
        b = a;
        a = t1.wrapping_add(t2);
    }

    h[0] = h[0].wrapping_add(a);
    h[1] = h[1].wrapping_add(b);
    h[2] = h[2].wrapping_add(c);
    h[3] = h[3].wrapping_add(d);
    h[4] = h[4].wrapping_add(e);
    h[5] = h[5].wrapping_add(f);
    h[6] = h[6].wrapping_add(g);
    h[7] = h[7].wrapping_add(hh);
}

/// SHA-256 digest of `data[0..len]` written to `out` (32 bytes).
/// Portable FIPS 180-4 implementation used on every architecture; the
/// previous fallback stub wrote zeroes and is gone.
pub fn sha256(out: *mut u8, data: *const u8, len: usize) {
    let mut h: [u32; 8] = [
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    ];

    let msg: &[u8] = if len == 0 || data.is_null() {
        &[]
    } else {
        unsafe { core::slice::from_raw_parts(data, len) }
    };
    let bitlen = (len as u64).wrapping_mul(8);

    let mut chunks = msg.chunks_exact(64);
    for block in &mut chunks {
        sha256_compress(&mut h, block);
    }
    let rem = chunks.remainder();

    let mut tail = [0u8; 128];
    tail[..rem.len()].copy_from_slice(rem);
    tail[rem.len()] = 0x80;
    let tail_len = if rem.len() < 56 { 64 } else { 128 };
    tail[tail_len - 8..tail_len].copy_from_slice(&bitlen.to_be_bytes());
    for block in tail[..tail_len].chunks_exact(64) {
        sha256_compress(&mut h, block);
    }

    let mut digest = [0u8; 32];
    for (i, word) in h.iter().enumerate() {
        digest[i * 4..i * 4 + 4].copy_from_slice(&word.to_be_bytes());
    }
    unsafe { core::ptr::copy_nonoverlapping(digest.as_ptr(), out, 32) };
}

#[cfg(test)]
mod tests {
    use super::*;

    fn hex(bytes: &[u8]) -> String {
        bytes.iter().map(|b| format!("{:02x}", b)).collect()
    }

    #[test]
    fn sha256_known_vectors() {
        let mut out = [0u8; 32];
        sha256(out.as_mut_ptr(), b"abc".as_ptr(), 3);
        assert_eq!(
            hex(&out),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        );

        let mut out = [0u8; 32];
        sha256(out.as_mut_ptr(), std::ptr::null(), 0);
        assert_eq!(
            hex(&out),
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
        );

        // 56-byte message: exercises the two-block padding path.
        let msg = b"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        let mut out = [0u8; 32];
        sha256(out.as_mut_ptr(), msg.as_ptr(), msg.len());
        assert_eq!(
            hex(&out),
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"
        );
    }

    #[test]
    fn crc32c_unified_matches_root_value() {
        assert_eq!(crc32c(b"123456789".as_ptr(), 9), 0xe306_9283);
        assert_eq!(crc32c_portable(b"123456789".as_ptr(), 9), 0xe306_9283);
    }

    #[test]
    fn constant_time_eq_basics() {
        assert_eq!(constant_time_eq(b"abc".as_ptr(), 3, b"abc".as_ptr(), 3), 1);
        assert_eq!(constant_time_eq(b"abc".as_ptr(), 3, b"abd".as_ptr(), 3), 0);
        assert_eq!(constant_time_eq(b"abc".as_ptr(), 3, b"ab".as_ptr(), 2), 0);
    }
}
