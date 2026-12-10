//! x86_64 hardware-accelerated crypto kernels.
//!
//! Everything hot is written as textual assembly (`core::arch::asm`)
//! operating directly on the hardware instructions:
//! - AES-256 key expansion: `aeskeygenassist` + `pshufd` + `pslldq`
//! - AES-256 block encryption: `aesenc` rounds + `aesenclast`
//! - GHASH: `pclmulqdq` carry-less multiply with polynomial
//!   reduction for x^128 + x^7 + x^2 + x + 1
//! - CRC32C: `crc32` instruction loop
//!
//! The AES-256-GCM built on these kernels is the standard
//! construction (SP 800-38D): CTR from J0+1, full GHASH over
//! AAD || C || lengths, tag = E(K, J0) ^ GHASH, and decrypt verifies
//! the tag (constant-time) before producing any plaintext. Output
//! is byte-identical to the portable implementation in
//! `super::fallback` (asserted by tests) — hardware acceleration
//! only, never a different wire format.
//!
//! Requires runtime detection of aes + pclmulqdq + sse4.1 (+ssse3
//! for the GHASH byte reversal); callers in `super` dispatch here
//! only when `is_x86_feature_detected!` reports them present.

#[cfg(target_arch = "x86_64")]
use core::arch::asm;
#[cfg(target_arch = "x86_64")]
use core::arch::x86_64::*;

// ===========================================================================
// AES-256 key expansion (aeskeygenassist)
// ===========================================================================

const AES_ROUND_KEYS: usize = 15;
type AesSchedule = [__m128i; AES_ROUND_KEYS];

#[inline]
#[target_feature(enable = "aes,sse2,ssse3")]
unsafe fn aes256_expand_even(prev2: __m128i, prev1: __m128i, rcon: u8) -> __m128i {
    // The aeskeygenassist immediate must be a literal in the asm
    // template, so dispatch on the (fixed, known) rcon values.
    macro_rules! expand {
        ($line:literal) => {{
            let mut assist = _mm_setzero_si128();
            let mut t = prev2;
            let mut tmp = _mm_setzero_si128();
            asm!(
                $line,
                "pshufd {assist}, {assist}, 0xff",
                "movdqa {tmp}, {t}",
                "pslldq {tmp}, 4",
                "pxor {t}, {tmp}",
                "movdqa {tmp}, {t}",
                "pslldq {tmp}, 4",
                "pxor {t}, {tmp}",
                "movdqa {tmp}, {t}",
                "pslldq {tmp}, 4",
                "pxor {t}, {tmp}",
                "pxor {assist}, {t}",
                assist = inout(xmm_reg) assist,
                prev1 = in(xmm_reg) prev1,
                t = inout(xmm_reg) t,
                tmp = out(xmm_reg) _,
            );
            assist
        }};
    }
    match rcon {
        0x01 => expand!("aeskeygenassist {assist}, {prev1}, 0x01"),
        0x02 => expand!("aeskeygenassist {assist}, {prev1}, 0x02"),
        0x04 => expand!("aeskeygenassist {assist}, {prev1}, 0x04"),
        0x08 => expand!("aeskeygenassist {assist}, {prev1}, 0x08"),
        0x10 => expand!("aeskeygenassist {assist}, {prev1}, 0x10"),
        0x20 => expand!("aeskeygenassist {assist}, {prev1}, 0x20"),
        0x40 => expand!("aeskeygenassist {assist}, {prev1}, 0x40"),
        _ => expand!("aeskeygenassist {assist}, {prev1}, 0x01"),
    }
}

#[inline]
#[target_feature(enable = "aes,sse2,ssse3")]
unsafe fn aes256_expand_odd(prev2: __m128i, prev1: __m128i) -> __m128i {
    // AES-256 middle words: SubWord-only step (rcon 0x00, shuffle 0xaa).
    let mut assist = _mm_setzero_si128();
    let mut t = prev2;
    let mut tmp = _mm_setzero_si128();
    asm!(
        "aeskeygenassist {assist}, {prev1}, 0x00",
        "pshufd {assist}, {assist}, 0xaa",
        "movdqa {tmp}, {t}",
        "pslldq {tmp}, 4",
        "pxor {t}, {tmp}",
        "movdqa {tmp}, {t}",
        "pslldq {tmp}, 4",
        "pxor {t}, {tmp}",
        "movdqa {tmp}, {t}",
        "pslldq {tmp}, 4",
        "pxor {t}, {tmp}",
        "pxor {assist}, {t}",
        assist = inout(xmm_reg) assist,
        prev1 = in(xmm_reg) prev1,
        t = inout(xmm_reg) t,
        tmp = out(xmm_reg) _,
    );
    assist
}

