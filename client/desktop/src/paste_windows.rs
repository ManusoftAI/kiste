//! Windows: the clipboard and Ctrl+V, as on the Mac. A "program" is the window that was in front.
use kiste_core::Cursor;
use std::sync::Mutex;
use std::sync::atomic::{AtomicIsize, Ordering::Relaxed};
use std::thread::sleep;
use std::time::Duration;
use windows::Win32::Foundation::{CloseHandle, GetLastError, GlobalFree, HANDLE, HGLOBAL, HWND, SetLastError, WIN32_ERROR};
use windows::Win32::Security::{GetTokenInformation, TOKEN_ELEVATION, TOKEN_QUERY, TokenElevation};
use windows::Win32::System::Com::{CLSCTX_INPROC_SERVER, COINIT_MULTITHREADED, CoCreateInstance, CoInitializeEx, CoUninitialize};
use windows::Win32::System::DataExchange::{
    CloseClipboard, EmptyClipboard, EnumClipboardFormats, GetClipboardData, GetClipboardSequenceNumber, OpenClipboard, RegisterClipboardFormatW, SetClipboardData,
};
use windows::Win32::System::Memory::{GMEM_MOVEABLE, GlobalAlloc, GlobalLock, GlobalSize, GlobalUnlock};
use windows::Win32::System::StationsAndDesktops::{CloseDesktop, DESKTOP_ACCESS_FLAGS, DESKTOP_CONTROL_FLAGS, OpenInputDesktop};
use windows::Win32::System::SystemInformation::GetTickCount;
use windows::Win32::System::Threading::{OpenProcess, OpenProcessToken, PROCESS_QUERY_LIMITED_INFORMATION};
use windows::Win32::UI::Accessibility::{CUIAutomation, HWINEVENTHOOK, IUIAutomation, SetWinEventHook};
use windows::Win32::UI::Input::KeyboardAndMouse::{
    GetAsyncKeyState, GetLastInputInfo, INPUT, INPUT_0, INPUT_KEYBOARD, KEYBD_EVENT_FLAGS, KEYBDINPUT, KEYEVENTF_KEYUP, LASTINPUTINFO, SendInput, VIRTUAL_KEY,
    VK_CONTROL, VK_LCONTROL, VK_LMENU, VK_LSHIFT, VK_LWIN, VK_RCONTROL, VK_RETURN, VK_RMENU, VK_RSHIFT, VK_RWIN, VK_V,
};
use windows::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, DestroyWindow, EVENT_SYSTEM_FOREGROUND, GetClassNameW, GetForegroundWindow, GetWindowThreadProcessId, HWND_MESSAGE, IsWindow,
    SetForegroundWindow, WINDOW_EX_STYLE, WINDOW_STYLE, WINEVENT_OUTOFCONTEXT,
};
use windows::core::w;

/// The program fetches the text some time after the keys. Too early, and it would get what was there before.
const FETCHED: Duration = Duration::from_millis(500);
const STEP: Duration = Duration::from_millis(20);
const TEXT: u32 = 13; // CF_UNICODETEXT

/// The window the user was in before this program.
static BEFORE: AtomicIsize = AtomicIsize::new(0);

fn window(id: isize) -> HWND {
    HWND(id as *mut _)
}

pub fn in_front() -> isize {
    unsafe { GetForegroundWindow() }.0 as isize
}

fn process(id: isize) -> u32 {
    let mut process = 0;
    unsafe { GetWindowThreadProcessId(window(id), Some(&mut process)) };
    process
}

pub fn ours(id: isize) -> bool {
    process(id) == std::process::id()
}

/// The taskbar, its overflow and the overview of Alt+Tab: on the way to us they are in front for a moment, but nobody writes there.
fn passing(id: isize) -> bool {
    let mut name = [0; 64];
    let n = unsafe { GetClassNameW(window(id), &mut name) }.max(0) as usize;
    let name = String::from_utf16_lossy(&name[..n]);
    ["Shell_TrayWnd", "Shell_SecondaryTrayWnd", "NotifyIconOverflowWindow", "TopLevelWindowForOverflowXamlIsland", "XamlExplorerHostIslandWindow", "MultitaskingViewFrame"]
        .contains(&name.as_str())
}

