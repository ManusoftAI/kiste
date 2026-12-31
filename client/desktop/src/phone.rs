//! What only a phone needs. Its widget is made by the system and cannot do anything itself: it shows what was written down for it, and
//! its buttons wake this program, without a window. So everything here also works before there is one.
//! The other side: client/ios and client/android.
use crate::{App, begin, lock};
use kiste_core::{Client, Command, Computer, Devices, MeetingView, Microphone, Need, Phase, Sound, State, Table, View};
use serde_json::{Value, json};
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};
use std::sync::{Arc, Mutex, OnceLock};
use std::time::{Duration, Instant};

#[cfg(target_os = "ios")]
#[path = "phone_ios.rs"]
mod system;
#[cfg(target_os = "android")]
#[path = "phone_android.rs"]
mod system;
pub use system::{copy, pin};
use system::session;

static KISTE: OnceLock<App> = OnceLock::new();
/// Gets everything the widget shows, as JSON, whenever it changes.
static TELL: OnceLock<fn(String)> = OnceLock::new();
/// Whether the window is in front.
static SEEN: AtomicBool = AtomicBool::new(false);
/// A connection out of a link, until the window has shown it.
static OFFERED: Mutex<Option<String>> = Mutex::new(None);
static TOLD: Mutex<String> = Mutex::new(String::new());
/// What the recorder said last. It says so while nobody else can ask it, so asking it in glance() would have both wait for each other.
static MEETING: Mutex<Option<MeetingView>> = Mutex::new(None);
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

/// The first thing the program does. `folder` is where Tauri keeps the settings as well.
fn wake(folder: &str, tell: fn(String)) {
    let _ = TELL.set(tell);
    quota(kiste(Path::new(folder), Path::new(folder)));
    glance();
}

/// What a button of the widget does. Returns at once, `tell` hears what becomes of it.
fn act(what: &str) {
    let Some(app) = now() else { return };
    match what.split_once(':').unwrap_or((what, "")) {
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
                server(&app);
                crate::tell("connected", ());
            }
        }
        ("open", link) => opened(&link.parse().into_iter().collect::<Vec<tauri::Url>>()),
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
    let phase = app.meetings.view().phase;
    if mode == "meeting" || phase == Phase::Recording { // the window may have begun it, whatever the widget is set to
        return app.record(phase == Phase::Idle);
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

/// Another one is asked from now on: its quota is another one too.
pub fn server(app: &App) {
    *lock(&QUOTA) = None;
    quota(app.clone());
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
    glance();
}

pub fn meeting(m: &MeetingView) {
    *lock(&MEETING) = Some(m.clone());
    glance();
}

/// Something else has changed.
pub fn glance() {
    let (Some(tell), Some(app)) = (TELL.get(), KISTE.get()) else { return };
    let mut told = lock(&TOLD); // from here on nobody else, or an older one could come last
    let v = lock(&app.view).clone();
    let m = lock(&MEETING).clone().unwrap_or_default();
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
        tell(news.clone());
        *told = news;
    }
}

/// The page of `kiste phone` hands over the connection: kiste://connect?link=http%3A%2F%2F… Any page could do that, so it is only filled in,
/// and whoever holds the phone sees where it leads and has to say yes.
pub fn opened(urls: &[tauri::Url]) {
    let link = urls.iter().filter(|u| u.scheme() == "kiste").find_map(|u| u.query_pairs().find(|(name, _)| name == "link").map(|(_, link)| link.into_owned()));
    if let Some(link) = link.filter(|l| kiste_core::Link::parse(l).is_some()) {
        *lock(&OFFERED) = Some(link);
        crate::tell("offered", ());
    }
}

/// Puts the widget onto the Home Screen. False: only the owner of the phone can do that.
#[tauri::command(async)]
pub fn widget() -> bool {
    pin()
}

/// (address, all of it)
#[tauri::command]
pub fn offered() -> Option<(String, String)> {
    let text = lock(&OFFERED).take()?;
    Some((kiste_core::Link::parse(&text)?.url, text))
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

fn seen() -> &'static str {
    if SEEN.load(Relaxed) { "in the app" } else { "in the background" }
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
