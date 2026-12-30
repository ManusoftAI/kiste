//! Windows: the clipboard and Ctrl+V, as on the Mac. A "program" is the window that was in front.
use kiste_core::{Code, Hands, Press, Seen};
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
use windows::Win32::System::Threading::{OpenProcess, OpenProcessToken, PROCESS_NAME_WIN32, PROCESS_QUERY_LIMITED_INFORMATION, QueryFullProcessImageNameW};
use windows::Win32::UI::Accessibility::{CUIAutomation, HWINEVENTHOOK, IUIAutomation, IUIAutomationElement, IUIAutomationTextPattern, SetWinEventHook, UIA_TextPatternId};
use windows::Win32::UI::Input::KeyboardAndMouse::{
    GetAsyncKeyState, GetLastInputInfo, INPUT, INPUT_0, INPUT_KEYBOARD, KEYBD_EVENT_FLAGS, KEYBDINPUT, KEYEVENTF_EXTENDEDKEY, KEYEVENTF_KEYUP, KEYEVENTF_UNICODE, LASTINPUTINFO, SendInput, VIRTUAL_KEY,
    VK_BACK, VK_CONTROL, VK_DELETE, VK_DOWN, VK_END, VK_ESCAPE, VK_HOME, VK_INSERT, VK_LCONTROL, VK_LEFT, VK_LMENU, VK_LSHIFT, VK_LWIN, VK_MENU, VK_RCONTROL, VK_RETURN,
    VK_RIGHT, VK_RMENU, VK_RSHIFT, VK_RWIN, VK_SHIFT, VK_SPACE, VK_TAB, VK_UP,
};
use windows::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, DestroyWindow, EVENT_SYSTEM_FOREGROUND, GetClassNameW, GetForegroundWindow, GetWindowTextW, GetWindowThreadProcessId, HWND_MESSAGE, IsWindow,
    SetForegroundWindow, WINDOW_EX_STYLE, WINDOW_STYLE, WINEVENT_OUTOFCONTEXT,
};
use windows::core::{PWSTR, w};

/// The program fetches the text some time after the keys. Too early, and it would get what was there before.
const FETCHED: Duration = Duration::from_millis(500);
const STEP: Duration = Duration::from_millis(20);
/// So long a program has to copy what is marked.
const COPIED: Duration = Duration::from_millis(350);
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

/// What the system knows about the field with the cursor. None: some programs say nothing about their fields.
fn field<T>(ask: impl Fn(IUIAutomationElement) -> windows::core::Result<T>) -> Option<T> {
    unsafe {
        let started = CoInitializeEx(None, COINIT_MULTITHREADED).is_ok();
        let look = || -> windows::core::Result<T> {
            let automation: IUIAutomation = CoCreateInstance(&CUIAutomation, None, CLSCTX_INPROC_SERVER)?;
            ask(automation.GetFocusedElement()?)
        };
        let answer = look().ok();
        if started {
            CoUninitialize();
        }
        answer
    }
}

/// The cursor is in a field for a password.
fn secret() -> bool {
    field(|f| Ok(unsafe { f.CurrentIsPassword() }?.as_bool())).unwrap_or(false)
}

/// "slack.exe"
fn file_of(process: u32) -> Option<String> {
    unsafe {
        let handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, process).ok()?;
        let (mut path, mut n) = ([0; 1024], 1024);
        let read = QueryFullProcessImageNameW(handle, PROCESS_NAME_WIN32, PWSTR(path.as_mut_ptr()), &mut n);
        let _ = CloseHandle(handle);
        read.ok()?;
        String::from_utf16_lossy(&path[..n as usize]).rsplit('\\').next().map(str::to_string)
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
    if locked() || secret() { None } else { idle().map(|s| s as u64) }
}

