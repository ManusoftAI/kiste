//! A file only the user can read: the token is in it.
use kiste_core::{Client, Devices, Link};
use serde::{Deserialize, Serialize};
use std::io::Write;
use std::path::PathBuf;

#[derive(Clone, Serialize, Deserialize)]
pub struct Server {
    /// Empty: the window says where it is instead.
    pub name: String,
    /// home, work, cloud or other, as on the box.
    pub place: String,
    pub link: Link,
}

#[derive(Serialize, Deserialize)]
#[serde(default)]
pub struct Settings {
    pub servers: Vec<Server>,
    /// The one in use, by position.
    pub active: usize,
    /// Until there could be several servers.
    #[serde(skip_serializing)]
    link: Option<Link>,
    pub on_top: bool,
    /// Minimising hides the window like closing it does, only the symbol in the menu bar or next to the clock stays.
    pub to_tray: bool,
    pub devices: Devices,
    pub shortcut: String,
    /// The key that dictates.
    pub dictate: String,
    /// Dictated text stays as it was heard.
    pub literal: bool,
    /// A sound at the end of an answer.
    pub chime: bool,
    /// What is dictated to the box appears where the cursor stands here.
    pub from_box: bool,
    /// What this computer is called on the others. Empty: what it is.
    pub called: String,
    pub muted: bool,
    /// What the widget of a phone does with what is said, as the switch in the window: ask, kids, dictation or meeting.
    pub mode: String,
    /// The widget looks like the window.
    pub design: String,
    #[serde(skip)]
    file: PathBuf,
}

/// On Windows and many a Linux, Alt and Space open the menu of a window.
const TALK: &str = if cfg!(target_os = "macos") { "Control+Space" } else { "Control+Alt+KeyK" };
const DICTATE: &str = if cfg!(target_os = "macos") { "Alt+Space" } else { "Control+Alt+KeyD" };

impl Default for Settings {
    fn default() -> Self {
        Settings {
            servers: vec![],
            active: 0,
            link: None,
            on_top: false,
            to_tray: false,
            devices: Devices::default(),
            shortcut: TALK.into(),
            dictate: DICTATE.into(),
            literal: false,
            chime: false,
            from_box: false,
            called: String::new(),
            muted: false,
            mode: "ask".into(),
            design: String::new(),
            file: PathBuf::new(),
        }
    }
}

/// What this computer is, and what it is called as long as nobody says otherwise.
pub const KIND: &str = if cfg!(target_os = "macos") {
    "mac"
} else if cfg!(target_os = "ios") {
    "iphone"
} else {
    std::env::consts::OS
};

impl Settings {
    pub fn client(&self, link: &Link) -> Client {
        Client::new(link.clone(), "desktop", KIND).named(if self.called.is_empty() { KIND } else { &self.called })
    }

    /// One word that can also be said, as the server takes it. False: it is the same as before.
    pub fn call(&mut self, name: &str) -> bool {
        let name = name.chars().filter(|c| c.is_alphanumeric() || *c == '-').flat_map(char::to_lowercase).take(20).collect::<String>();
        let name = if name == KIND { String::new() } else { name };
        std::mem::replace(&mut self.called, name.clone()) != name
    }

    pub fn load(file: PathBuf) -> Settings {
        let read = std::fs::read(&file).ok().and_then(|text| serde_json::from_slice::<Settings>(&text).ok());
        let mut settings = Settings { file, ..read.unwrap_or_default() };
        if let Some(link) = settings.link.take()
            && settings.servers.is_empty()
        {
            settings.servers.push(Server { name: String::new(), place: "other".into(), link });
        }
        settings
    }

    /// `kiste app` on the computer of the server leaves the connection beside the settings, see kiste/app.py. The token must not stay there.
    /// True: there was one.
    pub fn connect(&mut self) -> bool {
        let file = self.file.with_file_name("connect.json");
        let Ok(text) = std::fs::read(&file) else { return false };
        let _ = std::fs::remove_file(&file);
        let Ok(new) = serde_json::from_slice::<Server>(&text) else { return false };
        match self.servers.iter_mut().find(|s| s.link.url == new.link.url) {
            Some(old) => old.link = new.link,
            None => self.servers.push(new), // the first one is in use at once, otherwise nobody has asked for a change
        }
        self.save();
        true
    }

    #[cfg(mobile)]
    pub fn beside(&self, name: &str) -> PathBuf {
        self.file.with_file_name(name)
    }

    pub fn server(&self) -> Option<&Server> {
        self.servers.get(self.active)
    }

    /// Without a position it is a new one, and in use from now on.
    pub fn put(&mut self, at: Option<usize>, server: Server) {
        match at.and_then(|i| self.servers.get_mut(i)) {
            Some(old) => *old = server,
            None => {
                self.servers.push(server);
                self.active = self.servers.len() - 1;
            }
        }
    }

