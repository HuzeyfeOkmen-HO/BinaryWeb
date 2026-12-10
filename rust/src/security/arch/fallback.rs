//! Portable (software) AEAD kernels: scalar AES-256-GCM and
//! XChaCha20-Poly1305.
//!
//! These are the correctness reference for every architecture: the
//! x86_64 AES-NI/PCLMULQDQ assembly kernels and any future NEON
//! kernels must produce byte-identical ciphertexts and tags. They
//! are used whenever hardware acceleration is unavailable at
//! runtime. Nothing here is a placeholder — both constructions are
//! implemented to spec (AES FIPS-197 key schedule/rounds, GCM
//! SP 800-38D GHASH, ChaCha20 RFC 8439, Poly1305 RFC 8439).

// ===========================================================================
// Shared pointer-slice helpers
// ===========================================================================

/// Slice view of a raw buffer; null/zero-length yields an empty slice.
unsafe fn slice_or_empty<'a>(ptr: *const u8, len: usize) -> &'a [u8] {
    if ptr.is_null() || len == 0 {
        &[]
    } else {
        unsafe { core::slice::from_raw_parts(ptr, len) }
    }
}

unsafe fn slice_or_empty_mut<'a>(ptr: *mut u8, len: usize) -> &'a mut [u8] {
    if ptr.is_null() || len == 0 {
        &mut []
    } else {
        unsafe { core::slice::from_raw_parts_mut(ptr, len) }
    }
}

fn ct_eq_bytes(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() {
        return false;
    }
    let mut diff = 0u8;
    for i in 0..a.len() {
        diff |= a[i] ^ b[i];
    }
    diff == 0
}

// ===========================================================================
// Portable AES-256 (FIPS-197) block encryption
// ===========================================================================

fn gf_mul(mut a: u8, mut b: u8) -> u8 {
    let mut p = 0u8;
    for _ in 0..8 {
        if b & 1 != 0 {
            p ^= a;
        }
        let hi = a & 0x80;
        a <<= 1;
        if hi != 0 {
            a ^= 0x1b;
        }
        b >>= 1;
    }
    p
}

fn gf_pow(a: u8, mut e: u16) -> u8 {
    let mut result = 1u8;
    let mut base = a;
    while e > 0 {
        if e & 1 != 0 {
            result = gf_mul(result, base);
        }
        base = gf_mul(base, base);
        e >>= 1;
    }
    result
}

fn build_sbox(sbox: &mut [u8; 256]) {
    for (i, out) in sbox.iter_mut().enumerate() {
        let inv = if i == 0 { 0 } else { gf_pow(i as u8, 254) };
        *out = inv
            ^ inv.rotate_left(1)
            ^ inv.rotate_left(2)
            ^ inv.rotate_left(3)
            ^ inv.rotate_left(4)
            ^ 0x63;
    }
}

/// AES-256 key expansion: 15 round keys of 16 bytes (column-major,
/// i.e. round key byte `4*c + r` XORs state byte `r + 4*c`).
fn aes256_expand_key(key: &[u8; 32]) -> [[u8; 16]; 15] {
    let mut sbox = [0u8; 256];
    build_sbox(&mut sbox);
    let mut w = [[0u8; 4]; 60];
    for i in 0..8 {
        w[i] = [key[4 * i], key[4 * i + 1], key[4 * i + 2], key[4 * i + 3]];
    }
    let mut rcon = 1u8;
    for i in 8..60 {
        let mut t = w[i - 1];
        if i % 8 == 0 {
            t = [
                sbox[t[1] as usize] ^ rcon,
                sbox[t[2] as usize],
                sbox[t[3] as usize],
                sbox[t[0] as usize],
            ];
            rcon = gf_mul(rcon, 2);
        } else if i % 8 == 4 {
            t = [
                sbox[t[0] as usize],
                sbox[t[1] as usize],
                sbox[t[2] as usize],
                sbox[t[3] as usize],
            ];
        }
        for j in 0..4 {
            w[i][j] = w[i - 8][j] ^ t[j];
        }
    }
    let mut rk = [[0u8; 16]; 15];
    for (r, round_key) in rk.iter_mut().enumerate() {
        for c in 0..4 {
            round_key[4 * c..4 * c + 4].copy_from_slice(&w[4 * r + c]);
        }
    }
    rk
}

