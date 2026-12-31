//! Puts dictated text where the cursor stands, in whatever program that is: through the clipboard and the keys for "paste", which
//! every program understands. What was in the clipboard before comes back.
//! Windows: paste_windows.rs. Linux: not yet.

#[cfg(not(any(target_os = "macos", windows)))]
pub use Nowhere as Paste;

#[cfg(windows)]
#[path = "paste_windows.rs"]
mod win;
#[cfg(windows)]
pub use win::{Paste, before, in_front, ours, press, tap, untouched, watch};

#[cfg(target_os = "macos")]
pub use mac::{Paste, untouched, watch, we_are_in_front};

#[cfg(not(any(target_os = "macos", windows)))]
pub struct Nowhere;

#[cfg(all(desktop, not(any(target_os = "macos", windows))))]
pub fn watch(_: tauri::AppHandle) {}

#[cfg(all(desktop, not(any(target_os = "macos", windows))))]
pub fn untouched() -> Option<u64> {
    None
}

#[cfg(not(any(target_os = "macos", windows)))]
impl kiste_core::Hands for Nowhere {
    fn here(&self) -> Result<i64, &'static str> {
        Err("system")
    }
    fn ready(&self, _: i64) -> bool {
        false
    }
    fn paste(&self, _: &str, _: kiste_core::Press) -> bool {
        false
    }
    #[cfg(mobile)]
    fn copy(&self, text: &str) -> bool {
        crate::phone::copy(text)
    }
}

#[cfg(target_os = "macos")]
mod mac {
    use kiste_core::{Code, Hands, Press, Seen};
    use block2::RcBlock;
    use objc2::MainThreadMarker;
    use objc2::rc::{Retained, autoreleasepool};
    use objc2::msg_send;
    use objc2::runtime::{AnyObject, ProtocolObject};
    use objc2_app_kit::{
        NSApplication, NSApplicationActivationOptions, NSPasteboard, NSPasteboardContentsOptions, NSPasteboardItem, NSPasteboardTypeString,
        NSPasteboardWriting, NSRunningApplication, NSWorkspace, NSWorkspaceDidActivateApplicationNotification,
    };
    use objc2_core_graphics::{
        CGEvent, CGEventFlags, CGEventSource, CGEventSourceStateID, CGEventTapLocation, CGPreflightPostEventAccess, CGRequestPostEventAccess,
    };
    use objc2_foundation::{NSArray, NSData, NSDictionary, NSNotification, NSString};
    use std::ptr::NonNull;
    use std::ptr::null_mut;
    use std::sync::OnceLock;
    use std::sync::atomic::{AtomicI64, Ordering::Relaxed};
    use std::thread::sleep;
    use std::time::Duration;

    /// The program fetches the text some time after the keys. Too early, and it would get what was there before.
    const FETCHED: Duration = Duration::from_millis(500);
    const STEP: Duration = Duration::from_millis(20);
    /// So long a program has to copy what is marked.
    const COPIED: Duration = Duration::from_millis(350);

    /// The program the user was in before this one. A click on our window brings us to the front, but nobody dictates into the Kiste.
    static BEFORE: AtomicI64 = AtomicI64::new(-1);
    static HANDLE: OnceLock<tauri::AppHandle> = OnceLock::new();

    fn us() -> i64 {
        std::process::id().into()
    }