fn remember() {
    let now = in_front();
    if now != 0 && !ours(now) && !passing(now) {
        BEFORE.store(now, Relaxed);
    }
}

unsafe extern "system" fn changed(_: HWINEVENTHOOK, _: u32, _: HWND, _: i32, _: i32, _: u32, _: u32) {
    remember();
}

/// From now on it knows where the user was. On the main thread, which has a loop for messages.
pub fn watch(_: tauri::AppHandle) {
    remember();
    unsafe { SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, None, Some(changed), 0, 0, WINEVENT_OUTOFCONTEXT) };
}

/// The window from before, if it is still there.
pub fn before() -> Option<isize> {
    Some(BEFORE.load(Relaxed)).filter(|id| *id != 0 && unsafe { IsWindow(Some(window(*id))) }.as_bool())
}

fn target() -> isize {
    let now = in_front();
    if now == 0 || ours(now) || passing(now) { before().unwrap_or(now) } else { now }
}

/// Whether this window is in front, in the end. The system only lets the one in front hand over.
fn bring(id: isize) -> bool {
    let now = in_front();
    if now != id && (ours(now) || passing(now)) {
        let _ = unsafe { SetForegroundWindow(window(id)) };
        for _ in 0..40 {
            if in_front() == id {
                sleep(STEP * 5); // until its field has the cursor again
                return true;
            }
            sleep(STEP);
        }
        eprintln!("dictation: the window from before does not come to the front");
    }
    in_front() == id
}

/// Locked, or the question for an administrator is open: then another desktop has the keyboard.
fn locked() -> bool {
    const SWITCH: DESKTOP_ACCESS_FLAGS = DESKTOP_ACCESS_FLAGS(0x100);
    match unsafe { OpenInputDesktop(DESKTOP_CONTROL_FLAGS(0), false, SWITCH) } {
        Ok(desktop) => {
            let _ = unsafe { CloseDesktop(desktop) };
            false
        }
        Err(_) => true,
    }
}

/// The cursor is in a field for a password.
fn secret() -> bool {
    unsafe {
        let started = CoInitializeEx(None, COINIT_MULTITHREADED).is_ok();
        let field = || -> windows::core::Result<bool> {
            let automation: IUIAutomation = CoCreateInstance(&CUIAutomation, None, CLSCTX_INPROC_SERVER)?;
            Ok(automation.GetFocusedElement()?.CurrentIsPassword()?.as_bool())
        };
        let secret = field().unwrap_or(false); // some programs say nothing about their fields
        if started {
            CoUninitialize();
        }
        secret
    }
}

/// None: it does not let us look, so it has more rights than we have.
fn elevated(process: u32) -> Option<bool> {
    unsafe {
        let handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, process).ok()?;
        let mut token = HANDLE::default();
        let opened = OpenProcessToken(handle, TOKEN_QUERY, &mut token);
        let _ = CloseHandle(handle);
        opened.ok()?;
        let (mut is, mut n) = (TOKEN_ELEVATION::default(), 0);
        let read = GetTokenInformation(token, TokenElevation, Some((&raw mut is).cast()), size_of::<TOKEN_ELEVATION>() as u32, &mut n);
        let _ = CloseHandle(token);
        read.ok()?;
        Some(is.TokenIsElevated != 0)
    }
}

/// Windows swallows our keys for a program that runs as administrator, and says nothing.
fn takes_keys(id: isize) -> bool {
    elevated(process(id)) == Some(false) || elevated(std::process::id()) == Some(true)
}

/// Seconds since somebody has touched keyboard or mouse. None: nothing can be written now.
pub fn untouched() -> Option<u64> {
    let mut last = LASTINPUTINFO { cbSize: size_of::<LASTINPUTINFO>() as u32, dwTime: 0 };
    if locked() || secret() || !unsafe { GetLastInputInfo(&mut last) }.as_bool() {
        return None;
    }
    Some(u64::from(unsafe { GetTickCount() }.wrapping_sub(last.dwTime)) / 1000)
}

/// Two texts at once would get each other's clipboard.
static WRITING: Mutex<()> = Mutex::new(());

