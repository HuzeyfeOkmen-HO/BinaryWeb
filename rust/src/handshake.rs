// handshake — authenticated BWT connection handshake (protocol v3).
// Builds the signed transcript, verifies it, and derives directional AEAD keys.
// This is the core of the new-protocol connection; transport wiring is separate.

use crate::bwsc::{
    bw_security_decapsulate, bw_security_derive_session_key, bw_security_encapsulate,
    bw_security_generate_keypair, bw_security_sign, bw_security_verify,
};
use std::os::raw::{c_int, c_uint, c_void};

pub const BWT_VERSION: u16 = 0x0003;
pub const KEM_CT_LEN: usize = 1568;
pub const NODE_ID_LEN: usize = 32;
pub const NONCE_LEN: usize = 24;
pub const KEY_LEN: usize = 32;
pub const SIG_LEN: usize = 3309;
const KP_LEN: usize = 1568 + 3168 + 1952 + 4032 + 32;

#[link(name = "sodium")]
unsafe extern "C" {
    fn crypto_kdf_derive_from_key(
        subkey: *mut u8,
        subkey_len: usize,
        subkey_id: u64,
        ctx: *const u8,
        key: *const u8,
    ) -> c_int;
    fn sodium_init() -> c_int;
}

/// The signed handshake transcript (both directions build identical bytes).
pub struct Transcript {
    pub version: u16,
    pub init_node_id: [u8; NODE_ID_LEN],
    pub resp_node_id: [u8; NODE_ID_LEN],
    pub init_port: u16,
    pub resp_port: u16,
    pub kem_ct: Vec<u8>,
    pub init_nonce: [u8; NONCE_LEN],
    pub resp_nonce: [u8; NONCE_LEN],
}

impl Transcript {
    pub fn serialize(&self) -> Vec<u8> {
        let mut v = Vec::with_capacity(2 + 32 + 32 + 2 + 2 + KEM_CT_LEN + 24 + 24);
        v.extend_from_slice(&self.version.to_be_bytes());
        v.extend_from_slice(&self.init_node_id);
        v.extend_from_slice(&self.resp_node_id);
        v.extend_from_slice(&self.init_port.to_be_bytes());
        v.extend_from_slice(&self.resp_port.to_be_bytes());
        v.extend_from_slice(&self.kem_ct);
        v.extend_from_slice(&self.init_nonce);
        v.extend_from_slice(&self.resp_nonce);
        v
    }
}

/// Directional AEAD keys derived from the session key + transcript context.
pub struct DirectionalKeys {
    pub c2s: [u8; KEY_LEN],
    pub s2c: [u8; KEY_LEN],
}

fn kdf(session_key: &[u8; KEY_LEN], id: u64, ctx: &[u8; 8]) -> [u8; KEY_LEN] {
    let mut out = [0u8; KEY_LEN];
    unsafe {
        if crypto_kdf_derive_from_key(out.as_mut_ptr(), KEY_LEN, id, ctx.as_ptr(), session_key.as_ptr()) != 0 {
            return [0u8; KEY_LEN];
        }
    }
    out
}

pub fn derive_directional(session_key: &[u8; KEY_LEN]) -> DirectionalKeys {
    let c2s = kdf(session_key, 1, b"BWc2s\0\0\0");
    let s2c = kdf(session_key, 2, b"BWs2c\0\0\0");
    DirectionalKeys { c2s, s2c }
}

/// Client side: encapsulate to server KEM key, build+sign transcript.
/// Returns (kem_ct, shared_secret, signature) or None on failure.
pub fn client_hello(
    client_kp: &[u8; KP_LEN],
    server_kem_pub: &[u8],
    server_node_id: &[u8; NODE_ID_LEN],
    init_port: u16,
    resp_port: u16,
    init_nonce: [u8; NONCE_LEN],
    resp_nonce: [u8; NONCE_LEN],
) -> Option<(Vec<u8>, [u8; 32], Vec<u8>)> {
    let mut kem_ct = vec![0u8; KEM_CT_LEN + 32];
    let mut ss = [0u8; 32];
    let ok = unsafe {
        bw_security_encapsulate(server_kem_pub.as_ptr(), kem_ct.as_mut_ptr() as *mut c_void, ss.as_mut_ptr())
    };
    if ok != 1 {
        return None;
    }
    kem_ct.truncate(KEM_CT_LEN);
    let client_node_id = node_id(client_kp);
    let t = Transcript {
        version: BWT_VERSION,
        init_node_id: client_node_id,
        resp_node_id: *server_node_id,
        init_port,
        resp_port,
        kem_ct: kem_ct.clone(),
        init_nonce,
        resp_nonce,
    };
    let msg = t.serialize();
    let mut sig = vec![0u8; SIG_LEN];
    let ok = unsafe {
        bw_security_sign(client_kp as *const _ as *const c_void, msg.as_ptr(), msg.len(), sig.as_mut_ptr() as *mut c_void)
    };
    if ok != 1 {
        return None;
    }
    Some((kem_ct, ss, sig))
}

