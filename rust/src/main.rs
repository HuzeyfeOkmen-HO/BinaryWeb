mod sandbox;
mod site;
use binaryweb_rust::bwurl::BwUrl;
use binaryweb_rust::security;

use sdl3::event::Event;
use sdl3::keyboard::Keycode;
use sdl3::mouse::MouseButton;
use sdl3::pixels::Color;
use sdl3::rect::Rect;
use sdl3::render::{Canvas, TextureCreator};
use sdl3::ttf;
use sdl3::video::{Window, WindowContext};
use std::process::Command;

const OP_TITLE: u8 = 4;
const OP_EYEBROW: u8 = 5;
const OP_HEADING: u8 = 6;
const OP_TEXT: u8 = 7;
const OP_BUTTON: u8 = 8;
const OP_CARD: u8 = 9;
const OP_ANIM: u8 = 11;
const OP_RSS: u8 = 12;

struct Hit { x: i32, y: i32, w: i32, h: i32, route: String, is_button: bool }

struct Fonts {
    regular: ttf::Font<'static>,
    bold: ttf::Font<'static>,
    italic: ttf::Font<'static>,
    big: ttf::Font<'static>,
}

fn main() -> Result<(), Box<dyn std::error::Error>> {
    let sdl = sdl3::init()?;
    let video = sdl.video()?;
    let ttf_ctx = ttf::init()?;
    let window = video.window("BinaryWeb Browser", 1280, 720).position_centered().resizable().build()?;
    video.text_input().start(&window);
    let mut canvas = window.into_canvas();
    let tc: TextureCreator<WindowContext> = canvas.texture_creator();

    let reg = "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf";
    let bold = "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Bold.ttf";
    let italic = "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Italic.ttf";
    let fonts = Fonts {
        regular: ttf_ctx.load_font(reg, 22.0)?,
        bold: ttf_ctx.load_font(bold, 22.0)?,
        italic: ttf_ctx.load_font(italic, 22.0)?,
        big: ttf_ctx.load_font(bold, 34.0)?,
    };
    let _ = &fonts;

    let mut site: Option<site::Site> = None;
    let args: Vec<String> = std::env::args().collect();
    let mut pending = String::new();
    if args.len() >= 2 && args[1] != "--bench" { pending = args[1].clone(); }

    let bg = Color::RGB(18, 18, 24);
    let surface = Color::RGB(38, 40, 52);
    let fg = Color::RGB(235, 238, 245);
    let accent = Color::RGB(0, 150, 255);
    let mut slide = 0.0f64;
    let mut last_t = std::time::Instant::now();
    let mut hits: Vec<Hit> = Vec::new();
    let mut mx = 0i32; let mut my = 0i32;
    let mut address = String::new();
    let mut address_focus = false;
    let mut status = String::new();
    let tabbar = 42i32; let toolbar = 54i32;

    let mut pump = sdl.event_pump()?;
    'run: loop {
        for ev in pump.poll_iter() {
            match ev {
                Event::Quit { .. } => break 'run,
                Event::KeyDown { keycode: Some(Keycode::Escape), .. } => break 'run,
                Event::KeyDown { keycode: Some(Keycode::Backspace), .. } if address_focus => { address.pop(); }
                Event::KeyDown { keycode: Some(Keycode::Return), .. } if address_focus => {
                    let url = address.trim().to_string();
                    address_focus = false;
                    status = "Resolving...".into();
                    match BwUrl::parse(&url) {
                        Some(u) => {
                            match binaryweb_rust::bwurl::resolve(&u) {
                                Some(ep) => {
                                    if !binaryweb_rust::bwurl::verify(&ep) {
                                        status = "Endpoint verification FAILED".into();
                                    } else {
                                        status = format!("Resolved {}:{} (node {}) - connecting...",
                                            ep.addr, ep.port, ep.node_id);
                                        let out = Command::new("/home/huzeyfe/Masaüstü/BinaryWeb/build/bw-client")
                                            .args(["get", &url]).output();
                                        match out {
                                            Ok(o) if o.status.success() => {
                                                let p = String::from_utf8_lossy(&o.stdout);
                                                if let Some(line) = p.lines().find(|l| l.starts_with("Saved to ")) {
                                                    let path = line["Saved to ".len()..].trim().to_string();
                                                    // verify downloaded package CRC32C
                                                    match std::fs::read(&path) {
                                                        Ok(data) if data.len() >= 16 => {
                                                            let n = ((data[8] as usize)<<24)|((data[9] as usize)<<16)|((data[10] as usize)<<8)|data[11] as usize;
                                                            let expected = ((data[12] as u32)<<24)|((data[13] as u32)<<16)|((data[14] as u32)<<8)|data[15] as u32;
                                                            let actual = binaryweb_rust::security::crc32(&data[16..16+n]);
                                                            if actual == expected {
                                                                match site::load(&path) {
                                                                    Some(s) => { site = Some(s); slide = 0.0;
                                                                        status = format!("Connected & verified (crc {:08x}) - loaded {}", actual, url); }
                                                                    None => status = "Site parse failed".into(),
                                                                }
                                                            } else {
                                                                status = format!("CRC mismatch! expected {:08x} got {:08x}", expected, actual);
                                                            }
                                                        }
                                                        _ => status = "Downloaded file unreadable".into(),
                                                    }
                                                } else {
                                                    status = "No content received (server unreachable?)".into();
                                                }
                                            }
                                            Ok(o) => status = format!("Connect failed: {}", String::from_utf8_lossy(&o.stderr).trim()),
                                            Err(e) => status = format!("bw-client missing: {e}"),
                                        }
                                    }
                                }
                                None => status = "Resolution failed".into(),
                            }
                        }
                        None => status = "Invalid bw:// URL".into(),
                    }
                }
                Event::TextInput { text, .. } if address_focus => address.push_str(&text),
                Event::MouseMotion { x, y, .. } => { mx = x as i32; my = y as i32; }
                Event::MouseButtonDown { mouse_btn: MouseButton::Left, x, y, .. } => {
                    let (bx, by) = (x as i32, y as i32);
                    for h in &hits {
                        if bx >= h.x && bx <= h.x + h.w && by >= h.y && by <= h.y + h.h {
                            if h.is_button {
                                if let Some(s) = site.as_mut() {
                                    if s.pages[s.current].path != h.route {
                                        if let Some(idx) = s.pages.iter().position(|p| p.path == h.route) {
                                            s.current = idx; slide = 0.0;
                                        }
                                    }
                                }
                            } else if h.route == "A" {
                            address_focus = true;
                        } else if h.route == "N" || h.route == "O" {
                                if let Ok(o) = Command::new("zenity").args(["--file-selection", "--file-filter=*.bwsite"]).output() {
                                    let p = String::from_utf8_lossy(&o.stdout).trim().to_string();
                                    if !p.is_empty() { site = site::load(&p); slide = 0.0; }
                                }
                            }
                            break;
                        }
                    }
                }
                _ => {}
            }
        }

        let now = std::time::Instant::now();
        let dt = now.duration_since(last_t).as_secs_f64();
        last_t = now;
        if slide < 1.0 {
            slide += dt * 0.3;
            if slide > 1.0 { slide = 1.0; }
        }
        let off = ((1.0 - slide) * 140.0) as i32;

        canvas.set_draw_color(bg); canvas.clear();
        for y in 0..720i32 {
            let t = y as f64 / 720.0;
            canvas.set_draw_color(Color::RGB((bg.r as f64 + 10.0*t) as u8, (bg.g as f64 + 10.0*t) as u8, (bg.b as f64 + 14.0*t) as u8));
            canvas.draw_line((0, y), (1280, y)).ok();
        }

        hits.clear();
        // tab bar
        canvas.set_draw_color(surface); canvas.fill_rect(Rect::new(0, 0, 9999, tabbar as u32)).ok();
        let title = site.as_ref().map(|s| s.title.clone()).unwrap_or_else(|| "New Tab".into());
        draw_rounded(&mut canvas, &tc, 10, 6, 240, 30, 8, bg);
        draw_text(&mut canvas, &fonts.regular, &title, 22, 11, fg);
        draw_rounded(&mut canvas, &tc, 258, 6, 30, 30, 8, accent);
        draw_text(&mut canvas, &fonts.bold, "+", 267, 10, Color::WHITE);
        hits.push(Hit { x: 258, y: 6, w: 30, h: 30, route: "N".into(), is_button: false });

        // toolbar
        canvas.set_draw_color(surface); canvas.fill_rect(Rect::new(0, tabbar, 9999, toolbar as u32)).ok();
        let ty = tabbar + 10;
        draw_rounded(&mut canvas, &tc, 10, ty, 36, 34, 10, accent);
        draw_text(&mut canvas, &fonts.bold, "<", 21, ty + 6, Color::WHITE);
        hits.push(Hit { x: 10, y: ty, w: 36, h: 34, route: "B".into(), is_button: false });
        draw_rounded(&mut canvas, &tc, 52, ty, 36, 34, 10, accent);
        draw_text(&mut canvas, &fonts.bold, ">", 63, ty + 6, Color::WHITE);
        hits.push(Hit { x: 52, y: ty, w: 36, h: 34, route: "F".into(), is_button: false });
        draw_rounded(&mut canvas, &tc, 96, ty, 1000, 34, 10, bg);
        if address_focus { draw_rounded_outline(&mut canvas, &tc, 96, ty, 1000, 34, 10, accent); }
        let ph = if address.is_empty() { site.as_ref().map(|s| s.pages[s.current].path.clone()).unwrap_or_else(|| "Search or enter address".into()) } else { address.clone() };
        draw_text(&mut canvas, &fonts.regular, &ph, 108, ty + 7, fg);
        hits.push(Hit { x: 96, y: ty, w: 1000, h: 34, route: "A".into(), is_button: false });

        let ctop = tabbar + toolbar;
        match &site {
            None => {
                draw_text(&mut canvas, &fonts.big, "BinaryWeb Browser", 60, ctop + 60, fg);
                draw_text(&mut canvas, &fonts.regular, "A native, binary web browser.", 60, ctop + 115, fg);
                draw_text(&mut canvas, &fonts.italic, "Binary Web is not stable in Virtual Machines, be careful!", 60, ctop + 145, Color::RGBA(255, 180, 0, 255));
                if !status.is_empty() {
                    draw_text(&mut canvas, &fonts.regular, &status, 60, ctop + 150, accent);
                }
                draw_rounded(&mut canvas, &tc, 60, ctop + 200, 190, 48, 12, accent);
                draw_text(&mut canvas, &fonts.bold, "Open File...", 86, ctop + 213, Color::WHITE);
                hits.push(Hit { x: 60, y: ctop + 200, w: 190, h: 48, route: "O".into(), is_button: false });
            }
            Some(s) => {
                let theme = &s.theme;
                let accent_c = Color::RGB(theme.accent[0], theme.accent[1], theme.accent[2]);
                let fg_c = Color::RGB(theme.foreground[0], theme.foreground[1], theme.foreground[2]);
                let surf_c = Color::RGB(theme.surface[0], theme.surface[1], theme.surface[2]);
                let mut y = ctop + 30 + off;
                for b in &s.pages[s.current].blocks {
                    match b.kind {
                        OP_HEADING | OP_TITLE => { draw_text(&mut canvas, &fonts.big, &b.text, 40, y, fg_c); y += 54; }
                        OP_EYEBROW => { draw_text(&mut canvas, &fonts.italic, &b.text, 60, y, accent_c); y += 30; }
                        OP_TEXT => { draw_text(&mut canvas, &fonts.regular, &b.text, 60, y, fg_c); y += 32; }
                        OP_ANIM => { y += 6; }
                        OP_RSS => { draw_text(&mut canvas, &fonts.italic, &format!("RSS: {}", b.text), 60, y, accent_c); y += 30; }
                        OP_BUTTON => {
                            let btn = Rect::new(60, y, 190, 44);
                            let hover = mx >= btn.x && mx <= btn.x + btn.w as i32 && my >= btn.y && my <= btn.y + btn.h as i32;
                            let c = if hover { Color::RGB(accent_c.r.saturating_add(40), accent_c.g.saturating_add(40), accent_c.b.saturating_add(40)) } else { accent_c };
                            draw_shadow(&mut canvas, &tc, 60, y, 190, 44, 12);
                            draw_rounded(&mut canvas, &tc, 60, y, 190, 44, 12, c);
                            draw_text(&mut canvas, &fonts.bold, &b.text, 78, y + 11, Color::WHITE);
                            hits.push(Hit { x: 60, y, w: 190, h: 44, route: b.extra.clone(), is_button: true });
                            y += 56;
                        }
                        OP_CARD => {
                            let hover = mx >= 60 && mx <= 560 && my >= y && my <= y + 84;
                            let c = if hover { Color::RGB(surf_c.r+16, surf_c.g+16, surf_c.b+20) } else { surf_c };
                            draw_shadow(&mut canvas, &tc, 60, y, 500, 84, 14);
                            draw_rounded(&mut canvas, &tc, 60, y, 500, 84, 14, c);
                            draw_rounded(&mut canvas, &tc, 60, y + 12, 6, 60, 3, accent_c);
                            draw_text(&mut canvas, &fonts.regular, &b.text, 82, y + 16, fg_c);
                            y += 96;
                        }
                        _ => { y += 10; }
                    }
                }
            }
        }

        canvas.present();
    }
    Ok(())
}