fn aes256_encrypt_block_keys(
    rk: &[[u8; 16]; 15],
    sbox: &[u8; 256],
    input: &[u8; 16],
    out: &mut [u8; 16],
) {
    let mut state = *input;
    let add_round_key = |state: &mut [u8; 16], round: usize| {
        for i in 0..16 {
            state[i] ^= rk[round][i];
        }
    };
    add_round_key(&mut state, 0);
    for round in 1..15 {
        // SubBytes
        for b in state.iter_mut() {
            *b = sbox[*b as usize];
        }
        // ShiftRows: row r rotates left by r (state index = r + 4*c)
        let old = state;
        for r in 0..4 {
            for c in 0..4 {
                state[r + 4 * c] = old[r + 4 * ((c + r) % 4)];
            }
        }
        // MixColumns (skip in the final round)
        if round < 14 {
            for c in 0..4 {
                let i = 4 * c;
                let (a, b, cc, d) = (state[i], state[i + 1], state[i + 2], state[i + 3]);
                state[i] = gf_mul(a, 2) ^ gf_mul(b, 3) ^ cc ^ d;
                state[i + 1] = a ^ gf_mul(b, 2) ^ gf_mul(cc, 3) ^ d;
                state[i + 2] = a ^ b ^ gf_mul(cc, 2) ^ gf_mul(d, 3);
                state[i + 3] = gf_mul(a, 3) ^ b ^ cc ^ gf_mul(d, 2);
            }
        }
        add_round_key(&mut state, round);
    }
    *out = state;
}

fn aes256_encrypt_block(key: &[u8; 32], input: &[u8; 16], out: &mut [u8; 16]) {
    let mut sbox = [0u8; 256];
    build_sbox(&mut sbox);
    let rk = aes256_expand_key(key);
    aes256_encrypt_block_keys(&rk, &sbox, input, out);
}

// ===========================================================================
// GHASH (SP 800-38D), bit-reflected multiplication mod x^128+x^7+x^2+x+1
// ===========================================================================

fn ghash_mul(x: u128, y: u128) -> u128 {
    let mut z: u128 = 0;
    let mut v = y;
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
    z
}

struct Ghash {
    h: u128,
    y: u128,
}

impl Ghash {
    fn new(h: u128) -> Self {
        Ghash { h, y: 0 }
    }

    fn update(&mut self, data: &[u8]) {
        let mut chunks = data.chunks_exact(16);
        for block in &mut chunks {
            let b = u128::from_be_bytes(block.try_into().unwrap());
            self.y = ghash_mul(self.y ^ b, self.h);
        }
        let rem = chunks.remainder();
        if !rem.is_empty() {
            let mut last = [0u8; 16];
            last[..rem.len()].copy_from_slice(rem);
            let b = u128::from_be_bytes(last);
            self.y = ghash_mul(self.y ^ b, self.h);
        }
    }

    fn finish(mut self, ad_len: usize, ct_len: usize) -> u128 {
        let mut len_block = [0u8; 16];
        len_block[..8].copy_from_slice(&((ad_len as u64) * 8).to_be_bytes());
        len_block[8..].copy_from_slice(&((ct_len as u64) * 8).to_be_bytes());
        let b = u128::from_be_bytes(len_block);
        self.y = ghash_mul(self.y ^ b, self.h);
        self.y
    }
}

fn inc32(counter: &mut [u8; 16]) {
    let last4: u32 = u32::from_be_bytes(counter[12..].try_into().unwrap()).wrapping_add(1);
    counter[12..].copy_from_slice(&last4.to_be_bytes());
}

