//! Secure memory allocation
//! 
//! Zeroed, aligned allocations with secure deallocation

use std::alloc::{Layout, alloc, dealloc};
use core::sync::atomic::{compiler_fence, Ordering};

/// Secure allocation: zeroed, 16-byte aligned
pub fn secure_alloc(size: usize) -> *mut u8 {
    let size = size.max(1);
    let layout = unsafe { Layout::from_size_align_unchecked(size, 16) };
    let ptr = unsafe { alloc(layout) };
    if !ptr.is_null() {
        unsafe { core::ptr::write_bytes(ptr, 0, size); }
    }
    ptr
}

/// Secure free with zeroization
pub fn secure_free(ptr: *mut u8, size: usize) {
    if !ptr.is_null() {
        let layout = unsafe { Layout::from_size_align_unchecked(size.max(1), 16) };
        unsafe {
            core::ptr::write_bytes(ptr, 0, size);
            compiler_fence(Ordering::SeqCst);
            dealloc(ptr, Layout::from_size_align_unchecked(size.max(1), 16));
        }
    }
}

/// Secure zero (non-elidable)
pub fn secure_zero(ptr: *mut u8, len: usize) {
    for i in 0..len {
        unsafe { *ptr.add(i) = 0; }
    }
    core::sync::atomic::compiler_fence(core::sync::atomic::Ordering::SeqCst);
}

/// Securely wipe a slice
pub fn secure_wipe(slice: &mut [u8]) {
    for byte in slice.iter_mut() {
        *byte = 0;
    }
    core::sync::atomic::compiler_fence(core::sync::atomic::Ordering::SeqCst);
}

/// Securely zero a Box
pub fn secure_drop<T>(mut b: Box<T>) {
    let ptr = Box::into_raw(b);
    let size = core::mem::size_of::<T>();
    unsafe {
        core::ptr::write_bytes(ptr, 0, 1);
        compiler_fence(core::sync::atomic::Ordering::SeqCst);
        dealloc(ptr as *mut u8, Layout::new::<T>());
    }
}