#[inline]
#[target_feature(enable = "aes,sse2,ssse3")]
unsafe fn aes256_expand_key(key: *const u8) -> AesSchedule {
    let mut sched = [_mm_setzero_si128(); AES_ROUND_KEYS];
    sched[0] = _mm_loadu_si128(key as *const __m128i);
    sched[1] = _mm_loadu_si128(key.add(16) as *const __m128i);
    const RCON: [u8; 7] = [0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40];
    let mut i = 2usize;
    let mut r = 0usize;
    while i < AES_ROUND_KEYS {
        sched[i] = aes256_expand_even(sched[i - 2], sched[i - 1], RCON[r]);
        r += 1;
        i += 1;
        if i < AES_ROUND_KEYS {
            sched[i] = aes256_expand_odd(sched[i - 2], sched[i - 1]);
            i += 1;
        }
    }
    sched
}

// ===========================================================================
// AES-256 block encryption (aesenc / aesenclast)
// ===========================================================================

#[inline]
#[target_feature(enable = "aes,sse2")]
unsafe fn aes256_encrypt_block(block: __m128i, sched: &AesSchedule) -> __m128i {
    let mut state = block;
    let rk = sched.as_ptr();
    asm!(
        "pxor {s}, [{rk}]",
        "aesenc {s}, [{rk} + 16]",
        "aesenc {s}, [{rk} + 32]",
        "aesenc {s}, [{rk} + 48]",
        "aesenc {s}, [{rk} + 64]",
        "aesenc {s}, [{rk} + 80]",
        "aesenc {s}, [{rk} + 96]",
        "aesenc {s}, [{rk} + 112]",
        "aesenc {s}, [{rk} + 128]",
        "aesenc {s}, [{rk} + 144]",
        "aesenc {s}, [{rk} + 160]",
        "aesenc {s}, [{rk} + 176]",
        "aesenc {s}, [{rk} + 192]",
        "aesenc {s}, [{rk} + 208]",
        "aesenclast {s}, [{rk} + 224]",
        s = inout(xmm_reg) state,
        rk = in(reg) rk,
    );
    state
}

// ===========================================================================
// GHASH carry-less multiply (pclmulqdq) with modular reduction
// ===========================================================================

/// Reversal table for one nibble (bit-reverse within 4 bits).
const REV4: [u8; 16] = [0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15];

/// Reverse the bits of every byte in a 128-bit vector, in place
/// (byte order unchanged). Converts between the GCM block memory
/// order (first bit = coefficient of x^127) and PCLMULQDQ operand
/// order (bit i = coefficient of x^i); its own inverse.
#[inline]
#[target_feature(enable = "ssse3,sse2")]
unsafe fn bitrev_bytes128(v: __m128i) -> __m128i {
    let lut = _mm_loadu_si128(REV4.as_ptr() as *const __m128i);
    let lo4 = _mm_and_si128(v, _mm_set1_epi8(0x0f));
    let hi4 = _mm_and_si128(_mm_srli_epi32(v, 4), _mm_set1_epi8(0x0f));
    let lo = _mm_shuffle_epi8(lut, lo4);
    let hi = _mm_shuffle_epi8(lut, hi4);
    // Bit-reversed byte: low nibble lands in the high half and
    // vice versa.
    _mm_or_si128(hi, _mm_and_si128(_mm_slli_epi32(lo, 4), _mm_set1_epi8(-16)))
}

