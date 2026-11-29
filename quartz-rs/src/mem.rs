//! In-process memory primitives.
//!
//! Internal = same address space as the game, so reads are plain pointer
//! dereferences instead of `ReadProcessMemory`. The catch: a bad pointer here
//! **access-violates and crashes the game** (external RPM merely returned
//! `false`). Every read is guarded by `VirtualQuery`, cached per-frame in a
//! thread-local 32-entry region table so hot entity/transform loops don't pay
//! repeated `VirtualQuery` syscalls. Call [`begin_frame`] once at frame start.

use std::cell::RefCell;
use std::ffi::c_void;
use windows_sys::Win32::System::LibraryLoader::GetModuleHandleW;
use windows_sys::Win32::System::Memory::{
    VirtualQuery, MEMORY_BASIC_INFORMATION, MEM_COMMIT, PAGE_EXECUTE_READ, PAGE_EXECUTE_READWRITE,
    PAGE_EXECUTE_WRITECOPY, PAGE_GUARD, PAGE_READONLY, PAGE_READWRITE, PAGE_WRITECOPY,
};

const REGION_CACHE_CAP: usize = 32;

struct RegionCache {
    entries: [(usize, usize); REGION_CACHE_CAP],
    len: usize,
    next_evict: usize,
}

impl RegionCache {
    const fn new() -> Self {
        Self {
            entries: [(0, 0); REGION_CACHE_CAP],
            len: 0,
            next_evict: 0,
        }
    }

    #[inline]
    fn contains(&self, addr: usize, end: usize) -> bool {
        for &(base, reg_end) in &self.entries[..self.len] {
            if addr >= base && end <= reg_end {
                return true;
            }
        }
        false
    }

    #[inline]
    fn insert(&mut self, base: usize, end: usize) {
        if self.len < REGION_CACHE_CAP {
            self.entries[self.len] = (base, end);
            self.len += 1;
        } else {
            self.entries[self.next_evict] = (base, end);
            self.next_evict = (self.next_evict + 1) % REGION_CACHE_CAP;
        }
    }

    #[inline]
    fn clear(&mut self) {
        self.len = 0;
        self.next_evict = 0;
    }
}

thread_local! {
    static REGION_CACHE: RefCell<RegionCache> = const { RefCell::new(RegionCache::new()) };
}

/// Clear the per-frame readable-region cache so stale/freed pages are never retained across frames.
#[inline]
pub fn begin_frame() {
    REGION_CACHE.with(|c| c.borrow_mut().clear());
}

#[inline]
fn wide(s: &str) -> Vec<u16> {
    s.encode_utf16().chain(std::iter::once(0)).collect()
}

/// Base address of a loaded module in *this* process, or `None`.
pub fn module_base(name: &str) -> Option<usize> {
    let w = wide(name);
    // SAFETY: `w` is a valid null-terminated UTF-16 buffer.
    let h = unsafe { GetModuleHandleW(w.as_ptr()) };
    if h.is_null() {
        None
    } else {
        Some(h as usize)
    }
}

const READABLE: u32 = PAGE_READONLY
    | PAGE_READWRITE
    | PAGE_WRITECOPY
    | PAGE_EXECUTE_READ
    | PAGE_EXECUTE_READWRITE
    | PAGE_EXECUTE_WRITECOPY;

/// True if `[addr, addr+len)` lies in a single committed, readable page range.
pub fn is_readable(addr: usize, len: usize) -> bool {
    if addr < 0x10000 || len == 0 {
        return false;
    }
    let Some(end) = addr.checked_add(len) else {
        return false;
    };

    if REGION_CACHE.with(|c| c.borrow().contains(addr, end)) {
        return true;
    }

    let mut mbi: MEMORY_BASIC_INFORMATION = unsafe { std::mem::zeroed() };
    // SAFETY: writing into a stack MBI of the correct size.
    let got = unsafe {
        VirtualQuery(
            addr as *const c_void,
            &mut mbi,
            std::mem::size_of::<MEMORY_BASIC_INFORMATION>(),
        )
    };
    if got == 0 {
        return false;
    }
    if mbi.State != MEM_COMMIT {
        return false;
    }
    if mbi.Protect & PAGE_GUARD != 0 || mbi.Protect & READABLE == 0 {
        return false;
    }
    // Ensure the whole span fits inside this region (conservative: a read that
    // straddles into the next region is rejected rather than risking an AV).
    let region_base = mbi.BaseAddress as usize;
    let region_end = region_base.saturating_add(mbi.RegionSize);
    REGION_CACHE.with(|c| c.borrow_mut().insert(region_base, region_end));
    end <= region_end
}

/// Read a trivially-copyable value at `addr`, or `None` if the span isn't safely
/// readable. Uses an unaligned read since game structs aren't aligned to `T`.
#[inline]
pub fn read<T: Copy>(addr: usize) -> Option<T> {
    if !is_readable(addr, std::mem::size_of::<T>()) {
        return None;
    }
    // SAFETY: guarded by is_readable just above.
    Some(unsafe { (addr as *const T).read_unaligned() })
}

