// BWA — Binary Web Assembly compiler (Rust rewrite)
// Parses the C-style BWA source and emits a .bwsite package.

use std::env;
use std::fs;
use std::process::exit;

const OP_THEME: u8 = 1;
const OP_PAGE: u8 = 2;
const OP_SECTION: u8 = 3;
const OP_TITLE: u8 = 4;
const OP_EYEBROW: u8 = 5;
const OP_HEADING: u8 = 6;
const OP_TEXT: u8 = 7;
const OP_BUTTON: u8 = 8;
const OP_CARD: u8 = 9;
const OP_SITE_TITLE: u8 = 10;
const OP_ANIM: u8 = 11;
const OP_RSS: u8 = 12;
const OP_VIDEO: u8 = 13;
const OP_END: u8 = 255;

#[derive(Debug, PartialEq, Clone)]
enum Tok {
    Word(String),
    Str(String),
    LBrace,
    RBrace,
    LParen,
    RParen,
    Semi,
    Comma,
    Arrow,
    Eof,
}

fn lex(src: &str) -> Result<Vec<Tok>, String> {
    let b = src.as_bytes();
    let mut i = 0;
    let mut out = Vec::new();
    while i < b.len() {
        let c = b[i];
        match c {
            b' ' | b'\t' | b'\r' => { i += 1; }
            b'\n' => { i += 1; }
            b'/' if i + 1 < b.len() && b[i+1] == b'/' => { while i < b.len() && b[i] != b'\n' { i += 1; } }
            b'{' => { out.push(Tok::LBrace); i += 1; }
            b'}' => { out.push(Tok::RBrace); i += 1; }
            b'(' => { out.push(Tok::LParen); i += 1; }
            b')' => { out.push(Tok::RParen); i += 1; }
            b';' => { out.push(Tok::Semi); i += 1; }
            b',' => { out.push(Tok::Comma); i += 1; }
            b'-' if i + 1 < b.len() && b[i+1] == b'>' => { out.push(Tok::Arrow); i += 2; }
            b'"' => {
                i += 1;
                let mut s = String::new();
                while i < b.len() && b[i] != b'"' {
                    if b[i] == b'\\' && i + 1 < b.len() {
                        i += 1;
                        match b[i] { b'n' => s.push('\n'), b't' => s.push('\t'), b'"' => s.push('"'), b'\\' => s.push('\\'), _ => return Err("bad escape".into()) }
                    } else { s.push(b[i] as char); }
                    i += 1;
                }
                if i >= b.len() { return Err("unterminated string".into()); }
                i += 1;
                out.push(Tok::Str(s));
            }
            _ if c.is_ascii_alphabetic() || c == b'_' => {
                let st = i;
                while i < b.len() && (b[i].is_ascii_alphanumeric() || b[i] == b'_' || b[i] == b'-') { i += 1; }
                out.push(Tok::Word(src[st..i].to_string()));
            }
            _ => return Err(format!("invalid char '{}'", c as char)),
        }
    }
    out.push(Tok::Eof);
    Ok(out)
}

struct Parser { t: Vec<Tok>, i: usize }
impl Parser {
    fn cur(&self) -> Tok { self.t[self.i].clone() }
    fn next(&mut self) { if self.i + 1 < self.t.len() { self.i += 1; } }
    fn expect(&mut self, k: Tok, msg: &str) -> Result<(), String> {
        if self.cur() == k { self.next(); Ok(()) } else { Err(format!("expected {msg}, got {:?}", self.cur())) }
    }
    fn word_is(&self, w: &str) -> bool { matches!(self.cur(), Tok::Word(s) if s == w) }
}

struct Emitter { buf: Vec<u8> }
impl Emitter {
    fn u8(&mut self, v: u8) { self.buf.push(v); }
    fn u16(&mut self, v: u16) { self.buf.extend_from_slice(&v.to_be_bytes()); }
    fn str(&mut self, s: &str) { self.u16(s.len() as u16); self.buf.extend_from_slice(s.as_bytes()); }
    fn op1(&mut self, op: u8, s: &str) { self.u8(op); self.str(s); }
}