/// Multiply two GCM blocks in GF(2^128). Operands and result are in
/// ordinary little-endian memory order; internally the bits of each
/// byte are reversed into polynomial space (bit i = coefficient of
/// x^i for PCLMULQDQ), multiplied with four pclmulqdq instructions,
/// then reduced:
///
/// P = hi:lo (256-bit product);  x^128 == x^7 + x^2 + x + 1 (mod m),
/// so P == lo ^ hi*(x^7+x^2+x+1). The parts of hi<<k that overflow
/// 128 bits fold back as Ov*(x^7+x^2+x+1) with
/// Ov = (hi>>127) ^ (hi>>126) ^ (hi>>121), which fits in 7 bits.
#[inline]
#[target_feature(enable = "pclmulqdq,sse2,ssse3")]
unsafe fn ghash_mul(x: __m128i, y: __m128i) -> __m128i {
    let xr = bitrev_bytes128(x);
    let yr = bitrev_bytes128(y);

    let mut lo = _mm_setzero_si128();
    let mut hi = _mm_setzero_si128();
    let mut mid = _mm_setzero_si128();
    let mut tmp = _mm_setzero_si128();
    let mut ov = _mm_setzero_si128();
    let mut r1 = _mm_setzero_si128();
    let mut r2 = _mm_setzero_si128();
    let mut r7 = _mm_setzero_si128();
    let mut o1 = _mm_setzero_si128();
    let mut o2 = _mm_setzero_si128();
    let mut o7 = _mm_setzero_si128();

    asm!(
        // 256-bit product: t0 = lo*lo, t1 = hi*hi, mid = lo*hi ^ hi*lo
        "movdqa {lo}, {x}",
        "pclmulqdq {lo}, {y}, 0x00",
        "movdqa {hi}, {x}",
        "pclmulqdq {hi}, {y}, 0x11",
        "movdqa {mid}, {x}",
        "pclmulqdq {mid}, {y}, 0x01",
        "movdqa {tmp}, {x}",
        "pclmulqdq {tmp}, {y}, 0x10",
        "pxor {mid}, {tmp}",
        // lo128 = t0 ^ (mid << 64); hi128 = t1 ^ (mid >> 64)
        "movdqa {tmp}, {mid}",
        "pslldq {tmp}, 8",
        "pxor {lo}, {tmp}",
        "psrldq {mid}, 8",
        "pxor {hi}, {mid}",
        // Ov = (hi >> 121) ^ (hi >> 126) ^ (hi >> 127)
        "movdqa {ov}, {hi}",
        "psrldq {ov}, 8",
        "psrlq {ov}, 57",
        "movdqa {tmp}, {hi}",
        "psrldq {tmp}, 8",
        "psrlq {tmp}, 62",
        "pxor {ov}, {tmp}",
        "movdqa {tmp}, {hi}",
        "psrldq {tmp}, 8",
        "psrlq {tmp}, 63",
        "pxor {ov}, {tmp}",
        // r1 = hi << 1, r2 = hi << 2, r7 = hi << 7 (true 128-bit
        // shifts: per-lane psllq, plus cross-lane term
        // ((hi >> (64-k)) << 64) whose high lane is
        // (hi_lo >> (64-k)) | (hi_hi << k); {o1} is scratch here,
        // overwritten with its real value below.
        "movdqa {r1}, {hi}",
        "psllq {r1}, 1",
        "movdqa {tmp}, {hi}",
        "psrlq {tmp}, 63",
        "movdqa {o1}, {hi}",
        "psrldq {o1}, 8",
        "psllq {o1}, 1",
        "por {tmp}, {o1}",
        "pslldq {tmp}, 8",
        "por {r1}, {tmp}",
        "movdqa {r2}, {hi}",
        "psllq {r2}, 2",
        "movdqa {tmp}, {hi}",
        "psrlq {tmp}, 62",
        "movdqa {o1}, {hi}",
        "psrldq {o1}, 8",
        "psllq {o1}, 2",
        "por {tmp}, {o1}",
        "pslldq {tmp}, 8",
        "por {r2}, {tmp}",
        "movdqa {r7}, {hi}",
        "psllq {r7}, 7",
        "movdqa {tmp}, {hi}",
        "psrlq {tmp}, 57",
        "movdqa {o1}, {hi}",
        "psrldq {o1}, 8",
        "psllq {o1}, 7",
        "por {tmp}, {o1}",
        "pslldq {tmp}, 8",
        "por {r7}, {tmp}",
        // o1/o2/o7 = Ov << 1 / << 2 / << 7 (Ov is tiny; plain psllq)
        "movdqa {o1}, {ov}",
        "psllq {o1}, 1",
        "movdqa {o2}, {ov}",
        "psllq {o2}, 2",
        "movdqa {o7}, {ov}",
        "psllq {o7}, 7",
        // result = lo ^ hi ^ r1 ^ r2 ^ r7 ^ Ov ^ o1 ^ o2 ^ o7
        "pxor {lo}, {hi}",
        "pxor {lo}, {r1}",
        "pxor {lo}, {r2}",
        "pxor {lo}, {r7}",
        "pxor {lo}, {ov}",
        "pxor {lo}, {o1}",
        "pxor {lo}, {o2}",
        "pxor {lo}, {o7}",
        x = in(xmm_reg) xr,
        y = in(xmm_reg) yr,
        lo = inout(xmm_reg) lo,
        hi = inout(xmm_reg) hi,
        mid = inout(xmm_reg) mid,
        tmp = inout(xmm_reg) tmp,
        ov = inout(xmm_reg) ov,
        r1 = inout(xmm_reg) r1,
        r2 = inout(xmm_reg) r2,
        r7 = inout(xmm_reg) r7,
        o1 = inout(xmm_reg) o1,
        o2 = inout(xmm_reg) o2,
        o7 = inout(xmm_reg) o7,
    );

    bitrev_bytes128(lo)
}

