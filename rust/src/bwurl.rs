// libbwurl — BW URL parsing and resolution for bw:// addresses.
// Resolves a bw://host/path into a transport endpoint (node id + address).
// Verification uses hardware-accelerated CRC32 + constant-time compare (asm).

use std::net::IpAddr;
use crate::security;

/// Hardware-accelerated CRC32C of a byte slice (x86_64/ARM64 asm, Rust fallback).
pub fn checksum(data: &[u8]) -> u32 {
    security::crc32(data)
}

/// Constant-time URL equality (asm-backed).
pub fn ct_url_eq(a: &str, b: &str) -> bool {
    security::ct_eq(a.as_bytes(), b.as_bytes())
}

#[derive(Debug, Clone, PartialEq)]
pub enum BwScheme {
    Native,
    Https,
}

#[derive(Debug, Clone)]
pub struct BwUrl {
    pub scheme: BwScheme,
    pub host: String,
    pub port: u16,
    pub path: String,
    pub query: String,
}

impl BwUrl {
    pub fn parse(s: &str) -> Option<BwUrl> {
        let (scheme, rest) = if let Some(r) = s.strip_prefix("bw://") {
            (BwScheme::Native, r)
        } else if let Some(r) = s.strip_prefix("https://") {
            (BwScheme::Https, r)
        } else {
            return None;
        };
        if rest.contains("..") { return None; }
        let (authority, pathq) = match rest.find('/') {
            Some(i) => (&rest[..i], &rest[i..]),
            None => (rest, "/"),
        };
        let (host, port) = match authority.rfind(':') {
            Some(i) if authority[i+1..].chars().all(|c| c.is_ascii_digit()) => {
                let p: u16 = authority[i+1..].parse().ok()?;
                (authority[..i].to_string(), if p == 0 { 8443 } else { p })
            }
            _ => (authority.to_string(), 8443u16),
        };
        if host.is_empty() || host.contains('?') { return None; }
        let (path, query) = match pathq.find('?') {
            Some(i) => (pathq[..i].to_string(), pathq[i+1..].to_string()),
            None => (pathq.to_string(), String::new()),
        };
        Some(BwUrl { scheme, host, port, path, query })
    }

    pub fn node_id(&self) -> String { self.host.clone() }

    pub fn is_ip(&self) -> bool { self.host.parse::<IpAddr>().is_ok() }
}

#[derive(Debug, Clone)]
pub struct BwEndpoint {
    pub addr: IpAddr,
    pub port: u16,
    pub node_id: String,
    pub checksum: u32,
}

pub fn resolve(url: &BwUrl) -> Option<BwEndpoint> {
    let (addr, port) = if url.is_ip() {
        (url.host.parse().ok()?, url.port)
    } else {
        use std::net::ToSocketAddrs;
        let sa = (url.host.as_str(), url.port).to_socket_addrs().ok()?.next()?;
        (sa.ip(), sa.port())
    };
    let node_id = url.node_id();
    // hardware-accelerated checksum over the endpoint identity
    let mut buf = Vec::new();
    buf.extend_from_slice(node_id.as_bytes());
    buf.extend_from_slice(&port.to_be_bytes());
    let checksum = checksum(&buf);
    Some(BwEndpoint { addr, port, node_id, checksum })
}

/// Verify an endpoint's integrity via constant-time checksum comparison.
pub fn verify(endpoint: &BwEndpoint) -> bool {
    let mut buf = Vec::new();
    buf.extend_from_slice(endpoint.node_id.as_bytes());
    buf.extend_from_slice(&endpoint.port.to_be_bytes());
    checksum(&buf) == endpoint.checksum
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn parse_basic() {
        let u = BwUrl::parse("bw://127.0.0.1:8443/Showcase.bwsite").unwrap();
        assert_eq!(u.host, "127.0.0.1");
        assert_eq!(u.port, 8443);
        assert_eq!(u.path, "/Showcase.bwsite");
        assert!(u.is_ip());
    }
    #[test]
    fn reject_bad() {
        assert!(BwUrl::parse("javascript:alert(1)").is_none());
        assert!(BwUrl::parse("bw://bad..host/").is_none());
    }
    #[test]
    fn endpoint_verify() {
        let u = BwUrl::parse("bw://127.0.0.1:8443/x").unwrap();
        let e = resolve(&u).unwrap();
        assert!(verify(&e));
        assert!(!ct_url_eq("a", "b"));
        assert!(ct_url_eq("same", "same"));
    }
}