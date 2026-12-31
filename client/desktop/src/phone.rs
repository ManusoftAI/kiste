//! What only a phone needs. Its widget is made by the system and cannot do anything itself: it shows what was written down for it, and
//! its buttons wake this program, without a window. So everything here also works before there is one.
//! The other side: client/ios.
use crate::{App, begin, lock};
use kiste_core::{Client, Command, Computer, Devices, MeetingView, Microphone, Need, Phase, Sound, State, Table, View};
use serde_json::{Value, json};
use std::ffi::{CStr, CString, c_char};
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};
use std::sync::{Arc, Mutex, OnceLock};
use std::time::{Duration, Instant};

type Tell = extern "C" fn(*const c_char);

static KISTE: OnceLock<App> = OnceLock::new();
/// Gets everything the widget shows, as JSON, whenever it changes.
static TELL: OnceLock<Tell> = OnceLock::new();
/// Whether the window is in front.
static SEEN: AtomicBool = AtomicBool::new(false);
static TOLD: Mutex<String> = Mutex::new(String::new());
static QUOTA: Mutex<Option<(Instant, Value)>> = Mutex::new(None);

/// Whoever comes first makes it: the window or the widget.
pub fn kiste(config: &Path, data: &Path) -> App {
    KISTE.get_or_init(|| begin(config, data)).clone()
}

fn now() -> Option<App> {
    KISTE.get().cloned()
}

fn client(app: &App) -> Option<Client> {
    let settings = lock(&app.settings);
    settings.server().map(|s| settings.client(&s.link))
}

fn text(c: *const c_char) -> String {
    if c.is_null() { String::new() } else { unsafe { CStr::from_ptr(c) }.to_string_lossy().into() }
}

/// The first thing the program does. `folder` is where Tauri keeps the settings as well.
#[unsafe(no_mangle)]
pub extern "C" fn kiste_begin(folder: *const c_char, tell: Tell) {
    let _ = TELL.set(tell);
    let folder = text(folder);
    quota(kiste(Path::new(&folder), Path::new(&folder)));
    glance();
}

/// Shows the window and never returns.
#[unsafe(no_mangle)]
pub extern "C" fn kiste_run() {
    crate::run();
}

/// What a button of the widget does. Returns at once, `tell` hears what becomes of it.
#[unsafe(no_mangle)]
pub extern "C" fn kiste_act(what: *const c_char) {
    let Some(app) = now() else { return };
    let what = text(what);
    match what.split_once(':').unwrap_or((&what, "")) {
        ("talk", _) => talk(&app),
        ("say", said) => app.engine.send(Command::Text(said.into())),
        ("stop", _) if app.meetings.view().phase == Phase::Recording => app.meetings.stop(),
        ("stop", _) => app.engine.send(Command::Stop),
        ("pause", _) => app.engine.send(Command::Pause),
        ("again", _) => app.engine.send(Command::Again),
        ("home", _) => app.engine.send(Command::Home),
        ("new", _) => {
            if !lock(&app.view).new {
                app.engine.send(Command::New);
            }
            app.engine.send(Command::Home);
        }
        ("mute", _) => {
            let mut settings = lock(&app.settings);
            settings.muted = !settings.muted;
            settings.save();
            app.engine.send(Command::Mute(settings.muted));
        }
        ("mode", mode @ ("ask" | "kids" | "dictation" | "meeting")) => {
            let mut settings = lock(&app.settings);
            settings.mode = mode.into();
            settings.save();
            app.engine.send(Command::Home); // the last answer does not wait in the next one
        }
        ("server", "next") => {
            let mut settings = lock(&app.settings);
            if settings.servers.len() > 1 {
                settings.active = (settings.active + 1) % settings.servers.len();
                settings.save();
                app.engine.send(Command::Server(settings.server().map(|s| settings.client(&s.link))));
                *lock(&QUOTA) = None;
                quota(app.clone());
                crate::tell("connected", ());
            }
        }
        ("read", _) => read(app.clone()),
        ("quota", _) => quota(app.clone()),
        ("seen", yes) => SEEN.store(yes == "yes", Relaxed),
        _ => {}
    }
    glance();
}

/// One tap begins, the next one sends, as with the key of the box.
fn talk(app: &App) {
    let mode = lock(&app.settings).mode.clone();
    if mode == "meeting" {
        return app.record(app.meetings.view().phase == Phase::Idle);
    }
    app.engine.send(Command::Kids(mode == "kids"));
    app.engine.send(Command::Dictates(true)); // a phone lets nobody write into other programs, the text is copied instead
    let (down, up) = if mode == "dictation" { (Command::DictateDown, Command::DictateUp) } else { (Command::Down, Command::Up) };
    app.engine.send(down);
    app.engine.send(up);
}

/// The last answer once more. The server knows which one that was, also if it was asked with the box.
fn read(app: App) {
    std::thread::spawn(move || {
        let kids = lock(&app.settings).mode == "kids";
        let job = client(&app).and_then(|c| {
            let id = c.conversations(kids).ok()?["conversations"][0]["id"].as_str()?.to_string();
            c.conversation(&id, kids).ok()?["turns"].as_array()?.last()?["job"].as_str().map(String::from)
        });
        if let Some(job) = job {
            app.engine.send(Command::Read(job));
        }
    });
}

