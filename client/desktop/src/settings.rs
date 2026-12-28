//! A file only the user can read: the token is in it.
use kiste_core::{Devices, Link};
use serde::{Deserialize, Serialize};
use std::io::Write;
use std::path::PathBuf;

#[derive(Serialize, Deserialize)]
#[serde(default)]
pub struct Settings {
    pub link: Option<Link>,
    pub devices: Devices,
    pub shortcut: String,
    pub muted: bool,
    #[serde(skip)]
    file: PathBuf,
}

impl Default for Settings {
    fn default() -> Self {
        Settings { link: None, devices: Devices::default(), shortcut: "Control+Alt+KeyK".into(), muted: false, file: PathBuf::new() }
    }
}

impl Settings {
    pub fn load(file: PathBuf) -> Settings {
        let read = std::fs::read(&file).ok().and_then(|text| serde_json::from_slice::<Settings>(&text).ok());
        Settings { file, ..read.unwrap_or_default() }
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

    #[test]
    fn there_and_back_and_private() {
        let dir = std::env::temp_dir().join(format!("kiste-settings-{}", std::process::id()));
        let file = dir.join("settings.json");
        let mut s = Settings::load(file.clone());
        assert!(s.link.is_none() && !s.shortcut.is_empty());
        s.link = Link::parse("http://a:1#b");
        s.muted = true;
        s.save();
        s.save();
        let back = Settings::load(file.clone());
        assert!(back.link == s.link && back.muted);
        #[cfg(unix)]
        assert_eq!(std::os::unix::fs::PermissionsExt::mode(&std::fs::metadata(&file).unwrap().permissions()) & 0o777, 0o600);
        std::fs::write(&file, "broken").unwrap();
        assert!(Settings::load(file).link.is_none());
        std::fs::remove_dir_all(dir).unwrap();
    }
}