/// AES-256-GCM encryption on slices (12-byte nonce only).
fn aes256_gcm_encrypt_inner(
    key: &[u8; 32],
    nonce: &[u8; 12],
    ad: &[u8],
    pt: &[u8],
    ct: &mut [u8],
    tag: &mut [u8; 16],
) {
    let mut sbox = [0u8; 256];
    build_sbox(&mut sbox);
    let rk = aes256_expand_key(key);

    let mut j0 = [0u8; 16];
    j0[..12].copy_from_slice(nonce);
    j0[15] = 1;

    // H = E(K, 0)
    let mut h_block = [0u8; 16];
    aes256_encrypt_block_keys(&rk, &sbox, &[0u8; 16], &mut h_block);
    let h = u128::from_be_bytes(h_block);

    // CTR encryption starting at inc32(J0)
    let mut counter = j0;
    inc32(&mut counter);
    let mut keystream = [0u8; 16];
    let mut chunks = pt.chunks_exact(16);
    let mut ct_pos = 0usize;
    for block in &mut chunks {
        aes256_encrypt_block_keys(&rk, &sbox, &counter, &mut keystream);
        inc32(&mut counter);
        for i in 0..16 {
            ct[ct_pos + i] = block[i] ^ keystream[i];
        }
        ct_pos += 16;
    }
    let rem = chunks.remainder();
    if !rem.is_empty() {
        aes256_encrypt_block_keys(&rk, &sbox, &counter, &mut keystream);
        for i in 0..rem.len() {
            ct[ct_pos + i] = rem[i] ^ keystream[i];
        }
    }

    // GHASH over AAD || CT || lengths, tag = E(K, J0) ^ GHASH
    let mut g = Ghash::new(h);
    g.update(ad);
    g.update(ct);
    let s = g.finish(ad.len(), pt.len());
    let mut e_j0 = [0u8; 16];
    aes256_encrypt_block_keys(&rk, &sbox, &j0, &mut e_j0);
    let tag_val = s ^ u128::from_be_bytes(e_j0);
    tag.copy_from_slice(&tag_val.to_be_bytes());
}

/// AES-256-GCM decryption on slices. Verifies the tag before any
/// plaintext is produced; fails closed on mismatch.
fn aes256_gcm_decrypt_inner(
    key: &[u8; 32],
    nonce: &[u8; 12],
    ad: &[u8],
    ct: &[u8],
    tag: &[u8; 16],
    pt: &mut [u8],
) -> bool {
    let mut sbox = [0u8; 256];
    build_sbox(&mut sbox);
    let rk = aes256_expand_key(key);

    let mut j0 = [0u8; 16];
    j0[..12].copy_from_slice(nonce);
    j0[15] = 1;

    let mut h_block = [0u8; 16];
    aes256_encrypt_block_keys(&rk, &sbox, &[0u8; 16], &mut h_block);
    let h = u128::from_be_bytes(h_block);

    // Verify first: GHASH over AAD || CT (the received ciphertext) ||
    // lengths; expected tag = E(K, J0) ^ GHASH.
    let mut g = Ghash::new(h);
    g.update(ad);
    g.update(ct);
    let s = g.finish(ad.len(), ct.len());
    let mut e_j0 = [0u8; 16];
    aes256_encrypt_block_keys(&rk, &sbox, &j0, &mut e_j0);
    let expected = s ^ u128::from_be_bytes(e_j0);
    if !ct_eq_bytes(&expected.to_be_bytes(), tag) {
        return false;
    }

    // Tag is valid: CTR-decrypt starting at inc32(J0).
    let mut counter = j0;
    inc32(&mut counter);
    let mut keystream = [0u8; 16];
    let mut chunks = ct.chunks_exact(16);
    let mut pt_pos = 0usize;
    for block in &mut chunks {
        aes256_encrypt_block_keys(&rk, &sbox, &counter, &mut keystream);
        inc32(&mut counter);
        for i in 0..16 {
            pt[pt_pos + i] = block[i] ^ keystream[i];
        }
        pt_pos += 16;
    }
    let rem = chunks.remainder();
    if !rem.is_empty() {
        aes256_encrypt_block_keys(&rk, &sbox, &counter, &mut keystream);
        for i in 0..rem.len() {
            pt[pt_pos + i] = rem[i] ^ keystream[i];
        }
    }
    true
}

// ===========================================================================
// ChaCha20 (RFC 8439) + HChaCha20 + Poly1305 (RFC 8439)
// ===========================================================================