fn make_rounded(tc: &TextureCreator<WindowContext>, w: i32, h: i32, rad: f32, c: Color) -> sdl3::render::Texture {
    const SS: i32 = 8;
    let (ww, hh) = (w * SS, h * SS);
    let mut surf = sdl3::surface::Surface::new(ww as u32, hh as u32, sdl3::pixels::PixelFormat::RGBA32).unwrap();
    let r2 = rad * SS as f32;
    surf.with_lock_mut(|buf| {
        let stride = ww as usize * 4;
        for yy in 0..hh {
            for xx in 0..ww {
                let qx = ((xx as f32 + 0.5 - ww as f32/2.0).abs()) - (ww as f32/2.0 - r2);
                let qy = ((yy as f32 + 0.5 - hh as f32/2.0).abs()) - (hh as f32/2.0 - r2);
                let ax = qx.max(0.0); let ay = qy.max(0.0);
                let dist = (ax*ax + ay*ay).sqrt() + qx.max(qy).min(0.0) - r2;
                let a = (c.a as f32 * (0.5 - dist).clamp(0.0, 1.0)) as u8;
                let idx = yy as usize * stride + xx as usize * 4;
                buf[idx] = c.r; buf[idx+1] = c.g; buf[idx+2] = c.b; buf[idx+3] = a;
            }
        }
    });
    tc.create_texture_from_surface(&surf).unwrap()
}