/// GHASH update over a byte string: state = (state ^ block) * H for
/// each 16-byte block, zero-padding the final partial block.
#[inline]
#[target_feature(enable = "pclmulqdq,sse2,ssse3")]
unsafe fn ghash_update(mut state: __m128i, data: *const u8, len: usize, h: __m128i) -> __m128i {
    let mut ptr = data;
    let mut remaining = len;
    while remaining >= 16 {
        let block = _mm_loadu_si128(ptr as *const __m128i);
        state = ghash_mul(_mm_xor_si128(state, block), h);
        ptr = ptr.add(16);
        remaining -= 16;
    }
    if remaining > 0 {
        let mut last = [0u8; 16];
        core::ptr::copy_nonoverlapping(ptr, last.as_mut_ptr(), remaining);
        let block = _mm_loadu_si128(last.as_ptr() as *const __m128i);
        state = ghash_mul(_mm_xor_si128(state, block), h);
    }
    state
}

// ===========================================================================
// AES-256-GCM (AES-NI + PCLMULQDQ)
// ===========================================================================

/// Initial counter block J0 = nonce || 0x00000001 (12-byte nonce).
#[inline]
unsafe fn gcm_j0(nonce: *const u8) -> __m128i {
    let mut j0 = [0u8; 16];
    core::ptr::copy_nonoverlapping(nonce, j0.as_mut_ptr(), 12);
    j0[15] = 1;
    _mm_loadu_si128(j0.as_ptr() as *const __m128i)
}

/// Increment the trailing 32-bit big-endian counter. The counter
/// word (block bytes 12..16) sits in lane 3 of the register, stored
/// little-endian; byteswap it to read the BE value, add one scalarly
/// (so carry propagates toward byte 12 correctly), and store back.
#[inline]
#[target_feature(enable = "sse4.1")]
unsafe fn gcm_inc32(counter: __m128i) -> __m128i {
    let hi = _mm_extract_epi32(counter, 3) as u32;
    let w = hi.swap_bytes().wrapping_add(1);
    _mm_insert_epi32(counter, w.swap_bytes() as i32, 3)
}

