// bwurl — resolve bw:// URLs to transport endpoints.
use std::env;
use binaryweb_rust::bwurl::{self, BwUrl};

fn main() {
    let args: Vec<String> = env::args().collect();
    if args.len() < 2 {
        eprintln!("Usage: bwurl <bw://url>");
        eprintln!("       bwurl --version");
        std::process::exit(2);
    }
    if args[1] == "--version" || args[1] == "-V" {
        println!("bwurl 0.1.0 (libbwurl)");
        return;
    }
    let url = match BwUrl::parse(&args[1]) {
        Some(u) => u,
        None => { eprintln!("bwurl: invalid URL: {}", args[1]); std::process::exit(1); }
    };
    println!("scheme:  {:?}", url.scheme);
    println!("host:    {}", url.host);
    println!("port:    {}", url.port);
    println!("path:    {}", url.path);
    println!("node_id: {}", url.node_id());
    match bwurl::resolve(&url) {
        Some(e) => {
            println!("resolved: {}:{} (node {})", e.addr, e.port, e.node_id);
            println!("checksum: {:08x} (verified: {})", e.checksum, bwurl::verify(&e));
        }
        None => { eprintln!("bwurl: resolution failed"); std::process::exit(1); }
    }
}