/// Read a value, falling back to `T::default()` on failure (mirrors `readVal`).
#[inline]
pub fn read_or<T: Copy>(addr: usize, fallback: T) -> T {
    read::<T>(addr).unwrap_or(fallback)
}

/// Read a pointer-sized value (0 on failure).
#[inline]
pub fn read_ptr(addr: usize) -> usize {
    read::<usize>(addr).unwrap_or(0)
}

/// Fill `buf` from `addr`; returns false (and leaves `buf` untouched) on failure.
pub fn read_bytes(addr: usize, buf: &mut [u8]) -> bool {
    if buf.is_empty() || !is_readable(addr, buf.len()) {
        return false;
    }
    // SAFETY: guarded by is_readable; byte copy, no alignment concerns.
    unsafe {
        std::ptr::copy_nonoverlapping(addr as *const u8, buf.as_mut_ptr(), buf.len());
    }
    true
}

/// Read a fixed-size POD array (e.g. the 16-float view-proj matrix).
pub fn read_array<const N: usize, T: Copy + Default>(addr: usize) -> Option<[T; N]> {
    let mut out = [T::default(); N];
    let byte_len = N * std::mem::size_of::<T>();
    if !is_readable(addr, byte_len) {
        return None;
    }
    // SAFETY: guarded; copying byte_len bytes into an [T; N] of exactly that size.
    unsafe {
        std::ptr::copy_nonoverlapping(addr as *const u8, out.as_mut_ptr() as *mut u8, byte_len);
    }
    Some(out)
}

/// Read a NUL-terminated ASCII/UTF-8 C string (bounded by `max`).
pub fn read_cstr(addr: usize, max: usize) -> String {
    if addr < 0x10000 || max == 0 {
        return String::new();
    }
    // Best-effort: shrink the span until a readable prefix is found (strings near
    // a page boundary still yield their readable head).
    let mut n = max;
    while n > 0 && !is_readable(addr, n) {
        n /= 2;
    }
    if n == 0 {
        return String::new();
    }
    if n <= 128 {
        let mut buf = [0u8; 128];
        // SAFETY: `is_readable(addr, n)` succeeded above and `n <= 128`.
        unsafe {
            std::ptr::copy_nonoverlapping(addr as *const u8, buf.as_mut_ptr(), n);
        }
        let slice = &buf[..n];
        let len = slice.iter().position(|&b| b == 0).unwrap_or(slice.len());
        return String::from_utf8_lossy(&slice[..len]).into_owned();
    }
    let mut buf = vec![0u8; n];
    // SAFETY: `is_readable(addr, n)` succeeded above.
    unsafe {
        std::ptr::copy_nonoverlapping(addr as *const u8, buf.as_mut_ptr(), n);
    }
    let len = buf.iter().position(|&b| b == 0).unwrap_or(buf.len());
    String::from_utf8_lossy(&buf[..len]).into_owned()
}

/// Read a managed `System.String` (len @ +0x10, UTF-16 chars @ +0x14).
pub fn read_mono_string(str_obj: usize) -> String {
    if str_obj < 0x10000 {
        return String::new();
    }
    let len = match read::<i32>(str_obj + 0x10) {
        Some(l) if l > 0 && l <= 128 => l as usize,
        _ => return String::new(),
    };
    let mut units = [0u16; 128];
    let byte_len = len * 2;
    if !is_readable(str_obj + 0x14, byte_len) {
        return String::new();
    }
    // SAFETY: `is_readable(str_obj + 0x14, byte_len)` succeeded and `len <= 128`.
    unsafe {
        std::ptr::copy_nonoverlapping((str_obj + 0x14) as *const u8, units.as_mut_ptr() as *mut u8, byte_len);
    }
    String::from_utf16_lossy(&units[..len])
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn is_readable_rejects_null_and_low_addresses() {
        begin_frame();
        assert!(!is_readable(0, 4));
        assert!(!is_readable(0x100, 8));
        assert!(!is_readable(0x10000, 0));
    }

    #[test]
    fn is_readable_and_cache_work_for_live_memory() {
        begin_frame();
        let val: u64 = 0x1234_5678_9ABC_DEF0;
        let addr = (&val as *const u64) as usize;
        assert!(is_readable(addr, std::mem::size_of::<u64>()));
        // Second check hits the thread-local cache.
        assert!(is_readable(addr, std::mem::size_of::<u64>()));
        assert_eq!(read::<u64>(addr), Some(val));

        // After resetting the frame cache, reads still validate properly.
        begin_frame();
        assert_eq!(read::<u64>(addr), Some(val));
    }

    #[test]
    fn read_cstr_reads_stack_and_heap_strings() {
        begin_frame();
        let bytes = b"ModArenaShooter\0extra";
        let s = read_cstr(bytes.as_ptr() as usize, 64);
        assert_eq!(s, "ModArenaShooter");

        let long_bytes = vec![b'A'; 200];
        let s2 = read_cstr(long_bytes.as_ptr() as usize, 160);
        assert_eq!(s2.len(), 160);
    }
}
