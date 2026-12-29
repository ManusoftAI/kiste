//! Windows: a window that is never activated by a click. Whoever comes through the taskbar or the symbol beside the clock activates it all the same.
use crate::paste::{before, in_front, ours};
use std::sync::atomic::{AtomicBool, AtomicIsize, Ordering::Relaxed};
use windows::Win32::Foundation::HWND;
use windows::Win32::UI::WindowsAndMessaging::{
    GWL_EXSTYLE, GetWindowLongPtrW, HWND_TOP, SWP_NOACTIVATE, SWP_NOMOVE, SWP_NOSIZE, SetForegroundWindow, SetWindowLongPtrW, SetWindowPos, WS_EX_APPWINDOW,
    WS_EX_NOACTIVATE,
};

/// It lives as long as the app: closing only hides it.
static WINDOW: AtomicIsize = AtomicIsize::new(0);
/// The keys are only borrowed from another program, for a field in our window.
static BORROWED: AtomicBool = AtomicBool::new(false);

fn window() -> Option<HWND> {
    Some(WINDOW.load(Relaxed)).filter(|id| *id != 0).map(|id| HWND(id as *mut _))
}

fn refuse_clicks(refuse: bool) {
    let Some(window) = window() else { return };
    unsafe {
        let style = GetWindowLongPtrW(window, GWL_EXSTYLE);
        let no = WS_EX_NOACTIVATE.0 as isize;
        // Such a window would have no place in the taskbar, unless it asks for one
        SetWindowLongPtrW(window, GWL_EXSTYLE, if refuse { style | no | WS_EX_APPWINDOW.0 as isize } else { style & !no });
    }
}

pub fn leaves_the_cursor(window: &tauri::WebviewWindow) {
    let Ok(window) = window.hwnd() else { return };
    WINDOW.store(window.0 as isize, Relaxed);
    refuse_clicks(true);
}

/// The caller then brings the window to the front.
pub fn take_the_keys() {
    BORROWED.store(!ours(in_front()), Relaxed);
    refuse_clicks(false);
}

pub fn has_lost_them() {
    BORROWED.store(false, Relaxed);
    refuse_clicks(true);
}

pub fn give_them_back() {
    refuse_clicks(true);
    if !BORROWED.swap(false, Relaxed) || !ours(in_front()) {
        return;
    }
    if let (Some(id), Some(window)) = (before(), window()) {
        unsafe {
            let _ = SetForegroundWindow(HWND(id as *mut _));
            let _ = SetWindowPos(window, Some(HWND_TOP), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); // or it would now be behind the other one
        }
    }
}