fn idle() -> Option<f64> {
    let mut last = LASTINPUTINFO { cbSize: size_of::<LASTINPUTINFO>() as u32, dwTime: 0 };
    let known = unsafe { GetLastInputInfo(&mut last) }.as_bool();
    known.then(|| f64::from(unsafe { GetTickCount() }.wrapping_sub(last.dwTime)) / 1000.0)
}

pub struct Paste;

impl Hands for Paste {
    fn here(&self) -> Result<i64, &'static str> {
        Ok(target() as i64)
    }

    fn copy(&self, text: &str) -> bool {
        put(&[plain(text)])
    }

    fn seen(&self, program: i64) -> Option<Seen> {
        let mut title = [0; 512];
        let n = unsafe { GetWindowTextW(window(program as isize), &mut title) }.max(0) as usize;
        Some(Seen { name: file_of(process(program as isize)).unwrap_or_default(), title: String::from_utf16_lossy(&title[..n]) })
    }

    fn ready(&self, program: i64) -> bool {
        let id = program as isize;
        id != 0 && !ours(id) && bring(id) && takes_keys(id) && !locked() && !secret()
    }

    fn paste(&self, text: &str, keys: Press) -> bool {
        insert(text, keys)
    }

    fn typed(&self, text: &str) -> bool {
        let one = |unit: u16, up: KEYBD_EVENT_FLAGS| {
            let (code, scan, flags) = if unit == 10 { (VK_RETURN, 0, up) } else { (VIRTUAL_KEY(0), unit, KEYEVENTF_UNICODE | up) };
            INPUT { r#type: INPUT_KEYBOARD, Anonymous: INPUT_0 { ki: KEYBDINPUT { wVk: code, wScan: scan, dwFlags: flags, time: 0, dwExtraInfo: 0 } } }
        };
        press(&let_go(&HELD));
        text.encode_utf16().collect::<Vec<_>>().chunks(16).all(|part| {
            sleep(Duration::from_millis(5));
            press(&part.iter().flat_map(|unit| [one(*unit, KEYBD_EVENT_FLAGS(0)), one(*unit, KEYEVENTF_KEYUP)]).collect::<Vec<_>>())
        })
    }

    fn press(&self, keys: Press, times: usize) -> bool {
        press_keys(keys, times)
    }

    fn marked(&self) -> Option<String> {
        field(|f| unsafe {
            let parts = f.GetCurrentPatternAs::<IUIAutomationTextPattern>(UIA_TextPatternId)?.GetSelection()?;
            let mut text = String::new();
            for i in 0..parts.Length()? {
                text += &parts.GetElement(i)?.GetText(-1)?.to_string();
            }
            Ok(text)
        })
    }

    fn copied(&self, keys: Press) -> Option<String> {
        let before = Board::open()?.content();
        let count = unsafe { GetClipboardSequenceNumber() };
        if !press_keys(keys, 1) {
            return None;
        }
        for _ in 0..COPIED.as_millis() / STEP.as_millis() {
            sleep(STEP);
            if unsafe { GetClipboardSequenceNumber() } != count {
                sleep(STEP * 2); // some empty it first
                let text = Board::open().map(|board| board.content()).and_then(|all| all.into_iter().find(|(format, _)| *format == TEXT)).map(|(_, bytes)| as_text(&bytes));
                give_back(before);
                return Some(text.unwrap_or_default());
            }
        }
        Some(String::new())
    }

    fn untouched(&self) -> Option<f64> {
        idle()
    }
}

type Content = (u32, Vec<u8>);

fn plain(text: &str) -> Content {
    // Windows ends lines with two characters, and older programs show nothing else as a new line
    let text = text.replace("\r\n", "\n").replace('\n', "\r\n");
    (TEXT, text.encode_utf16().chain([0]).flat_map(u16::to_le_bytes).collect())
}

