//! The iPhone's side of phone.rs, called by client/ios.
use super::{act, note, seen, wake};
use kiste_core::Need;
use std::ffi::{CStr, CString, c_char};
use std::sync::OnceLock;
use std::time::Instant;

type Tell = extern "C" fn(*const c_char);
static TELL: OnceLock<Tell> = OnceLock::new();

fn text(c: *const c_char) -> String {
    if c.is_null() { String::new() } else { unsafe { CStr::from_ptr(c) }.to_string_lossy().into() }
}

#[unsafe(no_mangle)]
pub extern "C" fn kiste_begin(folder: *const c_char, tell: Tell) {
    let _ = TELL.set(tell);
    wake(&text(folder), |news| {
        if let (Some(tell), Ok(news)) = (TELL.get(), CString::new(news)) {
            tell(news.as_ptr());
        }
    });
}

/// Shows the window and never returns.
#[unsafe(no_mangle)]
pub extern "C" fn kiste_run() {
    crate::run();
}

#[unsafe(no_mangle)]
pub extern "C" fn kiste_act(what: *const c_char) {
    act(&text(what));
}

/// A program has to say what it wants before it listens or speaks. Other sound stops meanwhile and goes on afterwards.
pub fn session(need: Need) -> bool {
    use objc2_avf_audio::{AVAudioSession, AVAudioSessionCategoryOptions as Options, AVAudioSessionCategoryPlayAndRecord, AVAudioSessionCategoryPlayback, AVAudioSessionSetActiveOptions};
    let began = Instant::now();
    let session = unsafe { AVAudioSession::sharedInstance() };
    let set = match need {
        Need::Nothing => unsafe { session.setActive_withOptions_error(false, AVAudioSessionSetActiveOptions::NotifyOthersOnDeactivation) },
        // Out of the loudspeaker, not out of the small one at the ear. With a headset its microphone listens, whoever wears one has the phone in the pocket
        Need::Microphone => unsafe {
            let options = Options::DefaultToSpeaker | Options::AllowBluetoothHFP | Options::AllowBluetoothA2DP;
            session.setCategory_withOptions_error(AVAudioSessionCategoryPlayAndRecord.expect("known"), options).and_then(|_| session.setActive_error(true))
        },
        Need::Speaker => unsafe { session.setCategory_error(AVAudioSessionCategoryPlayback.expect("known")).and_then(|_| session.setActive_error(true)) },
    };
    let seen = seen();
    match &set {
        Ok(()) if need == Need::Microphone => note(format!("{need:?}, {seen}, {} ms", began.elapsed().as_millis())),
        Ok(()) => {}
        Err(e) => note(format!("{need:?}, {seen}, refused: {} {}", e.code(), e.localizedDescription())),
    }
    set.is_ok() || need != Need::Microphone
}

pub fn copy(text: &str) -> bool {
    use objc2_foundation::NSString;
    use objc2_ui_kit::UIPasteboard;
    unsafe { UIPasteboard::generalPasteboard().setString(Some(&NSString::from_str(text))) };
    true
}

pub fn pin() -> bool {
    false
}