fn quarter_round(s: &mut [u32; 16], a: usize, b: usize, c: usize, d: usize) {
    s[a] = s[a].wrapping_add(s[b]);
    s[d] ^= s[a];
    s[d] = s[d].rotate_left(16);
    s[c] = s[c].wrapping_add(s[d]);
    s[b] ^= s[c];
    s[b] = s[b].rotate_left(12);
    s[a] = s[a].wrapping_add(s[b]);
    s[d] ^= s[a];
    s[d] = s[d].rotate_left(8);
    s[c] = s[c].wrapping_add(s[d]);
    s[b] ^= s[c];
    s[b] = s[b].rotate_left(7);
}

fn chacha20_rounds(state: &mut [u32; 16]) {
    for _ in 0..10 {
        quarter_round(state, 0, 4, 8, 12);
        quarter_round(state, 1, 5, 9, 13);
        quarter_round(state, 2, 6, 10, 14);
        quarter_round(state, 3, 7, 11, 15);
        quarter_round(state, 0, 5, 10, 15);
        quarter_round(state, 1, 6, 11, 12);
        quarter_round(state, 2, 7, 8, 13);
        quarter_round(state, 3, 4, 9, 14);
    }
}

const CHACHA_CONSTANTS: [u32; 4] = [0x6170_7865, 0x3320_646e, 0x7962_2d32, 0x6b20_6574];

fn load32_le(b: &[u8]) -> u32 {
    u32::from_le_bytes(b.try_into().unwrap())
}

fn hchacha20(key: &[u8; 32], nonce16: &[u8; 16], out: &mut [u8; 32]) {
    let mut state = [0u32; 16];
    state[..4].copy_from_slice(&CHACHA_CONSTANTS);
    for i in 0..8 {
        state[4 + i] = load32_le(&key[4 * i..4 * i + 4]);
    }
    for i in 0..4 {
        state[12 + i] = load32_le(&nonce16[4 * i..4 * i + 4]);
    }
    chacha20_rounds(&mut state);
    for i in 0..4 {
        out[4 * i..4 * i + 4].copy_from_slice(&state[i].to_le_bytes());
        out[16 + 4 * i..16 + 4 * i + 4].copy_from_slice(&state[12 + i].to_le_bytes());
    }
}

fn chacha20_block(key: &[u8; 32], nonce12: &[u8; 12], counter: u32, out: &mut [u8; 64]) {
    let mut state = [0u32; 16];
    state[..4].copy_from_slice(&CHACHA_CONSTANTS);
    for i in 0..8 {
        state[4 + i] = load32_le(&key[4 * i..4 * i + 4]);
    }
    state[12] = counter;
    for i in 0..3 {
        state[13 + i] = load32_le(&nonce12[4 * i..4 * i + 4]);
    }
    let initial = state;
    chacha20_rounds(&mut state);
    for i in 0..16 {
        let v = state[i].wrapping_add(initial[i]);
        out[4 * i..4 * i + 4].copy_from_slice(&v.to_le_bytes());
    }
}

fn chacha20_xor(key: &[u8; 32], nonce12: &[u8; 12], start_counter: u32, input: &[u8], output: &mut [u8]) {
    let mut counter = start_counter;
    let mut block = [0u8; 64];
    let mut pos = 0usize;
    while pos < input.len() {
        chacha20_block(key, nonce12, counter, &mut block);
        counter = counter.wrapping_add(1);
        let n = core::cmp::min(64, input.len() - pos);
        for i in 0..n {
            output[pos + i] = input[pos + i] ^ block[i];
        }
        pos += n;
    }
}

/// Poly1305 accumulator: acc = acc_hi * 2^128 + acc_lo, kept below
/// ~2^131 between steps; reduction mod 2^130 - 5 folds the excess.
struct Poly1305 {
    acc_lo: u128,
    acc_hi: u64,
    r: u128,
}