    pub fn we_are_in_front() -> bool {
        in_front() == us()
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

    #[link(name = "CoreGraphics", kind = "framework")]
    unsafe extern "C" {
        fn CGSessionCopyCurrentDictionary() -> *mut NSDictionary<NSString, AnyObject>;
        fn CGEventSourceSecondsSinceLastEventType(state: i32, kind: u32) -> f64;
    }

    /// Nobody is logged in at the screen, or it is locked.
    fn locked() -> bool {
        autoreleasepool(|_| {
            let Some(session) = (unsafe { Retained::from_raw(CGSessionCopyCurrentDictionary()) }) else { return true };
            session.objectForKey(&NSString::from_str("CGSSessionScreenIsLocked")).is_some_and(|yes| unsafe { msg_send![&*yes, boolValue] })
        })
    }

    // What the system knows about the windows of others. It needs the same permission as pressing keys.
    #[link(name = "ApplicationServices", kind = "framework")]
    unsafe extern "C" {
        fn AXUIElementCreateSystemWide() -> *mut AnyObject;
        fn AXUIElementCreateApplication(process: i32) -> *mut AnyObject;
        fn AXUIElementCopyAttributeValue(of: *const AnyObject, name: *const NSString, value: *mut *mut AnyObject) -> i32;
        fn AXUIElementSetMessagingTimeout(of: *const AnyObject, seconds: f32) -> i32;
        fn CGEventKeyboardSetUnicodeString(event: *const CGEvent, length: std::ffi::c_ulong, text: *const u16);
    }

    fn ask(of: &AnyObject, name: &str) -> Option<Retained<AnyObject>> {
        let mut value = null_mut();
        unsafe {
            AXUIElementSetMessagingTimeout(of, 0.5); // a program that hangs must not hold us up
            let fine = AXUIElementCopyAttributeValue(of, &*NSString::from_str(name), &mut value) == 0;
            Retained::from_raw(value).filter(|_| fine)
        }
    }

    fn ask_text(of: &AnyObject, name: &str) -> Option<String> {
        ask(of, name)?.downcast::<NSString>().ok().map(|s| s.to_string())
    }

    fn idle() -> f64 {
        const HARDWARE: i32 = 1;
        const ANYTHING: u32 = u32::MAX;
        unsafe { CGEventSourceSecondsSinceLastEventType(HARDWARE, ANYTHING) }.max(0.0)
    }

    /// Seconds since a key or a button of the mouse was pressed. Moving the mouse does not move the cursor.
    fn unpressed() -> f64 {
        const HARDWARE: i32 = 1;
        const LEFT_RIGHT_KEY_OTHER: [u32; 4] = [1, 3, 10, 25];
        LEFT_RIGHT_KEY_OTHER.map(|kind| unsafe { CGEventSourceSecondsSinceLastEventType(HARDWARE, kind) }).into_iter().fold(f64::MAX, f64::min).max(0.0)
    }

    /// Seconds since somebody has touched keyboard or mouse. None: nothing can be written now. Never asks the user for anything.
    pub fn untouched() -> Option<u64> {
        let secret = unsafe { IsSecureEventInputEnabled() } != 0;
        (CGPreflightPostEventAccess() && !secret && !locked()).then(|| idle() as u64)
    }

    pub struct Paste;

    impl Hands for Paste {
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

        fn seen(&self, program: i64) -> Option<Seen> {
            autoreleasepool(|_| {
                let process = i32::try_from(program).ok()?;
                let name = NSRunningApplication::runningApplicationWithProcessIdentifier(process)?.bundleIdentifier().map(|n| n.to_string()).unwrap_or_default();
                let app = unsafe { Retained::from_raw(AXUIElementCreateApplication(process)) }?;
                let title = ask(&app, "AXFocusedWindow").and_then(|window| ask_text(&window, "AXTitle")).unwrap_or_default();
                Some(Seen { name, title })
            })
        }

        fn ready(&self, program: i64) -> bool {
            let there = program != us() && bring(program);
            if there && let Some(handle) = HANDLE.get() {
                crate::panel::surely_give_them_back(handle);
            }
            there && unsafe { IsSecureEventInputEnabled() } == 0 && CGPreflightPostEventAccess()
        }

        fn paste(&self, text: &str, keys: Press) -> bool {
            autoreleasepool(|_| insert(text, keys))
        }

        fn typed(&self, text: &str) -> bool {
            autoreleasepool(|_| {
                let source = CGEventSource::new(CGEventSourceStateID::Private);
                text.encode_utf16().collect::<Vec<_>>().chunks(16).all(|part| {
                    [true, false].iter().all(|down| {
                        let Some(event) = CGEvent::new_keyboard_event(source.as_deref(), 0, *down) else { return false };
                        CGEvent::set_flags(Some(&event), CGEventFlags::empty());
                        unsafe { CGEventKeyboardSetUnicodeString(&*event, part.len() as _, part.as_ptr()) };
                        CGEvent::post(CGEventTapLocation::HIDEventTap, Some(&event));
                        sleep(Duration::from_millis(5));
                        true
                    })
                })
            })
        }

        fn press(&self, keys: Press, times: usize) -> bool {
            autoreleasepool(|_| press(keys, times))
        }

        /// Only fields that are sure to know it: a page in a browser says "nothing" also if it only does not tell.
        fn marked(&self) -> Option<String> {
            autoreleasepool(|_| {
                let all = unsafe { Retained::from_raw(AXUIElementCreateSystemWide()) }?;
                let field = ask(&all, "AXFocusedUIElement")?;
                let text = ask_text(&field, "AXSelectedText")?;
                let knows = !text.is_empty() || matches!(ask_text(&field, "AXRole")?.as_str(), "AXTextField" | "AXTextArea" | "AXComboBox");
                knows.then_some(text)
            })
        }

        fn copied(&self, keys: Press) -> Option<String> {
            autoreleasepool(|_| {
                let board = NSPasteboard::generalPasteboard();
                let (before, count) = (content(&board), board.changeCount());
                if !press(keys, 1) {
                    return None;
                }
                for _ in 0..COPIED.as_millis() / STEP.as_millis() {
                    sleep(STEP);
                    if board.changeCount() != count {
                        sleep(STEP); // some empty it first
                        let text = board.stringForType(string_type()).map(|t| t.to_string()).unwrap_or_default();
                        give_back(&board, &before);
                        return Some(text);
                    }
                }
                Some(String::new())
            })
        }

        fn untouched(&self) -> Option<f64> {
            Some(unpressed())
        }
    }

    fn in_front() -> i64 {
        autoreleasepool(|_| NSWorkspace::sharedWorkspace().frontmostApplication().map_or(-1, |app| app.processIdentifier().into()))
    }

    fn string_type() -> &'static NSString {
        unsafe { NSPasteboardTypeString }
    }

