//! Puts dictated text where the cursor stands, in whatever program that is: through the clipboard and the keys for "paste", which
//! every program understands. What was in the clipboard before comes back.
//! Other systems than the Mac: not yet.

#[cfg(not(target_os = "macos"))]
pub use Nowhere as Paste;

#[cfg(target_os = "macos")]
pub use mac::{Paste, go_back, watch};

#[cfg(not(target_os = "macos"))]
pub struct Nowhere;

#[cfg(not(target_os = "macos"))]
pub fn watch(_: tauri::AppHandle) {}

#[cfg(not(target_os = "macos"))]
pub fn go_back() {}

#[cfg(not(target_os = "macos"))]
impl kiste_core::Cursor for Nowhere {
    fn here(&self) -> Result<i64, &'static str> {
        Err("system")
    }
    fn write(&self, _: &str, _: Option<i64>) -> bool {
        false
    }
}

#[cfg(target_os = "macos")]
mod mac {
    use kiste_core::Cursor;
    use block2::RcBlock;
    use objc2::MainThreadMarker;
    use objc2::rc::{Retained, autoreleasepool};
    use objc2::runtime::ProtocolObject;
    use objc2_app_kit::{
        NSApplication, NSApplicationActivationOptions, NSPasteboard, NSPasteboardContentsOptions, NSPasteboardItem, NSPasteboardTypeString,
        NSPasteboardWriting, NSRunningApplication, NSWorkspace, NSWorkspaceDidActivateApplicationNotification,
    };
    use objc2_core_graphics::{
        CGEvent, CGEventFlags, CGEventSource, CGEventSourceStateID, CGEventTapLocation, CGPreflightPostEventAccess, CGRequestPostEventAccess,
    };
    use objc2_foundation::{NSArray, NSData, NSNotification, NSString};
    use std::ptr::NonNull;
    use std::sync::OnceLock;
    use std::sync::atomic::{AtomicI64, Ordering::Relaxed};
    use std::thread::sleep;
    use std::time::Duration;

    const V: u16 = 9; // where the V is on the keyboard, on all common ones
    /// The program fetches the text some time after the keys. Too early, and it would get what was there before.
    const FETCHED: Duration = Duration::from_millis(500);
    const STEP: Duration = Duration::from_millis(20);

    /// The program the user was in before this one. A click on our window brings us to the front, but nobody dictates into the Kiste.
    static BEFORE: AtomicI64 = AtomicI64::new(-1);
    static HANDLE: OnceLock<tauri::AppHandle> = OnceLock::new();

    fn us() -> i64 {
        std::process::id().into()
    }

    fn remember() {
        let now = in_front();
        if now != us() && now > 0 {
            BEFORE.store(now, Relaxed);
        }
    }

    /// From now on it knows where the user was.
    pub fn watch(handle: tauri::AppHandle) {
        let _ = HANDLE.set(handle);
        remember();
        let changed = RcBlock::new(|_: NonNull<NSNotification>| remember());
        let center = NSWorkspace::sharedWorkspace().notificationCenter();
        let token = unsafe { center.addObserverForName_object_queue_usingBlock(Some(NSWorkspaceDidActivateApplicationNotification), None, None, &changed) };
        std::mem::forget(token); // as long as the app runs
    }

    /// Where the text belongs.
    fn target() -> i64 {
        let now = in_front();
        let before = BEFORE.load(Relaxed);
        if now == us() && before > 0 { before } else { now }
    }

    /// Gives the cursor back to the program the user came from, if we are in front.
    pub fn go_back() {
        if in_front() == us() {
            activate(target());
        }
    }

    fn activate(program: i64) {
        let Some(handle) = HANDLE.get() else { return };
        let _ = handle.run_on_main_thread(move || {
            autoreleasepool(|_| {
                let Some(app) = i32::try_from(program).ok().and_then(NSRunningApplication::runningApplicationWithProcessIdentifier) else { return };
                if let Some(main) = MainThreadMarker::new() {
                    NSApplication::sharedApplication(main).yieldActivationToApplication(&app); // the system only lets the one in front hand over
                }
                app.activateFromApplication_options(&NSRunningApplication::currentApplication(), NSApplicationActivationOptions::empty());
            });
        });
    }

    /// Whether this program is in front, in the end.
    fn bring(program: i64) -> bool {
        if in_front() == us() && program != us() {
            activate(program);
            for _ in 0..40 {
                if in_front() == program {
                    sleep(STEP * 5); // until its window has the cursor again
                    return true;
                }
                sleep(STEP);
            }
            eprintln!("dictation: the program from before does not come to the front");
        }
        in_front() == program
    }