pub struct Paste;

impl Cursor for Paste {
    fn here(&self) -> Result<i64, &'static str> {
        Ok(target() as i64)
    }

    fn copy(&self, text: &str) -> bool {
        put(&[plain(text)])
    }

    fn write(&self, text: &str, enter: bool, program: Option<i64>) -> bool {
        let _one = WRITING.lock().unwrap_or_else(|e| e.into_inner());
        let there = program.is_some_and(|id| id != 0 && !ours(id as isize) && bring(id as isize) && takes_keys(id as isize));
        if there && !locked() && !secret() && insert(text, enter) {
            if enter && program == Some(in_front() as i64) {
                press_enter();
            }
            return true;
        }
        self.copy(text);
        false
    }
}

type Content = (u32, Vec<u8>);

fn plain(text: &str) -> Content {
    // Windows ends lines with two characters, and older programs show nothing else as a new line
    let text = text.replace("\r\n", "\n").replace('\n', "\r\n");
    (TEXT, text.encode_utf16().chain([0]).flat_map(u16::to_le_bytes).collect())
}

/// It is only passing through: not for the history of the clipboard, nor for the other devices of the user, nor for programs that remember it.
fn passing_through() -> [Content; 3] {
    unsafe {
        [
            (RegisterClipboardFormatW(w!("ExcludeClipboardContentFromMonitorProcessing")), vec![0; 4]),
            (RegisterClipboardFormatW(w!("CanIncludeInClipboardHistory")), vec![0; 4]),
            (RegisterClipboardFormatW(w!("CanUploadToCloudClipboard")), vec![0; 4]),
        ]
    }
}

/// The clipboard belongs to a window as long as it is open, and only one program at a time can have it.
struct Board(HWND);

impl Board {
    fn open() -> Option<Board> {
        let owner = unsafe { CreateWindowExW(WINDOW_EX_STYLE(0), w!("STATIC"), None, WINDOW_STYLE(0), 0, 0, 0, 0, Some(HWND_MESSAGE), None, None, None) }.ok()?;
        for _ in 0..25 {
            if unsafe { OpenClipboard(Some(owner)) }.is_ok() {
                return Some(Board(owner));
            }
            sleep(STEP);
        }
        eprintln!("dictation: another program does not let go of the clipboard");
        let _ = unsafe { DestroyWindow(owner) };
        None
    }

    /// Everything in there, not only text. Pictures are there twice, and only the one that is memory can be copied.
    fn content(&self) -> Vec<Content> {
        let (mut all, mut format) = (vec![], 0);
        loop {
            unsafe { SetLastError(WIN32_ERROR(0)) };
            format = unsafe { EnumClipboardFormats(format) };
            if format == 0 {
                return all;
            }
            // Handles of the display, of the program that owns them, or of nobody else
            if matches!(format, 2 | 3 | 9 | 14 | 0x80..=0x8e | 0x200..=0x3ff) {
                continue;
            }
            if let Ok(handle) = unsafe { GetClipboardData(format) }
                && let Some(bytes) = read(HGLOBAL(handle.0))
            {
                all.push((format, bytes));
            }
        }
    }

    fn fill(&self, all: &[Content]) -> bool {
        if unsafe { EmptyClipboard() }.is_err() {
            return false;
        }
        all.iter().filter(|(format, _)| *format != 0).fold(true, |fine, (format, bytes)| give(*format, bytes) && fine)
    }
}

impl Drop for Board {
    fn drop(&mut self) {
        unsafe {
            let _ = CloseClipboard();
            let _ = DestroyWindow(self.0);
        }
    }
}

fn read(memory: HGLOBAL) -> Option<Vec<u8>> {
    unsafe {
        let size = GlobalSize(memory);
        let from = GlobalLock(memory);
        if from.is_null() {
            return None;
        }
        let bytes = std::slice::from_raw_parts(from.cast::<u8>(), size).to_vec();
        let _ = GlobalUnlock(memory);
        Some(bytes)
    }
}

