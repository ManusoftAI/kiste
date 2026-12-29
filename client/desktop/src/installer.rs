//! Sets up the server on this computer from the window: first the installer everybody can also start in a terminal, then `kiste setup`,
//! whose questions come as lines of JSON, see `tell` in kiste/terminal.py. Nothing here knows a question.
use serde_json::{Value, json};
use std::io::{BufRead, BufReader, Read, Write};
use std::path::PathBuf;
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::{Arc, Mutex, MutexGuard};
use std::thread::spawn;

const SIGN: char = '\x1e';
#[cfg(windows)]
const PYTHON: &str = r".venv\Scripts\python.exe";
#[cfg(not(windows))]
const PYTHON: &str = ".venv/bin/python";

#[derive(Default)]
struct Running {
    child: Option<Child>,
    answers: Option<ChildStdin>,
    /// What the window shows, for one that comes back to it.
    last: Value,
    busy: bool,
}

#[derive(Clone, Default)]
pub struct Installer(Arc<Mutex<Running>>);

impl Installer {
    fn lock(&self) -> MutexGuard<'_, Running> {
        self.0.lock().unwrap_or_else(|e| e.into_inner())
    }

    pub fn last(&self) -> Value {
        self.lock().last.clone()
    }

    /// `news` gets every line for the window. The last one has `done` or `wrong`.
    pub fn start(&self, home: PathBuf, lang: &str, news: impl Fn(&Value) + Send + 'static) {
        if std::mem::replace(&mut self.lock().busy, true) {
            return;
        }
        let (me, lang) = (self.clone(), lang.to_string());
        spawn(move || {
            let tell = |v: Value| {
                me.lock().last = v.clone();
                news(&v);
            };
            tell(json!({"busy": "Getting the Kiste"}));
            let end = me.run(installer(), &tell).and_then(|_| me.run(setup(&home, &lang), &tell));
            let last = me.last();
            if last.get("done").is_none() && last.get("wrong").is_none() {
                tell(json!({"wrong": end.err().unwrap_or_default()}));
            }
            me.lock().busy = false;
        });
    }

    pub fn answer(&self, line: &Value) {
        if let Some(to) = &mut self.lock().answers {
            let _ = writeln!(to, "{line}").and_then(|_| to.flush());
        }
    }

    /// The questions end, and with them the setup. What is there stays, it goes on from there the next time.
    pub fn stop(&self) {
        let mut running = self.lock();
        running.answers = None;
        if let Some(child) = &mut running.child {
            let _ = child.kill();
        }
    }

    /// Err: the last thing it said.
    fn run(&self, mut command: Command, tell: &impl Fn(Value)) -> Result<(), String> {
        #[cfg(windows)]
        std::os::windows::process::CommandExt::creation_flags(&mut command, 0x0800_0000); // no black window
        command.env("KISTE_WINDOW", "1").env("PYTHONUTF8", "1").env("PYTHONUNBUFFERED", "1").env("NO_COLOR", "1");
        let mut child = command.stdin(Stdio::piped()).stdout(Stdio::piped()).stderr(Stdio::piped()).spawn().map_err(|e| e.to_string())?;
        let (out, err) = (child.stdout.take(), child.stderr.take());
        {
            let mut running = self.lock();
            running.answers = child.stdin.take();
            running.child = Some(child);
        }
        let said = Arc::new(Mutex::new(String::new()));
        let also = said.clone();
        let errors = spawn(move || err.map(|err| lines(err, |line| note(&also, line))));
        if let Some(out) = out {
            lines(out, |line| match line.strip_prefix(SIGN).map(serde_json::from_str) {
                Some(Ok(v)) => tell(v),
                _ => {
                    // How the two installers begin a new part
                    if let Some(part) = line.trim_start().strip_prefix("* ").or(line.strip_prefix("== ")) {
                        tell(json!({"busy": part}));
                    }
                    note(&said, line);
                }
            });
        }
        let _ = errors.join();
        let child = self.lock().child.take();
        let fine = child.is_some_and(|mut c| c.wait().is_ok_and(|s| s.success()));
        self.lock().answers = None;
        let said = said.lock().unwrap_or_else(|e| e.into_inner()).clone();
        if fine { Ok(()) } else { Err(said) }
    }
}

