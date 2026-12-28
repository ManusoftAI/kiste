//! A click into our window must not take the cursor out of the text somebody is writing. On a Mac only a panel can do that:
//! it takes the click and leaves the program in front that was there. The keyboard is ours as long as the user has turned to
//! the Kiste, through its symbol in the Dock or the menu bar, or because a field for text was clicked, see `typing` in main.rs.

#[cfg(not(target_os = "macos"))]
pub fn leaves_the_cursor(_: &tauri::WebviewWindow) {}

#[cfg(target_os = "macos")]
pub use mac::leaves_the_cursor;

#[cfg(target_os = "macos")]
mod mac {
    use objc2::runtime::{AnyClass, AnyObject};
    use objc2::{ClassType, MainThreadOnly, define_class, msg_send, sel};
    use objc2_app_kit::{NSApplication, NSPanel, NSWindowStyleMask};

    define_class!(
        #[unsafe(super(NSPanel))]
        #[thread_kind = MainThreadOnly]
        #[name = "KistePanel"]
        struct Panel;

        impl Panel {
            #[unsafe(method(canBecomeKeyWindow))]
            fn can_become_key(&self) -> bool {
                NSApplication::sharedApplication(self.mtm()).isActive()
            }

            #[unsafe(method(canBecomeMainWindow))]
            fn can_become_main(&self) -> bool {
                NSApplication::sharedApplication(self.mtm()).isActive()
            }
        }
    );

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
    }
}
