//! What the engine needs to put text into other programs. Every system does it in its own way, a phone perhaps not at all.
pub trait Cursor: Send + Sync {
    /// The program the user is in, or was in before they turned to this one. "access": the system does not let us write there yet; it has been asked to.
    /// "system": it cannot be done here.
    fn here(&self) -> Result<i64, &'static str>;
    /// The same without asking the user for anything. None: it cannot be done here.
    fn front(&self) -> Option<i64> {
        self.here().ok()
    }
    /// Into the clipboard. False: it cannot be done here.
    fn copy(&self, _text: &str) -> bool {
        false
    }
    /// Puts the text where the cursor stands, if the user is still in this program, or in this one here. False: it is only in the clipboard.
    /// `enter`: the key is pressed after it. In a chat that sends the message, so only if the text is there and the program still the same.
    fn write(&self, text: &str, enter: bool, program: Option<i64>) -> bool;
}

/// For programs that only talk.
impl Cursor for () {
    fn here(&self) -> Result<i64, &'static str> {
        Err("system")
    }
    fn write(&self, _: &str, _: bool, _: Option<i64>) -> bool {
        false
    }
}