fn note(said: &Mutex<String>, line: &str) {
    let line = line.trim().trim_start_matches("ERROR:").trim();
    if !line.is_empty() {
        *said.lock().unwrap_or_else(|e| e.into_inner()) = line.chars().take(300).collect();
    }
}

/// Not `lines()`: that ends at the first letter that is not UTF-8.
fn lines(from: impl Read, mut each: impl FnMut(&str)) {
    let (mut from, mut line) = (BufReader::new(from), vec![]);
    while from.read_until(b'\n', &mut line).is_ok_and(|n| n > 0) {
        each(String::from_utf8_lossy(&line).trim_end());
        line.clear();
    }
}

/// KISTE_INSTALLER: another one than that of the newest version, a file, to try it out.
#[cfg(windows)]
fn installer() -> Command {
    let mut c = Command::new("powershell");
    c.args(["-NoProfile", "-ExecutionPolicy", "Bypass"]);
    match std::env::var("KISTE_INSTALLER") {
        Ok(file) => c.args(["-File", &file]),
        Err(_) => c.args(["-Command", "$ProgressPreference='SilentlyContinue'; irm https://raw.githubusercontent.com/ManusoftAI/kiste/main/install.ps1 | iex"]),
    };
    c
}

#[cfg(not(windows))]
fn installer() -> Command {
    let mut c = Command::new("bash");
    match std::env::var("KISTE_INSTALLER") {
        Ok(file) => c.arg(file),
        Err(_) => c.args(["-c", "set -o pipefail; curl -fsSL https://raw.githubusercontent.com/ManusoftAI/kiste/main/install.sh | bash"]),
    };
    c
}

fn setup(home: &std::path::Path, lang: &str) -> Command {
    let folder = std::env::var_os("KISTE_HOME").map_or_else(|| home.join("kiste"), PathBuf::from);
    let mut c = Command::new(folder.join(PYTHON));
    c.env("LANG", lang).args(["-m", "kiste", "setup"]).current_dir(folder);
    c
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;
    use std::sync::mpsc::channel;
    use std::time::Duration;

    #[test]
    fn asks_in_the_window() {
        let dir = std::env::temp_dir().join(format!("kiste-installer-{}", std::process::id()));
        std::fs::create_dir_all(dir.join("kiste/.venv/bin")).unwrap();
        let script = |name: &str, text: &str| {
            let file = dir.join(name);
            std::fs::write(&file, text).unwrap();
            std::fs::set_permissions(&file, std::os::unix::fs::PermissionsExt::from_mode(0o755)).unwrap();
            file
        };
        let first = script("install.sh", "echo; echo '== Python and packages'; [ \"$KISTE_WINDOW\" = 1 ]");
        script("kiste/.venv/bin/python", "#!/bin/sh\nprintf '\\036{\"ask\": \"on\"}\\n'; read a; echo chatter; [ \"$a\" = true ] && printf '\\036{\"done\": true}\\n' || { echo 'ERROR: no room left' >&2; exit 1; }\n");
        unsafe { std::env::set_var("KISTE_INSTALLER", &first) };
        for (answer, end) in [(true, json!({"done": true})), (false, json!({"wrong": "no room left"}))] {
            let (it, (tx, rx)) = (Installer::default(), channel());
            it.start(dir.clone(), "de", move |v| drop(tx.send(v.clone())));
            let next = || rx.recv_timeout(Duration::from_secs(10)).unwrap();
            assert_eq!([next(), next(), next()], [json!({"busy": "Getting the Kiste"}), json!({"busy": "Python and packages"}), json!({"ask": "on"})]);
            it.answer(&json!(answer));
            assert_eq!(next(), end);
            assert_eq!(it.last(), end);
        }
        std::fs::remove_dir_all(dir).unwrap();
    }
}