    /// If it was the one in use, the first one takes over.
    pub fn remove(&mut self, at: usize) {
        if at >= self.servers.len() {
            return;
        }
        self.servers.remove(at);
        self.active = match at.cmp(&self.active) {
            std::cmp::Ordering::Less => self.active - 1,
            std::cmp::Ordering::Equal => 0,
            std::cmp::Ordering::Greater => self.active,
        };
    }

    pub fn save(&self) {
        if let Err(e) = self.write() {
            eprintln!("settings: {e}");
        }
    }

    fn write(&self) -> std::io::Result<()> {
        std::fs::create_dir_all(self.file.parent().unwrap_or(&self.file))?;
        let new = self.file.with_extension("new");
        let _ = std::fs::remove_file(&new);
        let mut options = std::fs::OpenOptions::new();
        options.write(true).create_new(true);
        #[cfg(unix)]
        std::os::unix::fs::OpenOptionsExt::mode(&mut options, 0o600);
        options.open(&new)?.write_all(&serde_json::to_vec_pretty(self)?)?;
        std::fs::rename(new, &self.file)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn server(host: &str) -> Server {
        Server { name: host.into(), place: "home".into(), link: Link::parse(&format!("http://{host}#t")).unwrap() }
    }

    #[test]
    fn one_word_that_can_be_said() {
        let mut s = Settings::default();
        assert!(s.call(" Büro 2 \"&?") && s.called == "büro2" && !s.call("büro2"));
        assert!(s.call(KIND) && s.called.is_empty() && !s.call(""));
    }

    #[test]
    fn the_one_in_use_stays_in_use() {
        let mut s = Settings::default();
        let used = |s: &Settings| s.server().map(|s| s.name.clone()).unwrap_or_default();
        for host in ["a", "b", "c"] {
            s.put(None, server(host));
            assert_eq!(used(&s), host, "a new one is used at once");
        }
        s.active = 1;
        s.put(Some(0), server("d"));
        assert_eq!(used(&s), "b");
        s.remove(2);
        assert_eq!(used(&s), "b");
        s.remove(0);
        assert_eq!(used(&s), "b");
        s.put(None, server("e"));
        s.remove(1);
        assert_eq!(used(&s), "b", "the first one takes over");
        s.remove(7);
        s.remove(0);
        assert_eq!(used(&s), "");
    }

    #[test]
    fn connected_by_the_installer() {
        let dir = std::env::temp_dir().join(format!("kiste-connect-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let leave = |url: &str, token: &str| {
            let text = format!(r#"{{"name": "", "place": "home", "link": {{"url": "{url}", "token": "{token}"}}}}"#);
            std::fs::write(dir.join("connect.json"), text).unwrap();
        };
        let start = || {
            let mut s = Settings::load(dir.join("settings.json"));
            s.connect();
            assert!(!dir.join("connect.json").exists());
            (s.active, s.servers.iter().map(|s| format!("{} {}", s.link.url, s.link.token)).collect::<Vec<_>>())
        };
        assert_eq!(start(), (0, vec![]));
        leave("http://a", "1");
        assert_eq!(start(), (0, vec!["http://a 1".into()]));
        leave("http://b", "2");
        assert_eq!(start(), (0, vec!["http://a 1".into(), "http://b 2".into()]), "the one in use stays in use");
        leave("http://a", "3");
        assert_eq!(start(), (0, vec!["http://a 3".into(), "http://b 2".into()]), "a new token, not a second one");
        std::fs::write(dir.join("connect.json"), "broken").unwrap();
        assert_eq!(start().1.len(), 2);
        std::fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn there_and_back_and_private() {
        let dir = std::env::temp_dir().join(format!("kiste-settings-{}", std::process::id()));
        let file = dir.join("settings.json");
        let mut s = Settings::load(file.clone());
        assert!(s.server().is_none() && !s.shortcut.is_empty() && !s.dictate.is_empty());
        s.put(None, server("a"));
        s.muted = true;
        s.save();
        s.save();
        let back = Settings::load(file.clone());
        assert!(back.server().unwrap().link == server("a").link && back.muted);
        #[cfg(unix)]
        assert_eq!(std::os::unix::fs::PermissionsExt::mode(&std::fs::metadata(&file).unwrap().permissions()) & 0o777, 0o600);
        std::fs::write(&file, "broken").unwrap();
        assert!(Settings::load(file.clone()).server().is_none());
        std::fs::write(&file, r#"{"link": {"url": "http://a", "token": "t"}, "muted": true}"#).unwrap();
        let old = Settings::load(file);
        assert!(old.muted && !old.dictate.is_empty() && old.server().unwrap().link == server("a").link, "the one server from before there could be several");
        std::fs::remove_dir_all(dir).unwrap();
    }
}
