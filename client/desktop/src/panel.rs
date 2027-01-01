//! A click into our window must not take the cursor out of the text somebody is writing. On a Mac only a panel can do that:
//! it takes the click and leaves the program in front that was there. But then nobody sees where the keys go, so it has them only
//! while the Kiste is in front (through its symbol in the Dock or the menu bar), or while a field for text in it is used.

#[cfg(not(any(target_os = "macos", windows)))]
mod other {
    pub fn leaves_the_cursor(_: &tauri::WebviewWindow) {}
    pub fn take_the_keys() {}
    pub fn give_them_back() {}
    pub fn has_lost_them() {}
    pub fn to_the_front() {}
    pub fn drag(window: &tauri::WebviewWindow, begins: bool) {
        if !begins {
            let _ = window.start_dragging();
        }
    }
}

#[cfg(not(any(target_os = "macos", windows)))]
pub use other::*;

#[cfg(windows)]
#[path = "panel_windows.rs"]
mod win;
#[cfg(windows)]
pub use win::*;

#[cfg(target_os = "macos")]
pub use mac::*;

#[cfg(target_os = "macos")]
mod mac {
    use objc2::runtime::{AnyClass, AnyObject};
    use objc2::{ClassType, MainThreadOnly, define_class, msg_send, sel};
    use objc2_app_kit::{NSEvent, NSPanel, NSWindowStyleMask};
    use objc2_foundation::NSPoint;
    use std::sync::Mutex;
    use std::sync::atomic::{AtomicBool, AtomicPtr, Ordering::Relaxed};
    use std::sync::mpsc::channel;
    use std::time::Duration;

    /// Not "is the app active": asked during a click the system says yes, and the window had the keys without being in front.
    static WANTED: AtomicBool = AtomicBool::new(false);
    /// It lives as long as the app: closing only hides it.
    static WINDOW: AtomicPtr<AnyObject> = AtomicPtr::new(std::ptr::null_mut());

    /// Where in the window the mouse has taken hold of it.
    static GRIP: Mutex<(f64, f64)> = Mutex::new((0.0, 0.0));

    fn may_have_the_keys() -> bool {
        WANTED.load(Relaxed) || crate::paste::we_are_in_front()
    }

    define_class!(
        #[unsafe(super(NSPanel))]
        #[thread_kind = MainThreadOnly]
        #[name = "KistePanel"]
        struct Panel;

        impl Panel {
            #[unsafe(method(canBecomeKeyWindow))]
            fn can_become_key(&self) -> bool {
                may_have_the_keys()
            }

            #[unsafe(method(canBecomeMainWindow))]
            fn can_become_main(&self) -> bool {
                may_have_the_keys()
            }
        }
    );

    /// On the main thread. By hand: the system drags a window only for the program in front, and a click on this one does not bring it there.
    pub fn drag(_: &tauri::WebviewWindow, begins: bool) {
        let window = WINDOW.load(Relaxed);
        if window.is_null() {
            return;
        }
        let panel = unsafe { &*window.cast::<Panel>() };
        let (mouse, mut grip) = (NSEvent::mouseLocation(), GRIP.lock().unwrap_or_else(|e| e.into_inner()));
        if begins {
            let at = panel.frame().origin;
            *grip = (mouse.x - at.x, mouse.y - at.y);
        } else {
            panel.setFrameOrigin(NSPoint::new(mouse.x - grip.0, mouse.y - grip.1));
        }
    }

    pub fn take_the_keys() {
        WANTED.store(true, Relaxed);
    }

    pub fn has_lost_them() {
        WANTED.store(false, Relaxed);
    }

    /// The system does it with every click.
    pub fn to_the_front() {}

    /// To the program in front, if that is not us. On the main thread. True: we had them.
    pub fn give_them_back() -> bool {
        WANTED.store(false, Relaxed);
        let window = WINDOW.load(Relaxed);
        if window.is_null() || crate::paste::we_are_in_front() {
            return false;
        }
        let panel = unsafe { &*window.cast::<Panel>() };
        let had = panel.isKeyWindow();
        if had {
            panel.orderOut(None); // there is no other way to let go of them
            panel.orderFrontRegardless();
        }
        had
    }

    /// The same from another thread, before keys are sent to the program in front.
    pub fn surely_give_them_back(handle: &tauri::AppHandle) {
        let (tx, rx) = channel();
        let _ = handle.run_on_main_thread(move || {
            let _ = tx.send(give_them_back());
        });
        if rx.recv_timeout(Duration::from_secs(1)).unwrap_or(false) {
            eprintln!("dictation: the window of the Kiste had the keys");
            std::thread::sleep(Duration::from_millis(100));
        }
    }

    /// On the main thread. Tauri makes ordinary windows only, so this one changes its class. If the sizes do not fit, it stays as it is.
    pub fn leaves_the_cursor(window: &tauri::WebviewWindow) {
        let Ok(window) = window.ns_window() else { return };
        let (object, class): (*mut AnyObject, &AnyClass) = (window.cast(), Panel::class());
        unsafe {
            if class.instance_size() > (*object).class().instance_size() {
                return eprintln!("window: cannot become a panel");
            }
            objc2::ffi::object_setClass(object, class);
            let panel = &*object.cast::<Panel>();
            panel.setStyleMask(panel.styleMask() | NSWindowStyleMask::NonactivatingPanel);
            panel.setHidesOnDeactivate(false);
            // The mask is only read when a window is made. This is what it does then
            let prevents = sel!(_setPreventsActivation:);
            let knows: bool = msg_send![object, respondsToSelector: prevents];
            if knows {
                let _: () = msg_send![object, _setPreventsActivation: true];
            }
        }
        WINDOW.store(object, Relaxed);
    }
}