fn quota(app: App) {
    if lock(&QUOTA).as_ref().is_some_and(|(at, _)| at.elapsed() < Duration::from_secs(60)) {
        return;
    }
    std::thread::spawn(move || {
        if let Some(news) = client(&app).and_then(|c| c.usage(false)) {
            *lock(&QUOTA) = Some((Instant::now(), news["limits"][0].clone()));
            glance();
        }
    });
}

pub fn changed(before: &View, v: &View) {
    // Nobody can insert it anywhere, so it waits in the clipboard
    if before.state == State::Writing && v.state == State::Done && !v.answer.is_empty() {
        copy(&v.answer.join(" "));
    }
    if before.state != v.state && matches!(v.state, State::Done | State::Speaking)
        && let Some(app) = now()
    {
        quota(app);
    }
    write(None);
}

pub fn meeting(m: &MeetingView) {
    write(Some(m));
}

/// Something else has changed.
pub fn glance() {
    write(None);
}

/// `meeting`: given by whoever is just changing it, and cannot be asked for it.
fn write(meeting: Option<&MeetingView>) {
    let (Some(tell), Some(app)) = (TELL.get(), KISTE.get()) else { return };
    let mut told = lock(&TOLD); // from here on nobody else, or an older one could come last
    let v = lock(&app.view).clone();
    let m = meeting.cloned().unwrap_or_else(|| app.meetings.view());
    let settings = lock(&app.settings);
    let server = settings.server().map(|s| json!({"name": s.name, "place": s.place, "many": settings.servers.len() > 1}));
    let news = json!({
        "state": v.state, "dictation": v.dictation, "question": v.question, "answer": v.answer, "part": v.read as usize,
        "error": v.error, "detail": v.detail, "paused": v.paused, "muted": v.muted, "fresh": v.new, "unsent": v.unsent,
        "mode": settings.mode, "design": settings.design, "server": server,
        "quota": lock(&QUOTA).as_ref().map(|(_, q)| q.clone()),
        "meeting": {"phase": m.phase, "error": m.error, "waiting": m.waiting},
    })
    .to_string();
    drop(settings);
    if *told != news {
        if let Ok(c) = CString::new(news.clone()) {
            tell(c.as_ptr());
        }
        *told = news;
    }
}

/// The widget gets the colours of the window.
#[tauri::command]
pub fn looks(design: String) {
    if let Some(app) = now() {
        let mut settings = lock(&app.settings);
        if settings.design != design {
            settings.design = design;
            settings.save();
        }
    }
    glance();
}

/// What the phone said when it was asked for the microphone, newest last. Whether it allows that without a window can only be seen on a real one.
#[tauri::command]
pub fn sounds() -> Vec<String> {
    now().and_then(|app| std::fs::read_to_string(lock(&app.settings).beside("sounds.txt")).ok()).map(|t| t.lines().map(String::from).collect()).unwrap_or_default()
}

fn note(line: String) {
    eprintln!("sound: {line}");
    let Some(app) = now() else { return };
    std::thread::spawn(move || {
        let file = lock(&app.settings).beside("sounds.txt");
        let mut lines: Vec<String> = std::fs::read_to_string(&file).unwrap_or_default().lines().map(String::from).collect();
        lines.push(line);
        let from = lines.len().saturating_sub(12);
        let _ = std::fs::write(file, lines[from..].join("\n"));
    });
}

pub fn sound(devices: &Arc<Mutex<Devices>>) -> (Box<dyn Sound>, Box<dyn Microphone>) {
    (Box::new(Computer::of_phone(devices.clone(), needs(0))), Box::new(Table::of_phone(devices.clone(), needs(1))))
}

/// Two may need sound at the same time: a question and a meeting. The phone gets to know what is needed most.
fn needs(who: usize) -> kiste_core::Phone {
    static ALL: Mutex<[Need; 2]> = Mutex::new([Need::Nothing; 2]);
    Box::new(move |need| {
        let mut all = lock(&ALL);
        let most = |all: &[Need; 2]| if all[0] > all[1] { all[0] } else { all[1] };
        let before = most(&all);
        all[who] = need;
        let after = most(&all);
        if before == after && after != Need::Microphone {
            return true;
        }
        let fine = session(after);
        if !fine {
            all[who] = Need::Nothing;
        }
        fine
    })
}

/// A program has to say what it wants before it listens or speaks. Other sound stops meanwhile and goes on afterwards.
#[cfg(target_os = "ios")]
fn session(need: Need) -> bool {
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
    let seen = if SEEN.load(Relaxed) { "in the app" } else { "in the background" };
    match &set {
        Ok(()) if need == Need::Microphone => note(format!("{need:?}, {seen}, {} ms", began.elapsed().as_millis())),
        Ok(()) => {}
        Err(e) => note(format!("{need:?}, {seen}, refused: {} {}", e.code(), e.localizedDescription())),
    }
    set.is_ok() || need != Need::Microphone
}

#[cfg(not(target_os = "ios"))]
fn session(_: Need) -> bool {
    true
}

#[cfg(target_os = "ios")]
pub fn copy(text: &str) -> bool {
    use objc2_foundation::NSString;
    use objc2_ui_kit::UIPasteboard;
    unsafe { UIPasteboard::generalPasteboard().setString(Some(&NSString::from_str(text))) };
    true
}

#[cfg(not(target_os = "ios"))]
pub fn copy(_: &str) -> bool {
    false
}
