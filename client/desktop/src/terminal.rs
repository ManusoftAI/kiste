//! Opens a terminal with the installer everybody can also start there. Its questions are in kiste/setup.py. At the end it leaves the
//! connection beside our settings, see `connect` in settings.rs.
//! KISTE_INSTALLER: another installer than that of the newest version, a file, to try it out.
use std::process::Command;

#[cfg(windows)]
pub fn set_up() -> std::io::Result<()> {
    use std::os::windows::process::CommandExt;
    // `start` gives it a window with a keyboard of its own, whatever we have. It stays open at the end, somebody may want to read it
    let what = match std::env::var("KISTE_INSTALLER") {
        Ok(file) => format!("-File \"{file}\""),
        Err(_) => "-Command \"irm https://raw.githubusercontent.com/ManusoftAI/kiste/main/install.ps1 | iex\"".into(),
    };
    Command::new("cmd")
        .raw_arg(format!("/c start \"Kiste\" powershell -NoProfile -ExecutionPolicy Bypass -NoExit {what}"))
        .env("KISTE_FROM_APP", "1")
        .creation_flags(0x0800_0000) // no window for cmd itself
        .spawn()
        .map(drop)
}

/// As a file, because the Terminal of a Mac opens one without asking for a permission, a command it does not.
#[cfg(not(windows))]
pub fn set_up() -> std::io::Result<()> {
    use std::os::unix::fs::PermissionsExt;
    let file = std::env::temp_dir().join("kiste-setup.command");
    std::fs::write(&file, script(std::env::var("KISTE_INSTALLER").ok().as_deref()))?;
    std::fs::set_permissions(&file, PermissionsExt::from_mode(0o700))?;
    let mut open = Command::new(if cfg!(target_os = "macos") { "open" } else { "x-terminal-emulator" });
    open.args(if cfg!(target_os = "macos") { ["-a", "Terminal"].as_slice() } else { ["-e"].as_slice() });
    open.arg(file).spawn().map(drop)
}

#[cfg(not(windows))]
fn script(installer: Option<&str>) -> String {
    let what = match installer {
        Some(file) => format!("bash '{}'", file.replace('\'', r"'\''")),
        None => "curl -fsSL https://raw.githubusercontent.com/ManusoftAI/kiste/main/install.sh | bash".into(),
    };
    format!("#!/bin/bash\nrm -f \"$0\"\nclear\nexport KISTE_FROM_APP=1\n{what}\n")
}

#[cfg(all(test, unix))]
mod tests {
    #[test]
    fn starts_the_installer_as_the_app() {
        let dir = std::env::temp_dir().join(format!("kiste-it's-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let (installer, script) = (dir.join("install.sh"), dir.join("setup.command"));
        std::fs::write(&installer, "echo \"from $KISTE_FROM_APP\"").unwrap();
        std::fs::write(&script, super::script(installer.to_str())).unwrap();
        let out = std::process::Command::new("bash").arg(&script).env("TERM", "dumb").output().unwrap();
        assert!(String::from_utf8_lossy(&out.stdout).ends_with("from 1\n"), "{out:?}");
        assert!(!script.exists(), "nothing is left behind");
        std::fs::remove_dir_all(dir).unwrap();
        assert!(super::script(None).contains("/install.sh | bash"));
    }
}

#[cfg(all(test, windows))]
mod tests {
    /// The window has a keyboard, otherwise nobody could answer.
    #[test]
    fn opens_a_window_that_can_ask() {
        let dir = std::env::temp_dir().join(format!("kiste setup {}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let (installer, said) = (dir.join("install.ps1"), dir.join("said.txt"));
        std::fs::write(&installer, "\"$env:KISTE_FROM_APP $([Console]::IsInputRedirected)\" | Set-Content \"$PSScriptRoot\\new.txt\"\nRename-Item \"$PSScriptRoot\\new.txt\" said.txt\n[Environment]::Exit(0)").unwrap();
        unsafe { std::env::set_var("KISTE_INSTALLER", &installer) };
        super::set_up().unwrap();
        for _ in 0..200 {
            if said.exists() {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(100));
        }
        assert_eq!(std::fs::read_to_string(&said).unwrap().trim(), "1 False");
        let _ = std::fs::remove_dir_all(dir);
    }
}
