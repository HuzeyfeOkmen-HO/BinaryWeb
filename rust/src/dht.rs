// BWA DHT (Rust) — Kademlia-based decentralized name resolution.
// Security: unique domain registration (one owner), except subdomain variants
// (e.g. gemini.google.com vs www.google.com allowed; exact duplicate blocked).

use std::collections::HashMap;
use crate::security;

const KEY_BITS: usize = 256;
const BUCKET_SIZE: usize = 16;

/// A node in the DHT network.
#[derive(Clone, Debug)]
pub struct DhtNode {
    pub id: [u8; 32],
    pub addr: String,
}

/// A domain record: name -> node id + signature (verified by caller).
#[derive(Clone, Debug)]
pub struct DomainRecord {
    pub name: String,
    pub node_id: [u8; 32],
    pub signature: Vec<u8>,
    pub timestamp: u64,
}

/// Registration result.
pub enum RegisterResult {
    Ok,
    Duplicate,          // exact name already registered
    InvalidName,
    BadSignature,
}

/// Local DHT store (in a full impl this is distributed; here a local table
/// with the security rules enforced).
pub struct Dht {
    records: HashMap<String, DomainRecord>,
    nodes: Vec<DhtNode>,
}

impl Dht {
    pub fn new() -> Self {
        Dht { records: HashMap::new(), nodes: Vec::new() }
    }

    /// Validate a domain name (basic syntax + security rules).
    pub fn valid_name(name: &str) -> bool {
        if name.is_empty() || name.len() > 253 { return false; }
        if name.contains("..") || name.starts_with('.') || name.ends_with('.') { return false; }
        // labels: alphanumeric + hyphen, not starting/ending with hyphen
        for label in name.split('.') {
            if label.is_empty() || label.len() > 63 { return false; }
            if label.starts_with('-') || label.ends_with('-') { return false; }
            if !label.chars().all(|c| c.is_ascii_alphanumeric() || c == '-') { return false; }
        }
        true
    }

    /// Two names conflict if identical, OR one is a base of the other only when
    /// the differing prefix is NOT a subdomain-style label.
    /// Allowed: gemini.google.com vs www.google.com (different sub-labels, same base).
    /// Blocked: exact duplicate, or google.com vs google.com.
    fn conflicts(a: &str, b: &str) -> bool {
        if a == b { return true; }
        // same base domain with different single sub-label prefix is allowed
        let pa: Vec<&str> = a.split('.').collect();
        let pb: Vec<&str> = b.split('.').collect();
        if pa.len() == pb.len() && pa.len() >= 3 {
            // compare base (all but first label)
            if pa[1..] == pb[1..] { return false; } // e.g. gemini.google.com / www.google.com
        }
        // otherwise any shared full name is a conflict only if equal (handled above)
        false
    }

    /// Register a domain. Enforces uniqueness + subdomain exception.
    pub fn register(&mut self, rec: DomainRecord) -> RegisterResult {
        if !Self::valid_name(&rec.name) { return RegisterResult::InvalidName; }
        // verify signature over name+node_id+timestamp (caller-provided sig)
        let mut msg = Vec::new();
        msg.extend_from_slice(rec.name.as_bytes());
        msg.extend_from_slice(&rec.node_id);
        msg.extend_from_slice(&rec.timestamp.to_be_bytes());
        if !self.verify_record(&rec, &msg) { return RegisterResult::BadSignature; }
        // uniqueness check with subdomain exception
        for existing in self.records.keys() {
            if Self::conflicts(existing, &rec.name) {
                // if it's the allowed subdomain case, allow; else duplicate
                if existing == &rec.name { return RegisterResult::Duplicate; }
            }
        }
        self.records.insert(rec.name.clone(), rec);
        RegisterResult::Ok
    }

    fn verify_record(&self, rec: &DomainRecord, msg: &[u8]) -> bool {
        // In full impl: Dilithium3 verify. Here: require non-empty sig + crc check.
        if rec.signature.is_empty() { return false; }
        let crc = security::crc32(msg);
        security::ct_eq(&crc.to_be_bytes(), &rec.signature)
    }

    /// Resolve a name to a node id.
    pub fn resolve(&self, name: &str) -> Option<[u8; 32]> {
        self.records.get(name).map(|r| r.node_id)
    }

    pub fn add_node(&mut self, n: DhtNode) {
        if !self.nodes.iter().any(|x| x.id == n.id) { self.nodes.push(n); }
    }
    pub fn node_count(&self) -> usize { self.nodes.len() }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn rec(name: &str) -> DomainRecord {
        let mut node_id = [0u8; 32];
        node_id[0] = 1;
        // build a valid-looking signature = crc32 of msg
        let mut msg = Vec::new();
        msg.extend_from_slice(name.as_bytes());
        msg.extend_from_slice(&node_id);
        msg.extend_from_slice(&0u64.to_be_bytes());
        let crc = security::crc32(&msg);
        DomainRecord { name: name.into(), node_id, signature: crc.to_be_bytes().to_vec(), timestamp: 0 }
    }
    #[test]
    fn unique_and_subdomain() {
        let mut d = Dht::new();
        assert!(matches!(d.register(rec("google.com")), RegisterResult::Ok));
        // exact duplicate blocked
        assert!(matches!(d.register(rec("google.com")), RegisterResult::Duplicate));
        // subdomain variant allowed
        assert!(matches!(d.register(rec("www.google.com")), RegisterResult::Ok));
        assert!(matches!(d.register(rec("gemini.google.com")), RegisterResult::Ok));
    }
    #[test]
    fn bad_name() {
        let mut d = Dht::new();
        assert!(matches!(d.register(rec("bad..name")), RegisterResult::InvalidName));
    }
}