    fn copy(text: &str) {
        let board = NSPasteboard::generalPasteboard();
        board.clearContents();
        board.setString_forType(&NSString::from_str(text), string_type());
    }

    fn give_back(board: &NSPasteboard, before: &[Retained<ProtocolObject<dyn NSPasteboardWriting>>]) {
        board.clearContents();
        if !before.is_empty() {
            board.writeObjects(&NSArray::from_retained_slice(before));
        }
    }

    fn insert(text: &str, keys: Press) -> bool {
        let board = NSPasteboard::generalPasteboard();
        let before = content(&board);
        // It is only passing through: not for the other devices of the user, nor for programs that remember the clipboard (nspasteboard.org)
        board.prepareForNewContentsWithOptions(NSPasteboardContentsOptions::CurrentHostOnly);
        board.setString_forType(&NSString::from_str(text), string_type());
        board.setData_forType(Some(&NSData::new()), &NSString::from_str("org.nspasteboard.TransientType"));
        let ours = board.changeCount();
        sleep(Duration::from_millis(50));
        let fine = press(keys, 1);
        if fine {
            sleep(FETCHED);
        }
        if board.changeCount() == ours {
            give_back(&board, &before);
        }
        fine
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

    /// Where a key is on the keyboard. The letters as on an English one, those for copying and pasting are at the same place on all common ones.
    fn place(key: Code) -> Option<u16> {
        const LETTERS: &[u8; 26] = &[0, 11, 8, 2, 14, 3, 5, 4, 34, 38, 40, 37, 46, 45, 31, 35, 12, 15, 1, 17, 32, 9, 13, 7, 16, 6];
        const DIGITS: &[u8; 10] = &[29, 18, 19, 20, 21, 23, 22, 26, 28, 25];
        Some(match key {
            Code::Char(c @ 'a'..='z') => LETTERS[c as usize - 'a' as usize].into(),
            Code::Char(c @ '0'..='9') => DIGITS[c as usize - '0' as usize].into(),
            Code::Char(_) => return None,
            Code::Enter => 36,
            Code::Backspace => 51,
            Code::Delete => 117,
            Code::Insert => 114,
            Code::Escape => 53,
            Code::Tab => 48,
            Code::Space => 49,
            Code::Left => 123,
            Code::Right => 124,
            Code::Down => 125,
            Code::Up => 126,
            Code::Home => 115,
            Code::End => 119,
        })
    }

    fn press(keys: Press, times: usize) -> bool {
        // A source and flags of its own: the user may still hold the keys for the dictation
        let source = CGEventSource::new(CGEventSourceStateID::Private);
        let Some(key) = place(keys.key) else { return false };
        let mut flags = CGEventFlags::empty();
        for (on, flag) in [(keys.cmd, CGEventFlags::MaskCommand), (keys.ctrl, CGEventFlags::MaskControl), (keys.alt, CGEventFlags::MaskAlternate), (keys.shift, CGEventFlags::MaskShift)] {
            if on {
                flags |= flag;
            }
        }
        let pause = Duration::from_millis(if times > 1 { 1 } else { 10 });
        for _ in 0..times {
            let [Some(down), Some(up)] = [true, false].map(|down| CGEvent::new_keyboard_event(source.as_deref(), key, down)) else { return false };
            for event in [down, up] {
                CGEvent::set_flags(Some(&event), flags);
                CGEvent::post(CGEventTapLocation::HIDEventTap, Some(&event));
                sleep(pause);
            }
        }
        if times > 1 {
            sleep(STEP * 5); // until the program has followed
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