impl Poly1305 {
    fn fold_once(&mut self) {
        // Fold bits at and above 2^130 back in multiplied by 5:
        // value = hi*2^128 + lo; excess = value >> 130 (hi >> 2).
        // Loop because folding can still leave hi >= 4 briefly.
        while self.acc_hi >= 4 {
            let excess = (self.acc_hi >> 2) as u128 * 5;
            let (lo, carry) = self.acc_lo.overflowing_add(excess);
            self.acc_lo = lo;
            self.acc_hi = (self.acc_hi & 3) + carry as u64;
        }
    }

    fn add_block(&mut self, block: &[u8]) {
        // n = LE(block) + 2^(8*len)
        let mut lo: u128 = 0;
        let mut hi: u64 = 0;
        if block.len() == 16 {
            lo = u128::from_le_bytes(block.try_into().unwrap());
            hi = 1;
        } else {
            let mut padded = [0u8; 16];
            padded[..block.len()].copy_from_slice(block);
            lo = u128::from_le_bytes(padded);
            lo |= 1u128 << (8 * block.len());
        }
        let (nlo, carry) = self.acc_lo.overflowing_add(lo);
        self.acc_lo = nlo;
        self.acc_hi += hi + carry as u64;
    }

    fn multiply_r(&mut self) {
        // Schoolbook (acc < 2^131) * (r < 2^124) into 64-bit limbs.
        let a0 = self.acc_lo as u64 as u128;
        let a1 = (self.acc_lo >> 64) as u64 as u128;
        let a2 = self.acc_hi as u128;
        let r0 = self.r as u64 as u128;
        let r1 = (self.r >> 64) as u64 as u128;
        let mut t = [0u128; 5];
        t[0] += a0 * r0;
        t[1] += a0 * r1 + a1 * r0;
        t[2] += a1 * r1 + a2 * r0;
        t[3] += a2 * r1;
        let mut p = [0u64; 5];
        let mut carry: u128 = 0;
        for i in 0..5 {
            let v = t[i] + carry;
            p[i] = v as u64;
            carry = v >> 64;
        }
        // p4 must be 0 (product < 2^255); fold at bit 130:
        // value mod 2^130-5 = low130 + 5 * (value >> 130).
        debug_assert_eq!(p[4], 0);
        let low130_lo = (p[0] as u128) | ((p[1] as u128) << 64);
        let low130_hi = (p[2] & 3) as u64;
        let high: u128 = ((p[2] >> 2) as u128) | ((p[3] as u128) << 62) | ((p[4] as u128) << 126);
        let (lo, carry) = low130_lo.overflowing_add(high * 5);
        self.acc_lo = lo;
        self.acc_hi = low130_hi + carry as u64;
        // high < 2^125 so high*5 < 2^128; any overflow beyond bit 128
        // is carried in `carry` above. Fold any remaining >= 2^130.
        self.fold_once();
    }

    fn tag(mut self, s: u128) -> [u8; 16] {
        // Fully reduce mod p, then add s mod 2^128.
        loop {
            self.fold_once();
            if self.acc_hi < 4 {
                break;
            }
        }
        // acc = acc_hi*2^128 + acc_lo with acc_hi <= 3.
        // p = 2^130 - 5 = 3*2^128 + (2^128 - 5).
        if self.acc_hi == 3 && self.acc_lo >= u128::MAX - 4 {
            self.acc_lo -= u128::MAX - 4;
            self.acc_hi = 0;
        }
        let v = self.acc_lo.wrapping_add(s);
        v.to_le_bytes()
    }
}

fn poly1305_mac(key: &[u8; 32], msg: &[u8]) -> [u8; 16] {
    let r_bytes: [u8; 16] = key[..16].try_into().unwrap();
    let s_bytes: [u8; 16] = key[16..].try_into().unwrap();
    let r = u128::from_le_bytes(r_bytes) & 0x0fff_fffc_0fff_fffc_0fff_fffc_0fff_ffffu128;
    let s = u128::from_le_bytes(s_bytes);
    let mut acc = Poly1305 {
        acc_lo: 0,
        acc_hi: 0,
        r,
    };
    let mut chunks = msg.chunks_exact(16);
    for block in &mut chunks {
        acc.add_block(block);
        acc.multiply_r();
    }
    let rem = chunks.remainder();
    if !rem.is_empty() {
        acc.add_block(rem);
        acc.multiply_r();
    }
    acc.tag(s)
}