#[target_feature(enable = "aes,sse2,ssse3,sse4.1,pclmulqdq")]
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
    if ptlen > ctcap || key.is_null() || nonce.is_null() || tag.is_null() {
        return 0;
    }
    if ptlen > 0 && (pt.is_null() || ct.is_null()) {
        return 0;
    }

    let sched = aes256_expand_key(key);
    let h = aes256_encrypt_block(_mm_setzero_si128(), &sched);
    let j0 = gcm_j0(nonce);

    // CTR encryption: counter starts at inc32(J0).
    let mut counter = gcm_inc32(j0);
    let mut pt_ptr = pt;
    let mut ct_ptr = ct;
    let mut remaining = ptlen;
    while remaining > 0 {
        let keystream = aes256_encrypt_block(counter, &sched);
        counter = gcm_inc32(counter);
        if remaining >= 16 {
            let block = _mm_loadu_si128(pt_ptr as *const __m128i);
            _mm_storeu_si128(ct_ptr as *mut __m128i, _mm_xor_si128(block, keystream));
        } else {
            let mut buf = [0u8; 16];
            core::ptr::copy_nonoverlapping(pt_ptr, buf.as_mut_ptr(), remaining);
            let block = _mm_loadu_si128(buf.as_ptr() as *const __m128i);
            let encrypted = _mm_xor_si128(block, keystream);
            _mm_storeu_si128(buf.as_mut_ptr() as *mut __m128i, encrypted);
            core::ptr::copy_nonoverlapping(buf.as_ptr(), ct_ptr, remaining);
        }
        let n = 16.min(remaining);
        pt_ptr = pt_ptr.add(n);
        ct_ptr = ct_ptr.add(n);
        remaining -= n;
    }

    // GHASH over AAD || C || lengths; tag = E(K, J0) ^ GHASH.
    let mut state = _mm_setzero_si128();
    if adlen > 0 {
        state = ghash_update(state, ad, adlen, h);
    }
    if ptlen > 0 {
        state = ghash_update(state, ct, ptlen, h);
    }
    let mut len_block = [0u8; 16];
    len_block[..8].copy_from_slice(&((adlen as u64) * 8).to_be_bytes());
    len_block[8..].copy_from_slice(&((ptlen as u64) * 8).to_be_bytes());
    let len_vec = _mm_loadu_si128(len_block.as_ptr() as *const __m128i);
    state = ghash_mul(_mm_xor_si128(state, len_vec), h);

    let tag_mask = aes256_encrypt_block(j0, &sched);
    _mm_storeu_si128(tag as *mut __m128i, _mm_xor_si128(state, tag_mask));
    *written = ptlen;
    1
}

#[target_feature(enable = "aes,sse2,ssse3,sse4.1,pclmulqdq")]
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
    if ctlen > ptcap || key.is_null() || nonce.is_null() || tag.is_null() {
        return 0;
    }
    if ctlen > 0 && (ct.is_null() || pt.is_null()) {
        return 0;
    }

    let sched = aes256_expand_key(key);
    let h = aes256_encrypt_block(_mm_setzero_si128(), &sched);
    let j0 = gcm_j0(nonce);

    // Verify first: GHASH over AAD || C || lengths vs supplied tag.
    let mut state = _mm_setzero_si128();
    if adlen > 0 {
        state = ghash_update(state, ad, adlen, h);
    }
    if ctlen > 0 {
        state = ghash_update(state, ct, ctlen, h);
    }
    let mut len_block = [0u8; 16];
    len_block[..8].copy_from_slice(&((adlen as u64) * 8).to_be_bytes());
    len_block[8..].copy_from_slice(&((ctlen as u64) * 8).to_be_bytes());
    let len_vec = _mm_loadu_si128(len_block.as_ptr() as *const __m128i);
    state = ghash_mul(_mm_xor_si128(state, len_vec), h);

    let tag_mask = aes256_encrypt_block(j0, &sched);
    let expected = _mm_xor_si128(state, tag_mask);
    let actual = _mm_loadu_si128(tag as *const __m128i);
    // Constant-time compare (no early exit).
    let mut diff = [0u8; 16];
    _mm_storeu_si128(diff.as_mut_ptr() as *mut __m128i, _mm_xor_si128(expected, actual));
    let mut acc = 0u8;
    for b in diff.iter() {
        acc |= b;
    }
    if acc != 0 {
        return 0;
    }

    // Tag is valid: CTR-decrypt.
    let mut counter = gcm_inc32(j0);
    let mut ct_ptr = ct;
    let mut pt_ptr = pt;
    let mut remaining = ctlen;
    while remaining > 0 {
        let keystream = aes256_encrypt_block(counter, &sched);
        counter = gcm_inc32(counter);
        if remaining >= 16 {
            let block = _mm_loadu_si128(ct_ptr as *const __m128i);
            _mm_storeu_si128(pt_ptr as *mut __m128i, _mm_xor_si128(block, keystream));
        } else {
            let mut buf = [0u8; 16];
            core::ptr::copy_nonoverlapping(ct_ptr, buf.as_mut_ptr(), remaining);
            let block = _mm_loadu_si128(buf.as_ptr() as *const __m128i);
            let decrypted = _mm_xor_si128(block, keystream);
            _mm_storeu_si128(buf.as_mut_ptr() as *mut __m128i, decrypted);
            core::ptr::copy_nonoverlapping(buf.as_ptr(), pt_ptr, remaining);
        }
        let n = 16.min(remaining);
        ct_ptr = ct_ptr.add(n);
        pt_ptr = pt_ptr.add(n);
        remaining -= n;
    }
    *written = ctlen;
    1
}

