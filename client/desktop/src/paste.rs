//! Puts dictated text where the cursor stands, in whatever program that is: through the clipboard and the keys for "paste", which
//! every program understands. What was in the clipboard before comes back.
//! Other systems than the Mac: not yet.

#[cfg(not(target_os = "macos"))]
pub use Nowhere as Paste;

#[cfg(target_os = "macos")]
pub use mac::Paste;

#[cfg(not(target_os = "macos"))]
pub struct Nowhere;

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
    use objc2::rc::{Retained, autoreleasepool};
    use objc2::runtime::ProtocolObject;
    use objc2_app_kit::{NSPasteboard, NSPasteboardContentsOptions, NSPasteboardItem, NSPasteboardTypeString, NSPasteboardWriting, NSWorkspace};
    use objc2_core_graphics::{
        CGEvent, CGEventFlags, CGEventSource, CGEventSourceStateID, CGEventTapLocation, CGPreflightPostEventAccess, CGRequestPostEventAccess,
    };
    use objc2_foundation::{NSArray, NSData, NSString};
    use std::thread::sleep;
    use std::time::Duration;

    const V: u16 = 9; // where the V is on the keyboard, on all common ones
    /// The program fetches the text some time after the keys. Too early, and it would get what was there before.
    const FETCHED: Duration = Duration::from_millis(500);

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
            Ok(in_front())
        }

        fn front(&self) -> Option<i64> {
            Some(in_front())
        }

        fn copy(&self, text: &str) -> bool {
            autoreleasepool(|_| copy(text));
            true
        }

        fn write(&self, text: &str, program: Option<i64>) -> bool {
            autoreleasepool(|_| {
                let secret = unsafe { IsSecureEventInputEnabled() } != 0;
                let fine = program == Some(in_front()) && program != Some(std::process::id().into()) && !secret && CGPreflightPostEventAccess();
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
