//! All a system has to be able to do so that texts can be put into other programs. What is done with it, and when, is in scribe.rs.
//! A phone can do nothing of it, then the texts are only shown.
use crate::target::Press;

/// The program somebody is in, as the system calls it.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Seen {
    /// "com.apple.Terminal", "slack.exe"
    pub name: String,
    /// Of its window. It never leaves this computer.
    pub title: String,
}

pub trait Hands: Send + Sync {
    /// The program the user is in, or was in before they turned to this one. "access": the system does not let us write there yet; it has been asked to.
    /// "system": it cannot be done here.
    fn here(&self) -> Result<i64, &'static str>;
    /// The same without asking the user for anything. None: it cannot be done here.
    fn front(&self) -> Option<i64> {
        self.here().ok()
    }
    fn seen(&self, _program: i64) -> Option<Seen> {
        None
    }
    /// Whether keys go into this program now, so not if its cursor is in a field for a password. If the user has only turned to us, it is brought back to the front.
    fn ready(&self, program: i64) -> bool;
    /// Into the clipboard, for the user. False: it cannot be done here.
    fn copy(&self, _text: &str) -> bool {
        false
    }
    /// Through the clipboard, and what was in it comes back.
    fn paste(&self, text: &str, keys: Press) -> bool;
    /// Character by character.
    fn typed(&self, _text: &str) -> bool {
        false
    }
    fn press(&self, _keys: Press, _times: usize) -> bool {
        false
    }
    /// What is marked, as the system says it. Empty: nothing. None: it does not know, or this program does not say.
    fn marked(&self) -> Option<String> {
        None
    }
    /// What these keys bring into the clipboard, which is then as before. Empty: nothing.
    fn copied(&self, _keys: Press) -> Option<String> {
        None
    }
    /// Seconds since somebody has touched keyboard or mouse.
    fn untouched(&self) -> Option<f64> {
        None
    }
}

/// For programs that only talk.
impl Hands for () {
    fn here(&self) -> Result<i64, &'static str> {
        Err("system")
    }
    fn ready(&self, _: i64) -> bool {
        false
    }
    fn paste(&self, _: &str, _: Press) -> bool {
        false
    }
}