/// Server side: decapsulate, verify client signature, build+sign response transcript.
/// Returns (shared_secret, server_signature) or None on any failure.
pub fn server_hello(
    server_kp: &[u8; KP_LEN],
    client_sign_pub: &[u8],
    client_node_id: &[u8; NODE_ID_LEN],
    client_kem_ct: &[u8],
    client_sig: &[u8],
    init_port: u16,
    resp_port: u16,
    init_nonce: [u8; NONCE_LEN],
    resp_nonce: [u8; NONCE_LEN],
) -> Option<([u8; 32], Vec<u8>)> {
    if client_kem_ct.len() != KEM_CT_LEN {
        return None;
    }
    let mut ss = [0u8; 32];
    let ok = unsafe {
        bw_security_decapsulate(server_kp.as_ptr().add(1568), client_kem_ct.as_ptr() as *const c_void, ss.as_mut_ptr())
    };
    if ok != 1 {
        return None;
    }
    let server_node_id = node_id(server_kp);
    let t = Transcript {
        version: BWT_VERSION,
        init_node_id: *client_node_id,
        resp_node_id: server_node_id,
        init_port,
        resp_port,
        kem_ct: client_kem_ct.to_vec(),
        init_nonce,
        resp_nonce,
    };
    let msg = t.serialize();
    let ok = unsafe {
        bw_security_verify(client_sign_pub.as_ptr(), msg.as_ptr(), msg.len(), client_sig.as_ptr() as *const c_void)
    };
    if ok != 1 {
        return None;
    }
    let mut sig = vec![0u8; SIG_LEN];
    let ok = unsafe {
        bw_security_sign(server_kp as *const _ as *const c_void, msg.as_ptr(), msg.len(), sig.as_mut_ptr() as *mut c_void)
    };
    if ok != 1 {
        return None;
    }
    Some((ss, sig))
}

/// Client verifies the server signature over the same transcript.
pub fn client_verify(
    client_kp: &[u8; KP_LEN],
    server_sign_pub: &[u8],
    server_node_id: &[u8; NODE_ID_LEN],
    server_kem_ct: &[u8],
    server_sig: &[u8],
    init_port: u16,
    resp_port: u16,
    init_nonce: [u8; NONCE_LEN],
    resp_nonce: [u8; NONCE_LEN],
) -> bool {
    if server_kem_ct.len() != KEM_CT_LEN {
        return false;
    }
    let t = Transcript {
        version: BWT_VERSION,
        init_node_id: node_id(client_kp),
        resp_node_id: *server_node_id,
        init_port,
        resp_port,
        kem_ct: server_kem_ct.to_vec(),
        init_nonce,
        resp_nonce,
    };
    let msg = t.serialize();
    unsafe { bw_security_verify(server_sign_pub.as_ptr(), msg.as_ptr(), msg.len(), server_sig.as_ptr() as *const c_void) == 1 }
}

fn sign_pub(kp: &[u8; KP_LEN]) -> &[u8] {
    &kp[1568 + 3168..1568 + 3168 + 1952]
}

fn node_id(kp: &[u8; KP_LEN]) -> [u8; NODE_ID_LEN] {
    let mut id = [0u8; NODE_ID_LEN];
    // node_id stored at end of keypair
    id.copy_from_slice(&kp[KP_LEN - NODE_ID_LEN..]);
    id
}