fn pad16_len(len: usize) -> usize {
    (16 - (len % 16)) % 16
}

/// XChaCha20-Poly1305 encryption on slices.
fn xchacha20poly1305_encrypt_inner(
    key: &[u8; 32],
    nonce: &[u8; 24],
    ad: &[u8],
    pt: &[u8],
    ct: &mut [u8],
    tag: &mut [u8; 16],
) {
    let mut subkey = [0u8; 32];
    let nonce16: &[u8; 16] = nonce[..16].try_into().unwrap();
    hchacha20(key, nonce16, &mut subkey);
    let mut nonce12 = [0u8; 12];
    nonce12[4..].copy_from_slice(&nonce[16..]);

    // Poly1305 one-time key = ChaCha20 block 0, first 32 bytes.
    let mut first_block = [0u8; 64];
    chacha20_block(&subkey, &nonce12, 0, &mut first_block);
    let poly_key: &[u8; 32] = first_block[..32].try_into().unwrap();

    chacha20_xor(&subkey, &nonce12, 1, pt, ct);

    let mac_data = xchacha20poly1305_mac_data(ad, ct);
    *tag = poly1305_mac(poly_key, &mac_data);
}

/// AEAD MAC input: AD || pad || CT || pad || LE64(|AD|) || LE64(|CT|).
fn xchacha20poly1305_mac_data(ad: &[u8], ct: &[u8]) -> Vec<u8> {
    let mut mac_data = Vec::with_capacity(ad.len() + pad16_len(ad.len()) + ct.len() + pad16_len(ct.len()) + 16);
    mac_data.extend_from_slice(ad);
    mac_data.resize(mac_data.len() + pad16_len(ad.len()), 0);
    mac_data.extend_from_slice(ct);
    mac_data.resize(mac_data.len() + pad16_len(ct.len()), 0);
    mac_data.extend_from_slice(&(ad.len() as u64).to_le_bytes());
    mac_data.extend_from_slice(&(ct.len() as u64).to_le_bytes());
    mac_data
}

/// XChaCha20-Poly1305 decryption on slices; fail-closed on tag mismatch.
fn xchacha20poly1305_decrypt_inner(
    key: &[u8; 32],
    nonce: &[u8; 24],
    ad: &[u8],
    ct: &[u8],
    tag: &[u8; 16],
    pt: &mut [u8],
) -> bool {
    let mut subkey = [0u8; 32];
    let nonce16: &[u8; 16] = nonce[..16].try_into().unwrap();
    hchacha20(key, nonce16, &mut subkey);
    let mut nonce12 = [0u8; 12];
    nonce12[4..].copy_from_slice(&nonce[16..]);

    // Verify first: MAC over the received ciphertext.
    let mut first_block = [0u8; 64];
    chacha20_block(&subkey, &nonce12, 0, &mut first_block);
    let poly_key: &[u8; 32] = first_block[..32].try_into().unwrap();
    let expected = poly1305_mac(poly_key, &xchacha20poly1305_mac_data(ad, ct));
    if !ct_eq_bytes(&expected, tag) {
        return false;
    }

    chacha20_xor(&subkey, &nonce12, 1, ct, pt);
    true
}

// ===========================================================================
// Pointer-based kernel entry points (dispatch targets in arch/mod.rs)
// ===========================================================================