fn give(format: u32, bytes: &[u8]) -> bool {
    unsafe {
        let Ok(memory) = GlobalAlloc(GMEM_MOVEABLE, bytes.len().max(1)) else { return false };
        let to = GlobalLock(memory);
        if !to.is_null() {
            std::ptr::copy_nonoverlapping(bytes.as_ptr(), to.cast::<u8>(), bytes.len());
            let _ = GlobalUnlock(memory);
            if SetClipboardData(format, Some(HANDLE(memory.0))).is_ok() {
                return true; // from now on it belongs to the system
            }
            eprintln!("dictation: clipboard format {format}: error {}", GetLastError().0);
        }
        let _ = GlobalFree(Some(memory));
        false
    }
}

fn put(all: &[Content]) -> bool {
    Board::open().is_some_and(|board| board.fill(all))
}

fn insert(text: &str, last: bool) -> bool {
    let space = if last || text.ends_with('\n') { "" } else { " " }; // or the next dictation would stick to this one
    let ours = [&[plain(&format!("{text}{space}"))], &passing_through()[..]].concat();
    let Some(mut before) = Board::open().and_then(|board| {
        let before = board.content();
        board.fill(&ours).then_some(before)
    }) else {
        return false;
    };
    let mark = unsafe { GetClipboardSequenceNumber() };
    sleep(Duration::from_millis(50));
    if !press_paste() {
        return false;
    }
    sleep(FETCHED);
    if unsafe { GetClipboardSequenceNumber() } == mark {
        if !before.is_empty() {
            let known: Vec<u32> = before.iter().map(|(format, _)| *format).collect();
            before.extend(passing_through().into_iter().filter(|(format, _)| !known.contains(format))); // the history has it already
        }
        put(&before);
    }
    true
}

fn key(key: VIRTUAL_KEY, up: bool) -> INPUT {
    let flags = if up { KEYEVENTF_KEYUP } else { KEYBD_EVENT_FLAGS(0) };
    INPUT { r#type: INPUT_KEYBOARD, Anonymous: INPUT_0 { ki: KEYBDINPUT { wVk: key, wScan: 0, dwFlags: flags, time: 0, dwExtraInfo: 0 } } }
}

pub fn press(keys: &[INPUT]) -> bool {
    unsafe { SendInput(keys, size_of::<INPUT>() as i32) as usize == keys.len() }
}

pub fn tap(code: VIRTUAL_KEY) -> [INPUT; 2] {
    [key(code, false), key(code, true)]
}

/// Those of these keys the user is holding.
fn let_go(keys: &[VIRTUAL_KEY]) -> Vec<INPUT> {
    keys.iter().filter(|k| unsafe { GetAsyncKeyState(k.0.into()) } < 0).map(|k| key(*k, true)).collect()
}

fn press_enter() -> bool {
    let mut keys = let_go(&[VK_LCONTROL, VK_RCONTROL, VK_LSHIFT, VK_RSHIFT, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN]);
    keys.extend(tap(VK_RETURN));
    press(&keys)
}

fn press_paste() -> bool {
    // The user may still hold the keys for the dictation. Ctrl goes down first: a lone Alt would open the menu of the program
    let mut keys = vec![key(VK_CONTROL, false)];
    keys.extend(let_go(&[VK_LMENU, VK_RMENU, VK_LSHIFT, VK_RSHIFT, VK_LWIN, VK_RWIN]));
    keys.extend(tap(VK_V));
    keys.push(key(VK_CONTROL, true));
    press(&keys)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_clipboard_comes_back_as_it_was() {
        let html = unsafe { RegisterClipboardFormatW(w!("HTML Format")) };
        let users = Board::open().unwrap().content();
        assert!(put(&[plain("plain\nsecond"), (html, b"<b>rich</b>".to_vec())]));
        let before = Board::open().unwrap().content();
        assert!(put(&[&[plain("dictated")], &passing_through()[..]].concat()));
        assert!(put(&before));
        let back = Board::open().unwrap().content();
        assert!(put(&users));
        let of = |format| back.iter().find(|(f, _)| *f == format).unwrap().1.clone();
        assert!(of(TEXT).starts_with(&plain("plain\r\nsecond").1) && of(html).starts_with(b"<b>rich</b>"));
        assert!(!back.iter().any(|(f, _)| *f == passing_through()[0].0));
    }
}
