// tun-demo — independent same-host transport via TUN + kernel routing (dual-stack).
// Usage: tun-demo <server|client> <name> <ipv4> <ipv6>
use binaryweb_rust::bwtun_transport::TunTransport;
use std::io::Write;
use std::process::Command;

fn run(cmd: &str, args: &[&str]) {
    let _ = Command::new(cmd).args(args).status();
}

fn main() {
    let a: Vec<String> = std::env::args().collect();
    let role = a.get(1).map(|s| s.as_str()).unwrap_or("server");
    let name = a.get(2).map(|s| s.as_str()).unwrap_or("bwtun0");
    let ip4 = a.get(3).map(|s| s.as_str()).unwrap_or("10.9.0.1/24");
    let ip6 = a.get(4).map(|s| s.as_str()).unwrap_or("fd00::1/64");
    let t = TunTransport::new(name).expect("open tun (need root)");
    /* self-configure: assign IPv4 + IPv6, bring up (dual-stack) */
    run("ip", &["addr", "add", ip4, "dev", name]);
    run("ip", &["addr", "add", ip6, "dev", name]);
    run("ip", &["link", "set", name, "up"]);
    let mut buf = [0u8; 2048];
    if role == "server" {
        loop {
            let n = t.recv(&mut buf);
            if n > 0 { t.send(&buf[..n]); let mut so = std::io::stdout(); let _ = writeln!(so, "echoed {} bytes", n); }
        }
    } else {
        t.send(b"BW-PING");
        let n = t.recv(&mut buf);
        println!("client got {} bytes: {:?}", n, &buf[..n.min(16)]);
    }
}