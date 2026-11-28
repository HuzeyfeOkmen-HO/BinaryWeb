// mpv_child — spawn mpv as a borderless window over the video area.
use std::process::{Child, Command};

pub struct MpvEmbed { pub child: Child }

impl MpvEmbed {
    pub fn new(x: i32, y: i32, w: u32, h: u32, path: &str) -> Option<MpvEmbed> {
        let geo = format!("{},{},{},{}", x, y, w, h);
        let child = Command::new("mpv")
            .arg("--no-border").arg("--force-window=yes")
            .arg("--geometry").arg(geo)
            .arg(path).spawn().ok()?;
        Some(MpvEmbed { child })
    }
}
impl Drop for MpvEmbed { fn drop(&mut self) { let _ = self.child.kill(); } }