//! Windows: a window that is never activated by a click. Whoever comes through the taskbar or the symbol beside the clock activates it all the same.
//! And one without the frame of the system: the page draws its two buttons, so that the rest can be where it is on a Mac.
use crate::paste::{before, in_front, ours};
use std::sync::Mutex;
use std::sync::atomic::{AtomicBool, AtomicIsize, Ordering::Relaxed};
use windows::Win32::Foundation::{HWND, POINT, RECT};
use windows::Win32::Graphics::Dwm::{DWMWA_BORDER_COLOR, DWMWA_WINDOW_CORNER_PREFERENCE, DWMWCP_ROUND, DwmSetWindowAttribute};
use windows::Win32::UI::WindowsAndMessaging::{
    GWL_EXSTYLE, GetCursorPos, GetWindowLongPtrW, GetWindowRect, HWND_NOTOPMOST, HWND_TOPMOST, SWP_NOACTIVATE, SWP_NOMOVE, SWP_NOSIZE, SWP_NOZORDER, SetForegroundWindow, SetWindowLongPtrW,
    SetWindowPos, WS_EX_APPWINDOW, WS_EX_NOACTIVATE, WS_EX_TOPMOST,
};

/// It lives as long as the app: closing only hides it.
static WINDOW: AtomicIsize = AtomicIsize::new(0);
/// The keys are only borrowed from another program, for a field in our window.
static BORROWED: AtomicBool = AtomicBool::new(false);
/// Where in the window the mouse has taken hold of it.
static GRIP: Mutex<(i32, i32)> = Mutex::new((0, 0));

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
        let (round, grey) = (DWMWCP_ROUND, 0x0033_3333_u32); // a thin line, or it is lost in front of something black
        // Since Windows 11. Before that, and in a virtual machine, the corners are square, and that is all
        let _ = DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, (&raw const round).cast(), 4);
        let _ = DwmSetWindowAttribute(window, DWMWA_BORDER_COLOR, (&raw const grey).cast(), 4);
    }
}

/// In front of the others, without the keys. A window that refuses them would stay behind the others, also after a click.
pub fn to_the_front() {
    if let Some(window) = window() {
        raise(window);
    }
}

fn raise(window: HWND) {
    if unsafe { GetWindowLongPtrW(window, GWL_EXSTYLE) } & WS_EX_TOPMOST.0 as isize != 0 {
        return; // it always is, and has to stay so
    }
    // The system lets only the program in front put a window on top. Above all and back again is the way for the others
    for place in [HWND_TOPMOST, HWND_NOTOPMOST] {
        let _ = unsafe { SetWindowPos(window, Some(place), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) };
    }
}

/// By hand: if the window library asks the system to do it, a short click is enough, and it waits for the end of a move that never
/// began. From then on the window stayed where it was until the app was started again.
pub fn drag(_: &tauri::WebviewWindow, begins: bool) {
    let mut mouse = POINT::default();
    if let (Some(window), Ok(())) = (window(), unsafe { GetCursorPos(&mut mouse) }) {
        moved(window, mouse, begins);
    }
}

fn moved(window: HWND, mouse: POINT, begins: bool) {
    let mut at = RECT::default();
    if unsafe { GetWindowRect(window, &mut at) }.is_err() {
        return;
    }
    let mut grip = GRIP.lock().unwrap_or_else(|e| e.into_inner());
    if begins {
        *grip = (mouse.x - at.left, mouse.y - at.top);
    } else {
        let _ = unsafe { SetWindowPos(window, None, mouse.x - grip.0, mouse.y - grip.1, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER) };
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
        let _ = unsafe { SetForegroundWindow(HWND(id as *mut _)) };
        raise(window); // or it would now be behind the other one
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use windows::Win32::UI::WindowsAndMessaging::{CreateWindowExW, DestroyWindow, GW_HWNDPREV, GetWindow, HWND_TOP, WINDOW_EX_STYLE, WS_POPUP, WS_VISIBLE};
    use windows::core::w;

    #[test]
    fn it_follows_the_mouse_also_after_a_click_that_moved_nothing() {
        unsafe {
            let window = CreateWindowExW(WS_EX_NOACTIVATE, w!("STATIC"), None, WS_POPUP, 100, 100, 240, 240, None, None, None, None).unwrap();
            let place = || {
                let mut at = RECT::default();
                GetWindowRect(window, &mut at).unwrap();
                (at.left, at.top, at.right - at.left)
            };
            let mouse = |x, y| POINT { x, y };
            moved(window, mouse(150, 110), true); // let go at once
            moved(window, mouse(160, 120), true); // and taken again
            moved(window, mouse(200, 90), false);
            assert_eq!(place(), (140, 70, 240));
            moved(window, mouse(-300, 500), false); // onto another screen
            assert_eq!(place(), (-360, 480, 240));
            DestroyWindow(window).unwrap();
        }
    }

    #[test]
    fn it_comes_to_the_front_and_only_stays_there_if_it_should() {
        unsafe {
            let new = |style| CreateWindowExW(style, w!("STATIC"), None, WS_POPUP | WS_VISIBLE, 100, 100, 240, 240, None, None, None, None).unwrap();
            let (ours, other) = (new(WS_EX_NOACTIVATE), new(WINDOW_EX_STYLE(0)));
            let top = || GetWindowLongPtrW(ours, GWL_EXSTYLE) & WS_EX_TOPMOST.0 as isize != 0;
            let in_front_of = |one: HWND, two: HWND| {
                let mut above = GetWindow(two, GW_HWNDPREV);
                while let Ok(window) = above {
                    if window == one {
                        return true;
                    }
                    above = GetWindow(window, GW_HWNDPREV);
                }
                false
            };
            SetWindowPos(other, Some(HWND_TOP), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE).unwrap();
            assert!(in_front_of(other, ours));
            raise(ours);
            assert!(in_front_of(ours, other) && !top());
            SetWindowPos(ours, Some(HWND_TOPMOST), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE).unwrap();
            raise(ours);
            assert!(top(), "the setting still counts");
            DestroyWindow(ours).unwrap();
            DestroyWindow(other).unwrap();
        }
    }
}