fn as_text(bytes: &[u8]) -> String {
    let units: Vec<u16> = bytes.chunks_exact(2).map(|b| u16::from_le_bytes([b[0], b[1]])).take_while(|unit| *unit != 0).collect();
    String::from_utf16_lossy(&units).replace("\r\n", "\n")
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

fn give_back(mut before: Vec<Content>) {
    if !before.is_empty() {
        let known: Vec<u32> = before.iter().map(|(format, _)| *format).collect();
        before.extend(passing_through().into_iter().filter(|(format, _)| !known.contains(format))); // the history has it already
    }
    put(&before);
}

fn insert(text: &str, keys: Press) -> bool {
    let ours = [&[plain(text)], &passing_through()[..]].concat();
    let Some(before) = Board::open().and_then(|board| {
        let before = board.content();
        board.fill(&ours).then_some(before)
    }) else {
        return false;
    };
    let mark = unsafe { GetClipboardSequenceNumber() };
    sleep(Duration::from_millis(50));
    let fine = press_keys(keys, 1);
    if fine {
        sleep(FETCHED);
    }
    if unsafe { GetClipboardSequenceNumber() } == mark {
        give_back(before);
    }
    fine
}

fn key(key: VIRTUAL_KEY, up: bool) -> INPUT {
    let mut flags = if up { KEYEVENTF_KEYUP } else { KEYBD_EVENT_FLAGS(0) };
    if matches!(key, VK_LEFT | VK_RIGHT | VK_UP | VK_DOWN | VK_HOME | VK_END | VK_INSERT | VK_DELETE | VK_LWIN | VK_RWIN | VK_RCONTROL | VK_RMENU) {
        flags |= KEYEVENTF_EXTENDEDKEY; // otherwise these are the ones on the number pad, and Shift means something else there
    }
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

const HELD: [VIRTUAL_KEY; 8] = [VK_LCONTROL, VK_RCONTROL, VK_LSHIFT, VK_RSHIFT, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN];

fn code(key: Code) -> Option<VIRTUAL_KEY> {
    Some(match key {
        Code::Char(c) if c.is_ascii_alphanumeric() => VIRTUAL_KEY(c.to_ascii_uppercase() as u16),
        Code::Char(_) => return None,
        Code::Enter => VK_RETURN,
        Code::Backspace => VK_BACK,
        Code::Delete => VK_DELETE,
        Code::Insert => VK_INSERT,
        Code::Escape => VK_ESCAPE,
        Code::Tab => VK_TAB,
        Code::Space => VK_SPACE,
        Code::Left => VK_LEFT,
        Code::Right => VK_RIGHT,
        Code::Up => VK_UP,
        Code::Down => VK_DOWN,
        Code::Home => VK_HOME,
        Code::End => VK_END,
    })
}

fn press_keys(keys: Press, times: usize) -> bool {
    let Some(main) = code(keys.key) else { return false };
    let with: Vec<VIRTUAL_KEY> = [(keys.ctrl, VK_CONTROL), (keys.shift, VK_SHIFT), (keys.alt, VK_MENU), (keys.cmd, VK_LWIN)].into_iter().filter(|(on, _)| *on).map(|(_, key)| key).collect();
    // The user may still hold the keys for the dictation. Ours go down first: a lone Alt would open the menu of the program
    let mut all: Vec<INPUT> = with.iter().map(|k| key(*k, false)).collect();
    let ours: &[VIRTUAL_KEY] = if keys.ctrl { &[VK_LCONTROL] } else { &[] };
    all.extend(let_go(&HELD.into_iter().filter(|k| !ours.contains(k)).collect::<Vec<_>>()));
    if keys.shift {
        all.push(key(VK_SHIFT, false)); // letting go of the one the user holds has also let go of ours
    }
    all.extend((0..times).flat_map(|_| tap(main)));
    all.extend(with.iter().rev().map(|k| key(*k, true)));
    let fine = all.chunks(200).all(|some| {
        let fine = press(some);
        sleep(Duration::from_millis(5));
        fine
    });
    if times > 1 {
        sleep(STEP * 5); // until the program has followed
    }
    fine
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
