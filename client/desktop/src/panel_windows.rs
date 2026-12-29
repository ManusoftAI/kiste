//! Windows: a window that is never activated by a click. Whoever comes through the taskbar or the symbol beside the clock activates it all the same.
//! And one without the frame of the system: the page draws its two buttons, so that the rest can be where it is on a Mac.
use crate::paste::{before, in_front, ours};
use std::sync::atomic::{AtomicBool, AtomicIsize, Ordering::Relaxed};
use windows::Win32::Foundation::{HWND, LPARAM, LRESULT, RECT, WPARAM};
use windows::Win32::Graphics::Dwm::{DWMWA_BORDER_COLOR, DWMWA_WINDOW_CORNER_PREFERENCE, DWMWCP_ROUND, DwmSetWindowAttribute};
use windows::Win32::UI::Shell::{DefSubclassProc, SetWindowSubclass};
use windows::Win32::UI::WindowsAndMessaging::{
    GWL_EXSTYLE, GetWindowLongPtrW, HWND_TOP, SWP_NOACTIVATE, SWP_NOMOVE, SWP_NOSIZE, SWP_NOZORDER, SetForegroundWindow, SetWindowLongPtrW, SetWindowPos, WM_MOVING, WS_EX_APPWINDOW,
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
    unsafe {
        let _ = SetWindowSubclass(window, Some(moves_at_once), 1, 0);
        let (round, grey) = (DWMWCP_ROUND, 0x0033_3333_u32); // a thin line, or it is lost in front of something black
        // Since Windows 11. Before that, and in a virtual machine, the corners are square, and that is all
        let _ = DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, (&raw const round).cast(), 4);
        let _ = DwmSetWindowAttribute(window, DWMWA_BORDER_COLOR, (&raw const grey).cast(), 4);
    }
}

/// Windows does the rest until the mouse is let go.
pub fn drag(window: &tauri::WebviewWindow, begins: bool) {
    if !begins {
        let _ = window.start_dragging();
    }
}

/// While it is dragged, Windows shows a window that is not active only at its new place when the mouse is let go.
unsafe extern "system" fn moves_at_once(window: HWND, message: u32, w: WPARAM, l: LPARAM, _: usize, _: usize) -> LRESULT {
    unsafe {
        if message == WM_MOVING {
            let to = *(l.0 as *const RECT);
            let _ = SetWindowPos(window, None, to.left, to.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
        }
        DefSubclassProc(window, message, w, l)
    }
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
