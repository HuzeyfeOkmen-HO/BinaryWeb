// BWA protector (Rust) — DDoS protection (token-bucket rate limiter) +
// end-to-end encryption helpers, backed by libsodium (XChaCha20-Poly1305).

use std::collections::HashMap;
use std::time::{Duration, Instant};

/// Token-bucket rate limiter per peer (DDoS protection).
pub struct RateLimiter {
    capacity: u32,
    refill_per_sec: u32,
    buckets: HashMap<String, (f64, Instant)>,
}

impl RateLimiter {
    pub fn new(capacity: u32, refill_per_sec: u32) -> Self {
        RateLimiter { capacity, refill_per_sec, buckets: HashMap::new() }
    }

    /// Returns true if the peer is allowed to send now.
    pub fn allow(&mut self, peer: &str) -> bool {
        let now = Instant::now();
        let b = self.buckets.entry(peer.to_string()).or_insert((self.capacity as f64, now));
        let elapsed = now.duration_since(b.1).as_secs_f64();
        b.0 = (b.0 + elapsed * self.refill_per_sec as f64).min(self.capacity as f64);
        b.1 = now;
        if b.0 >= 1.0 { b.0 -= 1.0; true } else { false }
    }

    pub fn penalize(&mut self, peer: &str) {
        if let Some(b) = self.buckets.get_mut(peer) { b.0 = 0.0; }
    }
}

/// End-to-end encryption via libsodium XChaCha20-Poly1305.
#[link(name = "sodium")]
unsafe extern "C" {
    fn crypto_aead_xchacha20poly1305_ietf_encrypt(
        c: *mut u8, clen: *mut u64, m: *const u8, mlen: u64,
        ad: *const u8, adlen: u64, nsec: *const u8,
        npub: *const u8, k: *const u8) -> i32;
    fn crypto_aead_xchacha20poly1305_ietf_decrypt(
        m: *mut u8, mlen: *mut u64, nsec: *mut u8,
        c: *const u8, clen: u64, ad: *const u8, adlen: u64,
        npub: *const u8, k: *const u8) -> i32;
}

const KEYBYTES: usize = 32;
const NPUBBYTES: usize = 24;
const ABYTES: usize = 16;

/// Encrypt (E2E). Returns ciphertext||tag.
pub fn e2e_encrypt(key: &[u8; KEYBYTES], nonce: &[u8; NPUBBYTES], plaintext: &[u8]) -> Option<Vec<u8>> {
    let mut out = vec![0u8; plaintext.len() + ABYTES];
    let mut outlen = 0u64;
    let rc = unsafe {
        crypto_aead_xchacha20poly1305_ietf_encrypt(
            out.as_mut_ptr(), &mut outlen, plaintext.as_ptr(), plaintext.len() as u64,
            std::ptr::null(), 0, std::ptr::null(), nonce.as_ptr(), key.as_ptr())
    };
    if rc == 0 { out.truncate(outlen as usize); Some(out) } else { None }
}

/// Decrypt (E2E). Returns plaintext.
pub fn e2e_decrypt(key: &[u8; KEYBYTES], nonce: &[u8; NPUBBYTES], ct: &[u8]) -> Option<Vec<u8>> {
    if ct.len() < ABYTES { return None; }
    let mut out = vec![0u8; ct.len() - ABYTES];
    let mut outlen = 0u64;
    let rc = unsafe {
        crypto_aead_xchacha20poly1305_ietf_decrypt(
            out.as_mut_ptr(), &mut outlen, std::ptr::null_mut(),
            ct.as_ptr(), ct.len() as u64, std::ptr::null(), 0, nonce.as_ptr(), key.as_ptr())
    };
    if rc == 0 { out.truncate(outlen as usize); Some(out) } else { None }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn rate_limit_works() {
        let mut rl = RateLimiter::new(2, 1);
        assert!(rl.allow("peer"));
        assert!(rl.allow("peer"));
        assert!(!rl.allow("peer")); // bucket empty
    }
    #[test]
    fn e2e_roundtrip() {
        let key = [7u8; 32];
        let nonce = [9u8; 24];
        let ct = e2e_encrypt(&key, &nonce, b"hello bw").unwrap();
        let pt = e2e_decrypt(&key, &nonce, &ct).unwrap();
        assert_eq!(pt, b"hello bw");
    }
}