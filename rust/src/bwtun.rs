// bwtun — independent L4 over a TUN interface (no TCP/UDP/raw IP).
use std::ffi::CString;

#[repr(C)] struct IfReq { name: [u8;16], flags: u16, _pad: [u8;22] }

const IFF_TUN: i16 = 0x0001;
const IFF_NO_PI: i16 = 0x1000;
const TUNSETIFF: u64 = 0x400454ca;

pub struct Tun { fd: i32, pub name: String }

impl Tun {
    pub fn new(name: &str) -> Option<Tun> {
        unsafe {
            let path = CString::new("/dev/net/tun").unwrap();
            let fd = libc::open(path.as_ptr(), libc::O_RDWR);
            if fd < 0 { return None; }
            let mut req = IfReq { name: [0;16], flags: (IFF_TUN | IFF_NO_PI) as u16, _pad: [0;22] };
            for (i,b) in name.bytes().enumerate().take(15) { req.name[i] = b; }
            if libc::ioctl(fd, TUNSETIFF, &req as *const _ as *mut std::ffi::c_void) < 0 { libc::close(fd); return None; }
            let n = req.name.iter().position(|&c| c==0).unwrap_or(16);
            Some(Tun { fd, name: String::from_utf8_lossy(&req.name[..n]).to_string() })
        }
    }
    pub fn read(&self, buf: &mut [u8]) -> isize { unsafe { libc::read(self.fd, buf.as_mut_ptr() as *mut _, buf.len()) } }
    pub fn write(&self, buf: &[u8]) -> isize { unsafe { libc::write(self.fd, buf.as_ptr() as *const _, buf.len()) } }
}
impl Drop for Tun { fn drop(&mut self) { unsafe { libc::close(self.fd); } } }