fn session_key(ss: &[u8; 32]) -> [u8; KEY_LEN] {
    let mut sk = [0u8; KEY_LEN];
    unsafe {
        let _ = bw_security_derive_session_key(ss.as_ptr(), sk.as_mut_ptr() as *mut c_void);
    }
    sk
}

#[cfg(test)]
mod tests {
    use super::*;

    fn gen() -> [u8; KP_LEN] {
        let mut kp = [0u8; KP_LEN];
        unsafe {
            assert_eq!(bw_security_generate_keypair(kp.as_mut_ptr() as *mut c_void), 1);
        }
        kp
    }

    #[test]
    fn full_authenticated_handshake() {
        let c = gen();
        let s = gen();
        let server_kem_pub = &s[..1568];
        let server_node = node_id(&s);
        let init_nonce = [7u8; NONCE_LEN];
        let resp_nonce = [9u8; NONCE_LEN];

        let (kem_ct, ss_c, sig_c) = client_hello(&c, server_kem_pub, &server_node, 18443, 8443, init_nonce, resp_nonce)
            .expect("client hello");
        let (ss_s, sig_s) = server_hello(&s, sign_pub(&c), &node_id(&c), &kem_ct, &sig_c, 18443, 8443, init_nonce, resp_nonce)
            .expect("server hello");
        assert_eq!(ss_c, ss_s, "shared secrets must match");
        assert!(client_verify(&c, sign_pub(&s), &server_node, &kem_ct, &sig_s, 18443, 8443, init_nonce, resp_nonce));

        let kc = session_key(&ss_c);
        let ks = session_key(&ss_s);
        let dc = derive_directional(&kc);
        let ds = derive_directional(&ks);
        assert_eq!(dc.c2s, ds.c2s);
        assert_eq!(dc.s2c, ds.s2c);
        assert_ne!(dc.c2s, dc.s2c, "directions must differ");
    }

    #[test]
    fn rejects_tampered_client_signature() {
        let c = gen();
        let s = gen();
        let server_node = node_id(&s);
        let (kem_ct, _ss, mut sig_c) =
            client_hello(&c, &s[..1568], &server_node, 1, 2, [0u8; 24], [1u8; 24]).unwrap();
        sig_c[0] ^= 0x01;
        assert!(server_hello(&s, sign_pub(&c), &node_id(&c), &kem_ct, &sig_c, 1, 2, [0u8; 24], [1u8; 24]).is_none());
    }

    #[test]
    fn rejects_wrong_identity() {
        let c = gen();
        let s = gen();
        let other = gen();
        let (kem_ct, _ss, sig_c) =
            client_hello(&c, &s[..1568], &node_id(&other), 1, 2, [0u8; 24], [1u8; 24]).unwrap();
        // server expects client identity = node_id(c), but transcript said other -> verify fails
        assert!(server_hello(&s, sign_pub(&c), &node_id(&c), &kem_ct, &sig_c, 1, 2, [0u8; 24], [1u8; 24]).is_none());
    }

    #[test]
    fn rejects_truncated_ciphertext() {
        let c = gen();
        let s = gen();
        let (kem_ct, _ss, sig_c) =
            client_hello(&c, &s[..1568], &node_id(&s), 1, 2, [0u8; 24], [1u8; 24]).unwrap();
        let short = &kem_ct[..100];
        assert!(server_hello(&s, sign_pub(&c), &node_id(&c), short, &sig_c, 1, 2, [0u8; 24], [1u8; 24]).is_none());
    }

    #[test]
    fn directional_kdf_is_stable() {
        let sk = [3u8; KEY_LEN];
        let a = derive_directional(&sk);
        let b = derive_directional(&sk);
        assert_eq!(a.c2s, b.c2s);
        assert_eq!(a.s2c, b.s2c);
    }

    #[test]
    fn transcript_bytes_are_deterministic() {
        let t = Transcript {
            version: BWT_VERSION,
            init_node_id: [1u8; 32],
            resp_node_id: [2u8; 32],
            init_port: 1,
            resp_port: 2,
            kem_ct: vec![0u8; KEM_CT_LEN],
            init_nonce: [0u8; 24],
            resp_nonce: [0u8; 24],
        };
        assert_eq!(t.serialize(), t.serialize());
        assert_eq!(t.serialize().len(), 2 + 32 + 32 + 2 + 2 + KEM_CT_LEN + 24 + 24);
    }
}