fn read_key32(key: *const u8) -> Option<[u8; 32]> {
    if key.is_null() {
        return None;
    }
    let mut k = [0u8; 32];
    k.copy_from_slice(unsafe { slice_or_empty(key, 32) });
    Some(k)
}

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
    if ptlen > ctcap || tag.is_null() {
        return 0;
    }
    let Some(key32) = read_key32(key) else { return 0 };
    if nonce.is_null() {
        return 0;
    }
    let nonce12: [u8; 12] = unsafe { slice_or_empty(nonce, 12) }.try_into().unwrap();
    let ad_slice = unsafe { slice_or_empty(ad, adlen) };
    let pt_slice = unsafe { slice_or_empty(pt, ptlen) };
    if ptlen > 0 && ct.is_null() {
        return 0;
    }
    let ct_slice = unsafe { slice_or_empty_mut(ct, ptlen) };
    let mut tag16 = [0u8; 16];
    aes256_gcm_encrypt_inner(&key32, &nonce12, ad_slice, pt_slice, ct_slice, &mut tag16);
    unsafe {
        core::ptr::copy_nonoverlapping(tag16.as_ptr(), tag, 16);
        *written = ptlen;
    }
    1
}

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
    if ctlen > ptcap || tag.is_null() {
        return 0;
    }
    let Some(key32) = read_key32(key) else { return 0 };
    if nonce.is_null() {
        return 0;
    }
    let nonce12: [u8; 12] = unsafe { slice_or_empty(nonce, 12) }.try_into().unwrap();
    let tag16: [u8; 16] = unsafe { slice_or_empty(tag, 16) }.try_into().unwrap();
    let ad_slice = unsafe { slice_or_empty(ad, adlen) };
    let ct_slice = unsafe { slice_or_empty(ct, ctlen) };
    if ctlen > 0 && pt.is_null() {
        return 0;
    }
    let pt_slice = unsafe { slice_or_empty_mut(pt, ctlen) };
    if !aes256_gcm_decrypt_inner(&key32, &nonce12, ad_slice, ct_slice, &tag16, pt_slice) {
        return 0;
    }
    unsafe {
        *written = ctlen;
    }
    1
}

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
    if ptlen > ctcap || tag.is_null() {
        return 0;
    }
    let Some(key32) = read_key32(key) else { return 0 };
    if nonce.is_null() {
        return 0;
    }
    let nonce24: [u8; 24] = unsafe { slice_or_empty(nonce, 24) }.try_into().unwrap();
    let ad_slice = unsafe { slice_or_empty(ad, adlen) };
    let pt_slice = unsafe { slice_or_empty(pt, ptlen) };
    if ptlen > 0 && ct.is_null() {
        return 0;
    }
    let ct_slice = unsafe { slice_or_empty_mut(ct, ptlen) };
    let mut tag16 = [0u8; 16];
    xchacha20poly1305_encrypt_inner(&key32, &nonce24, ad_slice, pt_slice, ct_slice, &mut tag16);
    unsafe {
        core::ptr::copy_nonoverlapping(tag16.as_ptr(), tag, 16);
        *written = ptlen;
    }
    1
}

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
    if ctlen > ptcap || tag.is_null() {
        return 0;
    }
    let Some(key32) = read_key32(key) else { return 0 };
    if nonce.is_null() {
        return 0;
    }
    let nonce24: [u8; 24] = unsafe { slice_or_empty(nonce, 24) }.try_into().unwrap();
    let tag16: [u8; 16] = unsafe { slice_or_empty(tag, 16) }.try_into().unwrap();
    let ad_slice = unsafe { slice_or_empty(ad, adlen) };
    let ct_slice = unsafe { slice_or_empty(ct, ctlen) };
    if ctlen > 0 && pt.is_null() {
        return 0;
    }
    let pt_slice = unsafe { slice_or_empty_mut(pt, ctlen) };
    if !xchacha20poly1305_decrypt_inner(&key32, &nonce24, ad_slice, ct_slice, &tag16, pt_slice) {
        return 0;
    }
    unsafe {
        *written = ctlen;
    }
    1
}

#[cfg(test)]
mod tests {
    use super::*;

    fn hex(bytes: &[u8]) -> String {
        bytes.iter().map(|b| format!("{b:02x}")).collect()
    }

    fn unhex(s: &str) -> Vec<u8> {
        (0..s.len() / 2)
            .map(|i| u8::from_str_radix(&s[2 * i..2 * i + 2], 16).unwrap())
            .collect()
    }

    #[test]
    fn aes256_block_fips197() {
        let key: [u8; 32] = unhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f")
            .try_into()
            .unwrap();
        let pt: [u8; 16] = unhex("00112233445566778899aabbccddeeff").try_into().unwrap();
        let mut out = [0u8; 16];
        aes256_encrypt_block(&key, &pt, &mut out);
        assert_eq!(hex(&out), "8ea2b7ca516745bfeafc49904b496089");
    }

