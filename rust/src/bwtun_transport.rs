// bwtun_transport — BW Protocol over TUN with IPv4 encapsulation (independent L4).
use crate::bwtun::Tun;

pub struct TunTransport { tun: Tun }

fn ip_checksum(hdr: &[u8]) -> u16 {
    let mut sum = 0u32;
    for chunk in hdr.chunks(2) {
        let w = ((chunk[0] as u32) << 8) | (chunk.get(1).copied().unwrap_or(0) as u32);
        sum += w;
    }
    while sum >> 16 != 0 { sum = (sum & 0xffff) + (sum >> 16); }
    !(sum as u16)
}

impl TunTransport {
    pub fn new(name: &str) -> Option<Self> { Some(TunTransport { tun: Tun::new(name)? }) }

    /// Encapsulate a BW frame in an IPv4 packet and send via TUN.
    pub fn send(&self, frame: &[u8], dst_ip: [u8;4], src_ip: [u8;4]) -> bool {
        let total = 20 + frame.len();
        let mut pkt = vec![0u8; total];
        pkt[0] = 0x45;                       // version 4, IHL 5
        pkt[1] = 0;
        pkt[2..4].copy_from_slice(&(total as u16).to_be_bytes());
        pkt[4..6].copy_from_slice(&0u16.to_be_bytes()); // id
        pkt[6..8].copy_from_slice(&0u16.to_be_bytes()); // flags/frag
        pkt[8] = 64;                         // ttl
        pkt[9] = 253;                        // protocol = BW (custom)
        let ck = ip_checksum(&pkt[..20]);
        pkt[10..12].copy_from_slice(&ck.to_be_bytes());
        pkt[12..16].copy_from_slice(&src_ip);
        pkt[16..20].copy_from_slice(&dst_ip);
        pkt[20..].copy_from_slice(frame);
        self.tun.write(&pkt) > 0
    }

    /// Receive an IPv4 BW packet; returns the frame payload.
    pub fn recv(&self, buf: &mut [u8]) -> Option<Vec<u8>> {
        let n = self.tun.read(buf);
        if n < 20 { return None; }
        let ihl = ((buf[0] & 0x0f) as usize) * 4;
        if buf[9] != 253 { return None; }    // not BW
        Some(buf[ihl..n as usize].to_vec())
    }
}