//! What is special about writing into one program. It is set by text files at the server, see docs/targets.md; here is what they can say.
use crate::hands::Seen;
use serde::Deserialize;

/// The name the server knows this system by.
pub const SYSTEM: &str = if cfg!(target_os = "macos") {
    "mac"
} else if cfg!(windows) {
    "windows"
} else {
    "linux"
};

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct Target {
    /// Empty: every other program.
    pub id: String,
    pub programs: Vec<String>,
    pub title: Vec<String>,
    pub behavior: Behavior,
}

#[derive(Clone, Copy, Debug, Default, Deserialize, PartialEq)]
#[serde(rename_all = "lowercase")]
pub enum Insert {
    #[default]
    Paste,
    Type,
}

/// How to find out what is marked.
#[derive(Clone, Copy, Debug, Default, Deserialize, PartialEq)]
#[serde(rename_all = "lowercase")]
pub enum Selection {
    #[default]
    Auto,
    Accessibility,
    Copy,
    None,
}

/// How the text dictated last is changed.
#[derive(Clone, Copy, Debug, Default, Deserialize, PartialEq)]
#[serde(rename_all = "lowercase")]
pub enum Replace {
    #[default]
    Select,
    Backspace,
    None,
}

#[derive(Clone, Debug, Deserialize)]
#[serde(default)]
pub struct Behavior {
    pub insert: Insert,
    pub selection: Selection,
    pub replace: Replace,
    pub copies_line: bool,
    pub one_line: bool,
    pub space_after: bool,
    pub paste: Press,
    pub copy: Press,
    pub enter: Press,
    pub before: Vec<Press>,
    pub after: Vec<Press>,
}

impl Default for Behavior {
    fn default() -> Self {
        let mac = cfg!(target_os = "macos");
        Behavior {
            insert: Insert::default(),
            selection: Selection::default(),
            replace: Replace::default(),
            copies_line: false,
            one_line: false,
            space_after: true,
            paste: Press { cmd: mac, ctrl: !mac, ..Press::of(Code::Char('v')) },
            // Not Ctrl+C: where nothing is marked, a terminal would stop the running program
            copy: if mac { Press { cmd: true, ..Press::of(Code::Char('c')) } } else { Press { ctrl: true, ..Press::of(Code::Insert) } },
            enter: Press::of(Code::Enter),
            before: vec![],
            after: vec![],
        }
    }
}

impl Behavior {
    /// The text as it is written there. `last`: nothing comes after it but a key.
    pub fn shape(&self, text: &str, last: bool) -> String {
        let text = if self.one_line { text.split_whitespace().collect::<Vec<_>>().join(" ") } else { text.to_string() };
        let space = if last || !self.space_after || text.is_empty() || text.ends_with('\n') { "" } else { " " }; // or the next dictation would stick to this one
        format!("{text}{space}")
    }
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Code {
    /// A letter or a digit.
    Char(char),
    Enter,
    Backspace,
    Delete,
    Insert,
    Escape,
    Tab,
    Space,
    Left,
    Right,
    Up,
    Down,
    Home,
    End,
}

/// Keys that are pressed together, written like "ctrl+shift+v".
#[derive(Clone, Copy, Debug, Deserialize, PartialEq)]
#[serde(try_from = "String")]
pub struct Press {
    pub ctrl: bool,
    pub shift: bool,
    pub alt: bool,
    pub cmd: bool,
    pub key: Code,
}

impl Press {
    pub fn of(key: Code) -> Press {
        Press { ctrl: false, shift: false, alt: false, cmd: false, key }
    }
}

impl TryFrom<String> for Press {
    type Error = String;