fn parse_block(p: &mut Parser, e: &mut Emitter) -> Result<(), String> {
    while !matches!(p.cur(), Tok::RBrace | Tok::Eof) {
        if p.word_is("theme") {
            p.next();
            p.expect(Tok::LParen, "'('")?;
            let tk = p.cur().clone(); let k = match tk { Tok::Str(s) => { p.next(); s } _ => return Err("theme key".into()) };
            p.expect(Tok::Comma, "','")?;
            let tk = p.cur().clone(); let v = match tk { Tok::Str(s) => { p.next(); s } _ => return Err("theme val".into()) };
            p.expect(Tok::RParen, "')'")?;
            p.expect(Tok::Semi, "';'")?;
            e.u8(OP_THEME); e.str(&k); e.str(&v);
} else if p.word_is("page") || p.word_is("section") || p.word_is("card") {
            let op = if p.word_is("page") { OP_PAGE } else if p.word_is("section") { OP_SECTION } else { OP_CARD };
            p.next();
            p.expect(Tok::LParen, "'('")?;
            let name = match p.cur() {
                Tok::Str(s) => { p.next(); s }
                Tok::Word(s) if op == OP_SECTION => { p.next(); s }
                _ => return Err("container name".into()),
            };
            /* card may omit its block: card("name"); */
            if op == OP_CARD && matches!(p.cur(), Tok::RParen) {
                p.next();
                p.expect(Tok::Semi, "';'")?;
                e.op1(OP_CARD, &name);
                e.u8(OP_END);
                continue;
            }
            p.expect(Tok::Comma, "','")?;
            e.op1(op, &name);
            p.expect(Tok::LBrace, "'{'")?;
            parse_block(p, e)?;
            p.expect(Tok::RBrace, "'}'")?;
            e.u8(OP_END);
            p.expect(Tok::RParen, "')'")?;
            p.expect(Tok::Semi, "';'")?;
        } else if p.word_is("title") || p.word_is("eyebrow") || p.word_is("heading") || p.word_is("text") || p.word_is("anim") || p.word_is("rss") || p.word_is("video") {
            let w = match p.cur() { Tok::Word(s) => s.clone(), _ => unreachable!() };
            let op = match w.as_str() { "title" => OP_TITLE, "eyebrow" => OP_EYEBROW, "heading" => OP_HEADING, "anim" => OP_ANIM, "rss" => OP_RSS, "video" => OP_VIDEO, _ => OP_TEXT };
            p.next();
            p.expect(Tok::LParen, "'('")?;
            let tk = p.cur().clone(); let s = match tk { Tok::Str(s) => { p.next(); s } _ => return Err("string arg".into()) };
            p.expect(Tok::RParen, "')'")?;
            p.expect(Tok::Semi, "';'")?;
            e.op1(op, &s);
        } else if p.word_is("button") {
            p.next();
            p.expect(Tok::LParen, "'('")?;
            let tk = p.cur().clone(); let label = match tk { Tok::Str(s) => { p.next(); s } _ => return Err("button label".into()) };
            p.expect(Tok::Comma, "','")?;
            let tk = p.cur().clone(); let route = match tk { Tok::Str(s) => { p.next(); s } _ => return Err("button route".into()) };
            p.expect(Tok::RParen, "')'")?;
            p.expect(Tok::Semi, "';'")?;
            e.u8(OP_BUTTON); e.str(&label); e.str(&route);
        } else {
            return Err(format!("unknown statement {:?}", p.cur()));
        }
    }
    Ok(())
}

#[cfg(target_arch = "x86_64")]
mod crc32_impl {
    unsafe extern "C" {
        fn bwa_crc32_x86_64(data: *const u8, len: usize) -> u32;
    }
    pub fn crc32(data: &[u8]) -> u32 {
        unsafe { bwa_crc32_x86_64(data.as_ptr(), data.len()) }
    }
}

#[cfg(target_arch = "x86_64")]
fn crc32(data: &[u8]) -> u32 { crc32_impl::crc32(data) }

#[cfg(not(target_arch = "x86_64"))]
fn crc32(data: &[u8]) -> u32 {
    let mut c = 0xffffffffu32;
    for &b in data {
        c ^= b as u32;
        for _ in 0..8 { c = (c >> 1) ^ (0x82f63b78u32 & (0u32.wrapping_sub(c & 1))); }
    }
    !c
}

fn compile(src: &str) -> Result<Vec<u8>, String> {
    let toks = lex(src)?;
    let mut p = Parser { t: toks, i: 0 };
    let mut e = Emitter { buf: Vec::new() };
    if !p.word_is("site") { return Err("must start with 'site'".into()); }
    p.next();
    let tk = p.cur().clone(); let name = match tk { Tok::Word(s) => { p.next(); s } _ => return Err("site name".into()) };
    p.expect(Tok::LParen, "'('")?;
    if !p.word_is("void") { return Err("expected 'void'".into()); }
    p.next();
    p.expect(Tok::RParen, "')'")?;
    p.expect(Tok::LBrace, "'{'")?;
    let name = name;
    e.op1(OP_SITE_TITLE, &name);
    parse_block(&mut p, &mut e)?;
    p.expect(Tok::RBrace, "'}'")?;
    e.u8(OP_END);
    Ok(e.buf)
}

fn writepkg(path: &str, body: &[u8]) -> std::io::Result<()> {
    let mut h = [0u8; 16];
    h[..6].copy_from_slice(b"BWSITE");
    h[6] = 0; h[7] = 1;
    let n = body.len() as u32;
    let c = crc32(body);
    h[8..12].copy_from_slice(&n.to_be_bytes());
    h[12..16].copy_from_slice(&c.to_be_bytes());
    let mut f = fs::File::create(path)?;
    use std::io::Write;
    f.write_all(&h)?;
    f.write_all(body)?;
    Ok(())
}

fn main() {
    let args: Vec<String> = env::args().collect();
    if args.len() == 2 && (args[1] == "--version" || args[1] == "-V") {
        println!("BWA (Binary Web Assembly) compiler 0.2.0 (Rust)");
        return;
    }
    if args.len() != 4 || args[2] != "-o" {
        eprintln!("Usage: bwa source.bwa -o site.bwsite");
        exit(2);
    }
    let src = fs::read_to_string(&args[1]).unwrap_or_else(|e| { eprintln!("bwa: {e}"); exit(1); });
    match compile(&src) {
        Ok(body) => match writepkg(&args[3], &body) {
            Ok(_) => println!("BWA: compiled {} -> {} ({} bytes)", args[1], args[3], body.len() + 16),
            Err(e) => { eprintln!("bwa: write error: {e}"); exit(1); }
        },
        Err(e) => { eprintln!("bwa: {e}"); exit(1); }
    }
}