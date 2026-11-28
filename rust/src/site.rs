// BWA site package reader (Rust) — reads .bwsite into memory structures.

#[derive(Default, Clone)]
pub struct Theme {
    pub background: [u8; 3],
    pub surface: [u8; 3],
    pub foreground: [u8; 3],
    pub muted: [u8; 3],
    pub accent: [u8; 3],
}

#[derive(Clone)]
pub struct Block {
    pub kind: u8,
    pub text: String,
    pub extra: String,
}

pub struct Page {
    pub path: String,
    pub title: String,
    pub blocks: Vec<Block>,
}

pub struct Site {
    pub title: String,
    pub theme: Theme,
    pub pages: Vec<Page>,
    pub current: usize,
}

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

struct Reader<'a> { d: &'a [u8], p: usize }
impl<'a> Reader<'a> {
    fn u8(&mut self) -> Option<u8> { let v = *self.d.get(self.p)?; self.p += 1; Some(v) }
    fn str(&mut self) -> Option<String> {
        let n = ((self.u8()? as usize) << 8) | self.u8()? as usize;
        let s = std::str::from_utf8(self.d.get(self.p..self.p + n)?).ok()?.to_string();
        self.p += n;
        Some(s)
    }
}

fn hex(s: &str) -> [u8; 3] {
    if s.len() >= 7 && s.as_bytes()[0] == b'#' {
        let v = u32::from_str_radix(&s[1..7], 16).unwrap_or(0);
        [(v >> 16) as u8, (v >> 8) as u8, v as u8]
    } else { [30, 30, 30] }
}

pub fn load(path: &str) -> Option<Site> {
    let data = std::fs::read(path).ok()?;
    if data.len() < 16 || &data[..6] != b"BWSITE" { return None; }
    let n = ((data[8] as usize) << 24) | ((data[9] as usize) << 16) | ((data[10] as usize) << 8) | data[11] as usize;
    let body = data.get(16..16 + n)?;
    let mut r = Reader { d: body, p: 0 };
    let mut site = Site { title: String::new(), theme: Theme::default(), pages: Vec::new(), current: 0 };
    // top-level
    let mut stack: Vec<usize> = Vec::new(); // page indices for nested blocks
    let mut cur_page: Option<usize> = None;
    while let Some(op) = r.u8() {
        if op == OP_END {
            if cur_page.is_some() { cur_page = None; }
            continue;
        }
        match op {
            OP_THEME => {
                let k = r.str()?; let v = r.str()?;
                match k.as_str() {
                    "background" => site.theme.background = hex(&v),
                    "surface" => site.theme.surface = hex(&v),
                    "foreground" => site.theme.foreground = hex(&v),
                    "muted" => site.theme.muted = hex(&v),
                    "accent" => site.theme.accent = hex(&v),
                    _ => {}
                }
            }
            OP_SITE_TITLE => { site.title = r.str()?; }
            OP_PAGE => {
                let path = r.str()?;
                site.pages.push(Page { path, title: String::new(), blocks: Vec::new() });
                cur_page = Some(site.pages.len() - 1);
                stack.push(cur_page.unwrap());
            }
            OP_SECTION => { let _ = r.str()?; }
            OP_CARD => { let name = r.str()?; if let Some(pi) = cur_page { site.pages[pi].blocks.push(Block { kind: OP_CARD, text: name, extra: String::new() }); } }
            OP_TITLE | OP_EYEBROW | OP_HEADING | OP_TEXT | OP_ANIM | OP_RSS | OP_VIDEO => {
                let s = r.str()?;
                if op == OP_TITLE { if let Some(pi) = cur_page { site.pages[pi].title = s.clone(); } }
                if let Some(pi) = cur_page { site.pages[pi].blocks.push(Block { kind: op, text: s, extra: String::new() }); }
            }
            OP_BUTTON => {
                let label = r.str()?; let route = r.str()?;
                if let Some(pi) = cur_page { site.pages[pi].blocks.push(Block { kind: OP_BUTTON, text: label, extra: route }); }
            }
            _ => {}
        }
    }
    if site.pages.is_empty() { return None; }
    Some(site)
}