// ===========================================================================
// CRC32C (crc32 instruction)
// ===========================================================================

#[target_feature(enable = "sse4.2")]
pub unsafe fn crc32c_sse42(data: *const u8, len: usize, init: u32) -> u32 {
    let mut crc = init as u64;
    let mut ptr = data;
    let mut remaining = len;

    if remaining >= 8 {
        asm!(
            "2:",
            "crc32 {crc}, qword ptr [{p}]",
            "add {p}, 8",
            "sub {n}, 8",
            "cmp {n}, 8",
            "jae 2b",
            crc = inout(reg) crc,
            p = inout(reg) ptr,
            n = inout(reg) remaining,
        );
    }

    // Tail via the same crc32 instruction (intrinsic forms).
    while remaining >= 4 {
        let word = core::ptr::read_unaligned(ptr as *const u32);
        crc = _mm_crc32_u32(crc as u32, word) as u64;
        ptr = ptr.add(4);
        remaining -= 4;
    }
    while remaining > 0 {
        crc = _mm_crc32_u8(crc as u32, *ptr) as u64;
        ptr = ptr.add(1);
        remaining -= 1;
    }
    crc as u32
}

#[cfg(test)]
mod tests {
    use super::*;

    fn unhex(s: &str) -> Vec<u8> {
        (0..s.len() / 2)
            .map(|i| u8::from_str_radix(&s[2 * i..2 * i + 2], 16).unwrap())
            .collect()
    }

    fn hex(bytes: &[u8]) -> String {
        bytes.iter().map(|b| format!("{b:02x}")).collect()
    }

    #[test]
    fn aes256_block_fips197_asm() {
        if !std::is_x86_feature_detected!("aes") {
            return;
        }
        unsafe {
            let key: [u8; 32] = unhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f")
                .try_into()
                .unwrap();
            let pt: [u8; 16] = unhex("00112233445566778899aabbccddeeff").try_into().unwrap();
            let sched = aes256_expand_key(key.as_ptr());
            let block = _mm_loadu_si128(pt.as_ptr() as *const __m128i);
            let out = aes256_encrypt_block(block, &sched);
            let mut bytes = [0u8; 16];
            _mm_storeu_si128(bytes.as_mut_ptr() as *mut __m128i, out);
            assert_eq!(hex(&bytes), "8ea2b7ca516745bfeafc49904b496089");
        }
    }

    #[test]
    fn bitrev_bytes128_matches_scalar() {
        if !std::is_x86_feature_detected!("ssse3") {
            return;
        }
        unsafe {
            let cases: [[u8; 16]; 4] = [
                *b"\x00\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0a\x0b\x0c\x0d\x0e\x0f",
                [0x66u8; 16],
                *b"\xf1\xe2\xd3\xc4\xb5\xa6\x97\x88\x79\x8a\x9b\xac\xbd\xce\xdf\xe0",
                *b"\x80\x01\x80\x01\x80\x01\x80\x01\x80\x01\x80\x01\x80\x01\x80\x01",
            ];
            for c in cases {
                let v = _mm_loadu_si128(c.as_ptr() as *const __m128i);
                let out = bitrev_bytes128(v);
                let mut bytes = [0u8; 16];
                _mm_storeu_si128(bytes.as_mut_ptr() as *mut __m128i, out);
                let expect: [u8; 16] = c.map(|b| b.reverse_bits());
                assert_eq!(bytes, expect, "bitrev_bytes128 mismatch");
            }
        }
    }