    fn try_from(text: String) -> Result<Press, String> {
        let mut parts: Vec<&str> = text.split('+').collect();
        let key = match parts.pop().unwrap_or_default() {
            "enter" => Code::Enter,
            "backspace" => Code::Backspace,
            "delete" => Code::Delete,
            "insert" => Code::Insert,
            "escape" => Code::Escape,
            "tab" => Code::Tab,
            "space" => Code::Space,
            "left" => Code::Left,
            "right" => Code::Right,
            "up" => Code::Up,
            "down" => Code::Down,
            "home" => Code::Home,
            "end" => Code::End,
            one if one.len() == 1 && one.bytes().all(|b| b.is_ascii_lowercase() || b.is_ascii_digit()) => Code::Char(one.as_bytes()[0].into()),
            _ => return Err(format!("no keys: {text}")),
        };
        let mut press = Press::of(key);
        for part in parts {
            *match part {
                "ctrl" => &mut press.ctrl,
                "shift" => &mut press.shift,
                "alt" => &mut press.alt,
                "cmd" => &mut press.cmd,
                _ => return Err(format!("no keys: {text}")),
            } = true;
        }
        Ok(press)
    }
}

/// Only letters and digits, a space around every word.
fn words(text: &str) -> String {
    let words: Vec<String> = text.split(|c: char| !c.is_alphanumeric()).filter(|w| !w.is_empty()).map(str::to_lowercase).collect();
    format!(" {} ", words.join(" "))
}

impl Target {
    fn fits(&self, seen: &Seen) -> bool {
        let title = words(&seen.title);
        (self.programs.is_empty() || self.programs.iter().any(|p| p.eq_ignore_ascii_case(&seen.name)))
            && (self.title.is_empty() || self.title.iter().any(|t| words(t).len() > 2 && title.contains(&words(t))))
    }

    /// The first one that fits. The server has put them into the right order, and the last one always fits.
    pub fn find(targets: Vec<Target>, seen: &Seen) -> Target {
        targets.into_iter().find(|t| t.fits(seen)).unwrap_or_default()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn seen(name: &str, title: &str) -> Seen {
        Seen { name: name.into(), title: title.into() }
    }

    #[test]
    fn which_one_it_is() {
        let targets = || -> Vec<Target> {
            serde_json::from_str(r#"[{"id":"nano","programs":["com.apple.Terminal"],"title":["nano"],"behavior":{"one_line":false}},
                {"id":"docs","programs":[],"title":["Google Docs"]}, {"id":"terminal","programs":["com.apple.Terminal"],"behavior":{"one_line":true,"replace":"backspace"}},
                {"id":"","programs":[],"title":[],"behavior":{"space_after":false}}]"#).unwrap()
        };
        let id = |name, title| Target::find(targets(), &seen(name, title)).id;
        assert_eq!(id("com.apple.terminal", "notes — nano — 80×24"), "nano");
        assert_eq!(id("com.apple.Terminal", "nanotech — -zsh"), "terminal");
        assert_eq!(id("chrome.exe", "Plan - Google Docs - Google Chrome"), "docs");
        assert_eq!(id("chrome.exe", "Google | Docs of nano"), "docs", "signs do not count");
        assert_eq!(id("chrome.exe", ""), "");
        assert!(!Target::find(targets(), &seen("x", "")).behavior.space_after);
        assert_eq!(Target::find(vec![], &seen("x", "")).id, "");
    }

    #[test]
    fn keys() {
        let press = |text: &str| Press::try_from(text.to_string());
        assert_eq!(press("ctrl+shift+v"), Ok(Press { ctrl: true, shift: true, ..Press::of(Code::Char('v')) }));
        assert_eq!(press("alt+cmd+7"), Ok(Press { alt: true, cmd: true, ..Press::of(Code::Char('7')) }));
        let named = [("enter", Code::Enter), ("backspace", Code::Backspace), ("delete", Code::Delete), ("insert", Code::Insert), ("escape", Code::Escape), ("tab", Code::Tab), ("space", Code::Space),
            ("left", Code::Left), ("right", Code::Right), ("up", Code::Up), ("down", Code::Down), ("home", Code::Home), ("end", Code::End)];
        for (name, code) in named {
            assert_eq!(press(name), Ok(Press::of(code)));
        }
        for wrong in ["", "+", "strg+v", "ctrl+", "V", "ä", "ctrl+vv"] {
            assert!(press(wrong).is_err(), "{wrong}");
        }
    }

    #[test]
    fn as_it_is_written_there() {
        let how = Behavior::default();
        assert_eq!((how.shape("Hello.", false), how.shape("Hello.", true), how.shape("One\n", false)), ("Hello. ".into(), "Hello.".into(), "One\n".into()));
        assert_eq!(Behavior { one_line: true, ..Behavior::default() }.shape("One\n\ntwo", false), "One two ");
        assert_eq!(Behavior { space_after: false, ..Behavior::default() }.shape("Hello.", false), "Hello.");
    }
}