    #[link(name = "Carbon", kind = "framework")]
    unsafe extern "C" {
        /// The cursor is in a field for a password.
        fn IsSecureEventInputEnabled() -> u8;
    }

    pub struct Paste;

    impl Cursor for Paste {
        fn here(&self) -> Result<i64, &'static str> {
            // Asking shows the dialog of the system once, and puts the app on the list in its settings
            if !CGPreflightPostEventAccess() && !CGRequestPostEventAccess() {
                return Err("access");
            }
            Ok(target())
        }

        fn front(&self) -> Option<i64> {
            Some(target())
        }

        fn copy(&self, text: &str) -> bool {
            autoreleasepool(|_| copy(text));
            true
        }

        fn write(&self, text: &str, program: Option<i64>) -> bool {
            autoreleasepool(|_| {
                let there = program.is_some_and(|p| p != us() && bring(p));
                let secret = unsafe { IsSecureEventInputEnabled() } != 0;
                let fine = there && !secret && CGPreflightPostEventAccess();
                if fine { insert(text) } else { copy(text) }
            })
        }
    }

    fn in_front() -> i64 {
        autoreleasepool(|_| NSWorkspace::sharedWorkspace().frontmostApplication().map_or(-1, |app| app.processIdentifier().into()))
    }

    fn string_type() -> &'static NSString {
        unsafe { NSPasteboardTypeString }
    }

    fn copy(text: &str) -> bool {
        let board = NSPasteboard::generalPasteboard();
        board.clearContents();
        board.setString_forType(&NSString::from_str(text), string_type());
        false
    }

    fn insert(text: &str) -> bool {
        let board = NSPasteboard::generalPasteboard();
        let before = content(&board);
        // It is only passing through: not for the other devices of the user, nor for programs that remember the clipboard (nspasteboard.org)
        board.prepareForNewContentsWithOptions(NSPasteboardContentsOptions::CurrentHostOnly);
        let space = if text.ends_with('\n') { "" } else { " " }; // or the next dictation would stick to this one
        board.setString_forType(&NSString::from_str(&format!("{text}{space}")), string_type());
        board.setData_forType(Some(&NSData::new()), &NSString::from_str("org.nspasteboard.TransientType"));
        let ours = board.changeCount();
        sleep(Duration::from_millis(50));
        if !press_paste() {
            return copy(text);
        }
        sleep(FETCHED);
        if board.changeCount() == ours {
            board.clearContents();
            if !before.is_empty() {
                board.writeObjects(&NSArray::from_retained_slice(&before));
            }
        }
        true
    }

    /// Everything in there, not only text. An item can only be written once, so these are new ones.
    fn content(board: &NSPasteboard) -> Vec<Retained<ProtocolObject<dyn NSPasteboardWriting>>> {
        let items = board.pasteboardItems().map(|items| items.to_vec()).unwrap_or_default();
        let copy = |item: Retained<NSPasteboardItem>| {
            let new = NSPasteboardItem::new();
            for kind in item.types().to_vec() {
                if let Some(data) = item.dataForType(&kind) {
                    new.setData_forType(&data, &kind);
                }
            }
            ProtocolObject::from_retained(new)
        };
        items.into_iter().map(copy).collect()
    }

    fn press_paste() -> bool {
        // A source and flags of its own: the user may still hold the keys for the dictation
        let source = CGEventSource::new(CGEventSourceStateID::Private);
        let [Some(down), Some(up)] = [true, false].map(|down| CGEvent::new_keyboard_event(source.as_deref(), V, down)) else { return false };
        for event in [down, up] {
            CGEvent::set_flags(Some(&event), CGEventFlags::MaskCommand);
            CGEvent::post(CGEventTapLocation::HIDEventTap, Some(&event));
            sleep(Duration::from_millis(10));
        }
        true
    }

    #[cfg(test)]
    mod tests {
        use super::*;

        /// On a clipboard of its own, the one of the user is none of its business.
        #[test]
        fn the_clipboard_comes_back_as_it_was() {
            let board = NSPasteboard::pasteboardWithUniqueName();
            let html = NSString::from_str("public.html");
            board.clearContents();
            board.setString_forType(&NSString::from_str("plain"), string_type());
            board.setString_forType(&NSString::from_str("<b>rich</b>"), &html);
            let before = content(&board);
            assert_eq!(before.len(), 1);
            board.clearContents();
            board.setString_forType(&NSString::from_str("dictated"), string_type());
            board.clearContents();
            assert!(board.writeObjects(&NSArray::from_retained_slice(&before)));
            assert_eq!(board.stringForType(string_type()).unwrap().to_string(), "plain");
            assert_eq!(board.stringForType(&html).unwrap().to_string(), "<b>rich</b>");
        }
    }
}