    #[test]
    fn ghash_mul_matches_portable() {
        if !std::is_x86_feature_detected!("pclmulqdq") || !std::is_x86_feature_detected!("ssse3") {
            return;
        }
        // Scalar bit-reflected GHASH multiply (SP 800-38D), the
        // reference the asm kernel must match byte-for-byte.
        fn reference_mul(xb: &[u8; 16], yb: &[u8; 16]) -> [u8; 16] {
            let x = u128::from_be_bytes(*xb);
            let mut v = u128::from_be_bytes(*yb);
            let mut z: u128 = 0;
            for i in 0..128 {
                if (x >> (127 - i)) & 1 == 1 {
                    z ^= v;
                }
                if v & 1 == 0 {
                    v >>= 1;
                } else {
                    v = (v >> 1) ^ 0xe100_0000_0000_0000_0000_0000_0000_0000u128;
                }
            }
            z.to_be_bytes()
        }
        unsafe {
            let pairs: [([u8; 16], [u8; 16]); 5] = [
                ([0x66u8; 16], [0x77u8; 16]),
                (*b"\x00\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0a\x0b\x0c\x0d\x0e\x0f", [0xffu8; 16]),
                ([0u8; 16], [0x42u8; 16]),
                ([0xffu8; 16], [0xffu8; 16]),
                (*b"\xf1\xe2\xd3\xc4\xb5\xa6\x97\x88\x79\x8a\x9b\xac\xbd\xce\xdf\xe0", *b"\x0f\x1e\x2d\x3c\x4d\x5e\x6f\x70\x81\x92\xa3\xb4\xc5\xd6\xe7\xf8"),
            ];
            for (xb, yb) in pairs {
                let x = _mm_loadu_si128(xb.as_ptr() as *const __m128i);
                let y = _mm_loadu_si128(yb.as_ptr() as *const __m128i);
                let product = ghash_mul(x, y);
                let mut out = [0u8; 16];
                _mm_storeu_si128(out.as_mut_ptr() as *mut __m128i, product);
                assert_eq!(out, reference_mul(&xb, &yb), "ghash_mul mismatch for x={:02x?} y={:02x?}", xb, yb);
            }
        }
    }

    #[test]
    fn aes256_gcm_zero_vector_asm() {
        if !std::is_x86_feature_detected!("aes")
            || !std::is_x86_feature_detected!("pclmulqdq")
        {
            return;
        }
        unsafe {
            let key = [0u8; 32];
            let nonce = [0u8; 12];
            let pt = [0u8; 16];
            let mut ct = [0u8; 16];
            let mut tag = [0u8; 16];
            let mut written = 0usize;
            assert_eq!(
                aes_gcm_encrypt(
                    key.as_ptr(), nonce.as_ptr(), std::ptr::null(), 0,
                    pt.as_ptr(), pt.len(), ct.as_mut_ptr(), ct.len(),
                    tag.as_mut_ptr(), &mut written
                ),
                1
            );
            assert_eq!(hex(&ct), "cea7403d4d606b6e074ec5d3baf39d18");
            assert_eq!(hex(&tag), "d0d1c8a799996bf0265b98b5d48ab919");

            let mut recovered = [0u8; 16];
            assert_eq!(
                aes_gcm_decrypt(
                    key.as_ptr(), nonce.as_ptr(), std::ptr::null(), 0,
                    ct.as_ptr(), ct.len(), tag.as_ptr(),
                    recovered.as_mut_ptr(), recovered.len(), &mut written
                ),
                1
            );
            assert_eq!(recovered, pt);

            let mut bad_tag = tag;
            bad_tag[15] ^= 1;
            assert_eq!(
                aes_gcm_decrypt(
                    key.as_ptr(), nonce.as_ptr(), std::ptr::null(), 0,
                    ct.as_ptr(), ct.len(), bad_tag.as_ptr(),
                    recovered.as_mut_ptr(), recovered.len(), &mut written
                ),
                0
            );
        }
    }

    #[test]
    fn crc32c_asm_matches_known_value() {
        if !std::is_x86_feature_detected!("sse4.2") {
            return;
        }
        unsafe {
            // Raw (non-finalized) form: init 0xFFFF_FFFF, inverted by caller.
            let raw = crc32c_sse42(b"123456789".as_ptr(), 9, 0xffff_ffff);
            assert_eq!(!raw, 0xe306_9283);
            assert_eq!(!crc32c_sse42(b"".as_ptr(), 0, 0xffff_ffff), 0);
        }
    }
}
