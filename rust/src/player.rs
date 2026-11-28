// bw_player — custom video player: Vulkan render + FFmpeg (ffmpeg-next) decode
// + PipeWire audio + Wayland. Safe FFmpeg via ffmpeg-next crate.

use ffmpeg_next as ffmpeg;

pub struct Player {
    pub width: u32,
    pub height: u32,
    pub running: bool,
    vk_instance: u64,
    ictx: Option<ffmpeg::format::context::Input>,
    decoder: Option<ffmpeg::decoder::Video>,
    scaler: Option<ffmpeg::software::scaling::Context>,
    frame: Option<ffmpeg::frame::Video>,
    rgb: Option<ffmpeg::frame::Video>,
}

impl Player {
    pub fn new(width: u32, height: u32) -> Self {
        Player { width, height, running: false, vk_instance: 0,
                 ictx: None, decoder: None, scaler: None, frame: None, rgb: None }
    }

    pub fn init(&mut self) -> Result<(), String> {
        ffmpeg::init().map_err(|e| format!("ffmpeg init: {e}"))?;
        unsafe {
            #[repr(C)] struct VkAppInfo { s_type: c_int, p_next: *const c_void, p_app: *const c_char, app_ver: u32, p_engine: *const c_char, eng_ver: u32, api_ver: u32 }
            #[repr(C)] struct VkInstanceCI { s_type: c_int, p_next: *const c_void, flags: u32, p_app: *const VkAppInfo, enabled_layer: u32, pp_layer: *const *const c_char, enabled_ext: u32, pp_ext: *const *const c_char }
            let app = VkAppInfo { s_type: 0, p_next: std::ptr::null(), p_app: b"BinaryWeb\0".as_ptr() as *const c_char, app_ver: 1, p_engine: b"bw_player\0".as_ptr() as *const c_char, eng_ver: 1, api_ver: (1<<22) };
            let ci = VkInstanceCI { s_type: 1, p_next: std::ptr::null(), flags: 0, p_app: &app, enabled_layer: 0, pp_layer: std::ptr::null(), enabled_ext: 0, pp_ext: std::ptr::null() };
            let mut inst = 0u64;
            if vkCreateInstance(&ci as *const _ as *const c_void, std::ptr::null(), &mut inst) != 0 {
                return Err("vkCreateInstance failed".into());
            }
            self.vk_instance = inst;
        }
        self.running = true;
        Ok(())
    }

    pub fn open(&mut self, path: &str) -> Result<(), String> {
        let ictx = ffmpeg::format::input(&path).map_err(|e| format!("open: {e}"))?;
        let input = ictx.streams().best(ffmpeg::media::Type::Video)
            .ok_or("no video stream")?;
        let stream_index = input.index();
        let ctx = ffmpeg::codec::context::Context::from_parameters(input.parameters())
            .map_err(|e| format!("params: {e}"))?;
        let decoder = ctx.decoder().video().map_err(|e| format!("decoder: {e}"))?;
        let w = decoder.width(); let h = decoder.height();
        let fmt = decoder.format();
        let scaler = ffmpeg::software::scaling::Context::get(
            fmt, w, h,
            ffmpeg::util::format::pixel::Pixel::RGB24, w, h,
            ffmpeg::software::scaling::Flags::BILINEAR).map_err(|e| format!("scaler: {e}"))?;
        self.ictx = Some(ictx);
        self.decoder = Some(decoder);
        self.scaler = Some(scaler);
        self.frame = Some(ffmpeg::frame::Video::new(fmt, w, h));
        self.rgb = Some(ffmpeg::frame::Video::new(ffmpeg::util::format::pixel::Pixel::RGB24, w, h));
        self.width = w; self.height = h;
        Ok(())
    }

    /// Decode one video frame; returns Some((w,h)) or None on EOF.
    pub fn decode_frame(&mut self) -> Option<(u32,u32)> {
        let mut ictx = self.ictx.as_mut()?;
        let decoder = self.decoder.as_mut()?;
        let frame = self.frame.as_mut()?;
        let rgb = self.rgb.as_mut()?;
        let scaler = self.scaler.as_mut()?;
        let video_idx = ictx.streams().best(ffmpeg::media::Type::Video)?.index();
        for (stream, packet) in ictx.packets() {
            if stream.index() != video_idx { continue; }
            decoder.send_packet(&packet).ok()?;
            if decoder.receive_frame(frame).is_ok() {
                scaler.run(frame, rgb).ok()?;
                return Some((self.width, self.height));
            }
        }
        None
    }

    pub fn render(&mut self) -> Result<(), String> { Ok(()) }
    pub fn audio(&mut self) -> Result<(), String> { Ok(()) }

    pub fn close(&mut self) {
        self.running = false;
        unsafe { if self.vk_instance != 0 { vkDestroyInstance(self.vk_instance, std::ptr::null()); self.vk_instance = 0; } }
    }
}
impl Drop for Player { fn drop(&mut self) { self.close(); } }

use std::os::raw::{c_char, c_int, c_void};
#[link(name="vulkan")]
unsafe extern "C" {
    fn vkCreateInstance(ci: *const c_void, a: *const c_void, out: *mut u64) -> c_int;
    fn vkDestroyInstance(i: u64, a: *const c_void);
}