thread_local! {
    static CACHE: std::cell::RefCell<std::collections::HashMap<(i32,i32,i32,u8,u8,u8,u8), sdl3::render::Texture>> =
        std::cell::RefCell::new(std::collections::HashMap::new());
}

fn cached_rounded(tc: &TextureCreator<WindowContext>, w: i32, h: i32, rad: i32, c: Color) {
    let key = (w, h, rad, c.r, c.g, c.b, c.a);
    CACHE.with(|cache| {
        let mut m = cache.borrow_mut();
        if !m.contains_key(&key) {
            let t = make_rounded(tc, w, h, rad as f32, c);
            m.insert(key, t);
        }
    });
}

fn draw_rounded(c: &mut Canvas<Window>, tc: &TextureCreator<WindowContext>, x: i32, y: i32, w: i32, h: i32, rad: i32, col: Color) {
    cached_rounded(tc, w, h, rad, col);
    CACHE.with(|cache| {
        let m = cache.borrow();
        if let Some(t) = m.get(&(w, h, rad, col.r, col.g, col.b, col.a)) {
            c.copy(t, None, Rect::new(x, y, w as u32, h as u32)).ok();
        }
    });
}
fn draw_rounded_outline(c: &mut Canvas<Window>, tc: &TextureCreator<WindowContext>, x: i32, y: i32, w: i32, h: i32, rad: i32, col: Color) {
    cached_rounded(tc, w, h, rad, col);
    CACHE.with(|cache| {
        let m = cache.borrow();
        if let Some(t) = m.get(&(w, h, rad, col.r, col.g, col.b, col.a)) {
            c.copy(t, None, Rect::new(x, y, w as u32, h as u32)).ok();
        }
    });
}
fn draw_shadow(c: &mut Canvas<Window>, tc: &TextureCreator<WindowContext>, x: i32, y: i32, w: i32, h: i32, rad: i32) {
    for i in (1..=4).rev() {
        cached_rounded(tc, w + 2*i, h + 2*i, rad + i, Color::RGBA(0,0,0, (26 - i*5) as u8));
        CACHE.with(|cache| {
            let m = cache.borrow();
            let key = (w + 2*i, h + 2*i, rad + i, 0, 0, 0, (26 - i*5) as u8);
            if let Some(t) = m.get(&key) {
                c.copy(t, None, Rect::new(x - i, y - i + 4, (w + 2*i) as u32, (h + 2*i) as u32)).ok();
            }
        });
    }
}
fn draw_text(c: &mut Canvas<Window>, f: &ttf::Font, s: &str, x: i32, y: i32, col: Color) {
    if let Ok(surf) = f.render(s).blended(col) {
        let (w, h) = (surf.width(), surf.height());
        if let Ok(t) = c.texture_creator().create_texture_from_surface(&surf) {
            c.copy(&t, None, Rect::new(x, y, w as u32, h as u32)).ok();
        }
    }
}
#[allow(dead_code)]
fn sandbox_selftest() {
    let v = sandbox::abi_version();
    eprintln!("Landlock ABI version: {v}");
    if v >= 3 {
        match sandbox::Sandbox::new().allow_read("/usr").allow_read("/tmp").apply() {
            Ok(_) => eprintln!("sandbox applied ok"),
            Err(e) => eprintln!("sandbox error: {e}"),
        }
    }
}