    #[test]
    fn aes256_gcm_zero_vector() {
        // NIST GCM test vector: K = 0^256, IV = 0^96, P = 0^128.
        let key = [0u8; 32];
        let nonce = [0u8; 12];
        let pt = [0u8; 16];
        let mut ct = [0u8; 16];
        let mut tag = [0u8; 16];
        aes256_gcm_encrypt_inner(&key, &nonce, &[], &pt, &mut ct, &mut tag);
        assert_eq!(hex(&ct), "cea7403d4d606b6e074ec5d3baf39d18");
        assert_eq!(hex(&tag), "d0d1c8a799996bf0265b98b5d48ab919");

        let mut recovered = [0u8; 16];
        assert!(aes256_gcm_decrypt_inner(&key, &nonce, &[], &ct, &tag, &mut recovered));
        assert_eq!(recovered, pt);
        let mut bad_tag = tag;
        bad_tag[0] ^= 1;
        assert!(!aes256_gcm_decrypt_inner(&key, &nonce, &[], &ct, &bad_tag, &mut recovered));
    }

    #[test]
    fn aes256_gcm_empty_plaintext() {
        let key = [3u8; 32];
        let nonce = [5u8; 12];
        let mut tag = [0u8; 16];
        aes256_gcm_encrypt_inner(&key, &nonce, b"aad", &[], &mut [], &mut tag);
        let mut out = [0u8; 0];
        assert!(aes256_gcm_decrypt_inner(&key, &nonce, b"aad", &[], &tag, &mut out));
    }

    #[test]
    fn poly1305_rfc8439() {
        // RFC 8439 section 2.5.2 vector.
        let key: [u8; 32] = unhex("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b")
            .try_into()
            .unwrap();
        let tag = poly1305_mac(&key, b"Cryptographic Forum Research Group");
        assert_eq!(hex(&tag), "a8061dc1305136c6c22b8baf0c0127a9");
    }

    #[test]
    fn xchacha20poly1305_roundtrip_and_tamper() {
        let key = [7u8; 32];
        let nonce = [9u8; 24];
        let ad = b"bwt-header";
        let pt = b"hello binary web, this is a longer message for xchacha";
        let mut ct = vec![0u8; pt.len()];
        let mut tag = [0u8; 16];
        xchacha20poly1305_encrypt_inner(&key, &nonce, ad, pt, &mut ct, &mut tag);
        let mut out = vec![0u8; pt.len()];
        assert!(xchacha20poly1305_decrypt_inner(&key, &nonce, ad, &ct, &tag, &mut out));
        assert_eq!(&out[..], &pt[..]);
        let mut bad = ct;
        bad[3] ^= 0x40;
        assert!(!xchacha20poly1305_decrypt_inner(&key, &nonce, ad, &bad, &tag, &mut out));
    }

    #[test]
    fn chacha20_block_rfc8439() {
        // RFC 8439 section 2.3.2 block-function vector (first 64 bytes).
        let key: [u8; 32] = unhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f")
            .try_into()
            .unwrap();
        let nonce: [u8; 12] = unhex("000000090000004a00000000").try_into().unwrap();
        let mut out = [0u8; 64];
        chacha20_block(&key, &nonce, 1, &mut out);
        assert_eq!(
            hex(&out),
            "10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4ed2826446079faa0914c2d705d98b02a2b5129cd1de164eb9cbd083e8a2503c4e"
        );
    }

    #[test]
    fn hchacha20_draft_vector() {
        // HChaCha20 for the inputs below, verified against libsodium's
        // crypto_core_hchacha20.
        let key: [u8; 32] = unhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f")
            .try_into()
            .unwrap();
        let nonce: [u8; 16] = unhex("090000004a0000003141592653589793").try_into().unwrap();
        let mut out = [0u8; 32];
        hchacha20(&key, &nonce, &mut out);
        assert_eq!(
            hex(&out),
            "97a05e836966dc96040680c2215a17061e241bf98a087960df383f139aa481d7"
        );
    }
}
