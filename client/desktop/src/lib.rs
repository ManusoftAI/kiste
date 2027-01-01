//! The window, the symbol in the menu bar and the keys that work everywhere. Everything else is in kiste-core.
#[cfg(desktop)]
mod panel;
mod paste;
mod settings;
#[cfg(mobile)]
mod phone;
#[cfg(all(target_os = "ios", target_abi = "sim"))]
mod practice;
#[cfg(desktop)]
mod terminal;
#[cfg(desktop)]
mod tray;

#[cfg(desktop)]
use kiste_core::{Computer, Table};
use kiste_core::{Client, Command, Devices, Dictated, Engine, Hands, Outcome, Scribe, Failure, Link, Listing, MeetingView, Meetings, View};
use paste::Paste;
use serde::Serialize;
use settings::{Server, Settings};
use std::path::Path;
use std::sync::{Arc, Mutex, MutexGuard, OnceLock};
#[cfg(desktop)]
use std::time::Duration;
use tauri::{AppHandle, Emitter, Manager, State};
#[cfg(desktop)]
use tauri::{WebviewWindow, WindowEvent, menu::{Menu, MenuItem}, tray::TrayIconBuilder};
#[cfg(desktop)]
use tauri_plugin_autostart::ManagerExt;
#[cfg(desktop)]
use tauri_plugin_global_shortcut::{GlobalShortcutExt, ShortcutState};

#[derive(Clone)]
struct App {
    engine: Arc<Engine>,
    scribe: Arc<Scribe>,
    settings: Arc<Mutex<Settings>>,
    devices: Arc<Mutex<Devices>>,
    view: Arc<Mutex<View>>,
    meetings: Arc<Meetings>,
}

/// The window, as soon as there is one. The widget of a phone may be used long before.
static WINDOW: OnceLock<AppHandle> = OnceLock::new();

fn tell(event: &str, what: impl Serialize + Clone) {
    if let Some(window) = WINDOW.get() {
        let _ = window.emit(event, what);
    }
}

fn lock<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|e| e.into_inner())
}

/// What the settings show. Never a token.
#[derive(Serialize)]
struct Page {
    shortcut: String,
    dictate: String,
    correct: bool,
    chime: bool,
    /// None: this system cannot do it.
    from_box: Option<bool>,
    /// Empty: it is called what it is, `kind`.
    called: String,
    kind: &'static str,
    autostart: bool,
    on_top: bool,
    to_tray: bool,
    /// Program, window and target of the last dictation, for whoever writes one, see docs/targets.md. Only shown here.
    seen: Option<(String, String, String)>,
    microphones: Vec<(String, String)>,
    speakers: Vec<(String, String)>,
    devices: Devices,
    version: &'static str,
}

#[tauri::command]
fn act(what: &str, app: State<App>) {
    app.engine.send(match what {
        "down" => Command::Down,
        "up" => Command::Up,
        "dictate_down" => Command::DictateDown,
        "dictate_up" => Command::DictateUp,
        "stop" => Command::Stop,
        "undo" => Command::Undo,
        "home" => Command::Home,
        "gong" => Command::Gong,
        "pause" => Command::Pause,
        "new" => Command::New,
        "again" => Command::Again,
        "mute" => {
            let mut settings = lock(&app.settings);
            settings.muted = !settings.muted;
            settings.save();
            Command::Mute(settings.muted)
        }
        _ => return,
    });
}

/// While it is switched to the kids mode, everybody is answered like a child.
#[tauri::command]
fn kids(on: bool, app: State<App>) {
    app.engine.send(Command::Kids(on));
}

/// While it is switched to dictation, the list with the texts is there.
#[tauri::command]
fn dictates(on: bool, app: State<App>) {
    app.engine.send(Command::Dictates(on));
}

/// What is dictated from now on goes to this computer, empty: here.
#[tauri::command]
fn dictate_to(name: String, app: State<App>) {
    app.engine.send(Command::DictateTo(name));
}

/// The others that wait for a text, None: nobody knows.
#[tauri::command(async)]
fn computers(app: State<App>) -> Option<Vec<String>> {
    let at = lock(&app.settings).active;
    client_at(at, &app)?.computers().ok()
}

/// One from before, on another computer.
#[tauri::command(async)]
fn insert_there(id: &str, to: String, app: State<App>) -> bool {
    let at = lock(&app.settings).active;
    let fine = client_at(at, &app).is_some_and(|c| c.insert(id, &to).unwrap_or(false));
    if fine {
        app.engine.send(Command::DictateTo(to)); // it is still of use
    }
    fine
}

/// What this computer is called on the others. Returns what has become of it.
#[tauri::command(async)]
fn call_it(name: &str, app: State<App>) -> String {
    let mut settings = lock(&app.settings);
    if settings.call(name) {
        settings.save();
        app.engine.send(Command::Server(settings.server().map(|s| settings.client(&s.link))));
    }
    settings.called.clone()
}

/// None: this server does not know them, or does not answer.
#[tauri::command(async)]
fn dictations(app: State<App>) -> Option<serde_json::Value> {
    let at = lock(&app.settings).active;
    client_at(at, &app)?.dictations().ok()
}

#[tauri::command(async)]
fn forget_dictation(id: &str, app: State<App>) -> bool {
    let at = lock(&app.settings).active;
    client_at(at, &app).is_some_and(|c| c.forget_dictation(id).is_ok())
}

/// What was asked before, None: this server does not know that, or does not answer.
#[tauri::command(async)]
fn conversations(kids: bool, app: State<App>) -> Option<serde_json::Value> {
    let at = lock(&app.settings).active;
    client_at(at, &app)?.conversations(kids).ok()
}

#[tauri::command(async)]
fn conversation(id: &str, kids: bool, app: State<App>) -> Option<serde_json::Value> {
    let at = lock(&app.settings).active;
    client_at(at, &app)?.conversation(id, kids).ok()
}

/// The next question belongs to this one.
#[tauri::command(async)]
fn go_on(id: &str, kids: bool, app: State<App>) -> bool {
    let at = lock(&app.settings).active;
    client_at(at, &app).is_some_and(|c| c.go_on(id, kids).is_ok())
}

/// Reads an answer out again, the one of this job.
#[tauri::command]
fn read_again(job: String, app: State<App>) {
    app.engine.send(Command::Read(job));
}

/// Whether a field for text needs the keyboard, see panel.rs.
#[cfg(desktop)]
#[tauri::command]
fn typing(on: bool, window: WebviewWindow) {
    if on {
        panel::take_the_keys();
        let _ = window.set_focus();
    } else {
        panel::give_them_back();
    }
}

/// Where the cursor stands, as if it had just been dictated. False: it is only in the clipboard.
#[tauri::command(async)]
fn insert(text: &str, app: State<App>) -> bool {
    let program = Paste.here().ok();
    let at = lock(&app.settings).active; // on a line of its own: client_at needs the lock, too
    let client = client_at(at, &app);
    let place = program.zip(client).and_then(|(program, client)| app.scribe.look(&client, program, false));
    app.scribe.write(&Dictated { text: text.into(), ..Dictated::default() }, program, place.as_ref()) == Outcome::Written
}

#[tauri::command]
fn copy(text: &str) -> bool {
    Paste.copy(text)
}

/// About a meeting, as in `meetings:<id>`; without one that conversation is over.
#[tauri::command]
fn about(what: Option<String>, app: State<App>) {
    app.engine.send(Command::About(what));
}

#[tauri::command]
fn meeting(app: State<App>) -> MeetingView {
    app.meetings.view()
}

#[tauri::command]
fn record(on: bool, app: State<App>) {
    app.record(on);
}

impl App {
    fn record(&self, on: bool) {
        if on { self.meetings.record(lock(&self.settings).server().map(|s| s.link.url.clone())) } else { self.meetings.stop() }
    }
}

/// Async: the server may be far away.
#[tauri::command(async)]
fn meetings(app: State<App>) -> Option<Listing> {
    let at = lock(&app.settings).active;
    client_at(at, &app).map(|c| app.meetings.list(&c))
}

#[tauri::command]
fn view(app: State<App>) -> View {
    lock(&app.view).clone()
}

#[tauri::command(async)]
fn page(handle: AppHandle, app: State<App>) -> Page {
    let (microphones, speakers) = Devices::list();
    let settings = lock(&app.settings);
    Page {
        shortcut: settings.shortcut.clone(),
        dictate: settings.dictate.clone(),
        correct: !settings.literal,
        chime: settings.chime,
        from_box: cfg!(any(target_os = "macos", windows)).then_some(settings.from_box),
        called: settings.called.clone(),
        kind: settings::KIND,
        autostart: starts_itself(&handle),
        on_top: settings.on_top,
        to_tray: settings.to_tray,
        seen: app.scribe.seen().map(|(seen, target)| (seen.name, seen.title, target)),
        microphones,
        speakers,
        devices: settings.devices.clone(),
        version: env!("CARGO_PKG_VERSION"),
    }
}

#[cfg(desktop)]
fn starts_itself(handle: &AppHandle) -> bool {
    handle.autolaunch().is_enabled().unwrap_or(false)
}

#[cfg(mobile)]
fn starts_itself(_: &AppHandle) -> bool {
    false
}

#[derive(Serialize)]
struct Row {
    name: String,
    place: String,
    url: String,
}

/// All servers and which one is in use.
#[tauri::command]
fn servers(app: State<App>) -> (Vec<Row>, usize) {
    #[cfg(mobile)]
    phone::glance(); // the window looks whenever something has changed
    let settings = lock(&app.settings);
    let row = |s: &Server| Row { name: s.name.clone(), place: s.place.clone(), url: s.link.url.clone() };
    (settings.servers.iter().map(row).collect(), settings.active)
}

/// A new server, or a change to the one at this position; then without a text its connection stays as it is.
/// Errors have the same names as in View::error.
#[tauri::command(async)]
fn set_server(at: Option<usize>, name: &str, place: &str, text: &str, app: State<App>) -> Result<(), &'static str> {
    let old = at.and_then(|i| lock(&app.settings).servers.get(i).map(|s| s.link.clone()));
    let link = match old {
        Some(link) if text.trim().is_empty() => link,
        _ => {
            let link = Link::parse(text).ok_or("link")?;
            let new = lock(&app.settings).client(&link);
            new.check().map_err(|e| match e {
                Failure::Refused(401, _) => "token",
                Failure::Refused(..) => "refused",
                Failure::Unreachable(_) => "unreachable",
            })?;
            link
        }
    };
    let mut settings = lock(&app.settings);
    let before = settings.server().map(|s| s.link.clone());
    settings.put(at, Server { name: name.trim().into(), place: place.into(), link });
    settings.save();
    let now = settings.server().map(|s| s.link.clone());
    if now != before {
        app.engine.send(Command::Server(now.as_ref().map(|link| settings.client(link))));
        #[cfg(mobile)]
        phone::server(&app);
    }
    Ok(())
}

#[tauri::command]
fn use_server(at: usize, app: State<App>) {
    let mut settings = lock(&app.settings);
    if at != settings.active && at < settings.servers.len() {
        settings.active = at;
        settings.save();
        app.engine.send(Command::Server(settings.server().map(|s| settings.client(&s.link))));
        #[cfg(mobile)]
        phone::server(&app);
    }
}

/// The window knows what the servers are called, also those without a name.
#[tauri::command]
fn called(names: Vec<String>, app: State<App>) {
    let settings = lock(&app.settings);
    let all = settings.servers.iter().zip(names).enumerate().take(8).map(|(i, (s, name))| {
        serde_json::json!({"id": i + 1, "name": name, "place": if s.place == "other" { "" } else { &s.place }, "on": i == settings.active})
    });
    app.engine.send(Command::Servers(serde_json::Value::Array(all.collect()).to_string()));
}

/// What can be asked for by voice, as on the box, see `do` in docs/protocol.md.
const DOES: &str = if cfg!(any(target_os = "macos", windows)) {
    "server meeting.start open.meetings open.dictations open.settings open.home volume.up volume.down"
} else {
    "server meeting.start open.meetings open.dictations open.settings open.home"
};

/// After the answer has been read out. The window turns to the page.
fn do_it(what: &str, handle: &AppHandle) {
    match what {
        #[cfg(desktop)]
        "volume.up" | "volume.down" => louder(if what == "volume.up" { 12 } else { -12 }),
        "meeting.start" => {
            record(true, handle.state());
            show(handle); // nobody should be recorded without seeing it
        }
        "open.meetings" | "open.dictations" | "open.settings" | "open.home" => open(handle),
        _ => {
            if let Some(id) = what.strip_prefix("server.").and_then(|id| id.parse::<usize>().ok()).filter(|id| *id > 0) {
                use_server(id - 1, handle.state());
            }
        }
    }
    let _ = handle.emit("do", what);
}

/// The volume of the computer, in percent. Some devices have none, such as a screen: then nothing happens.
#[cfg(all(desktop, not(windows)))]
fn louder(by: i32) {
    std::thread::spawn(move || {
        let script = format!("set volume output volume ((output volume of (get volume settings)) + ({by}))");
        let _ = std::process::Command::new("osascript").args(["-e", &script]).output();
    });
}

/// With the keys for it, two percent each: then the system shows it as well.
#[cfg(windows)]
fn louder(by: i32) {
    use windows::Win32::UI::Input::KeyboardAndMouse::{VK_VOLUME_DOWN, VK_VOLUME_UP};
    let key = if by > 0 { VK_VOLUME_UP } else { VK_VOLUME_DOWN };
    for _ in 0..by.abs() / 2 {
        paste::press(&paste::tap(key));
    }
}

/// Sets up the server on this computer, in a terminal. `connect_later` notices when it is done.
#[cfg(desktop)]
#[tauri::command]
fn install() -> Result<(), String> {
    terminal::set_up().map_err(|e| e.to_string())
}

/// Whoever sets up the server, or types `kiste app`, leaves the connection beside our settings. Looking there costs next to nothing.
#[cfg(desktop)]
fn connect_later(handle: AppHandle) {
    std::thread::spawn(move || {
        loop {
            std::thread::sleep(Duration::from_secs(2));
            let app = handle.state::<App>();
            let mut settings = lock(&app.settings);
            let before = settings.server().map(|s| s.link.clone());
            if !settings.connect() {
                continue;
            }
            let now = settings.server().map(|s| s.link.clone());
            if now != before {
                app.engine.send(Command::Server(now.map(|link| settings.client(&link))));
            }
            drop(settings);
            let _ = handle.emit("connected", ());
        }
    });
}

/// The two buttons of the frame, which the window draws itself where the system cannot put its own over it.
#[cfg(desktop)]
#[tauri::command]
fn frame(what: &str, window: tauri::WebviewWindow, app: State<App>) -> tauri::Result<()> {
    if what == "close" || lock(&app.settings).to_tray { window.close() } else { window.minimize() }
}

/// Minimised by the system, with its button, its keys or a click on the taskbar.
#[cfg(desktop)]
fn minimised(window: &tauri::Window) {
    let to_tray = window.try_state::<App>().is_some_and(|app| lock(&app.settings).to_tray);
    if to_tray && window.is_minimized().unwrap_or(false) {
        // Hidden first: otherwise it would come back for a moment. And not minimised any more, or it would stay in the dock
        let _ = window.hide();
        let _ = window.unminimize();
        let _ = window.hide();
        let _ = window.emit("hidden", ());
    }
}

/// Somebody has clicked into the window.
#[cfg(desktop)]
#[tauri::command]
fn to_the_front() {
    panel::to_the_front();
}

/// The mouse has taken hold of the window, or moves it. Not async: this has to be the main thread.
#[cfg(desktop)]
#[tauri::command]
fn drag(begins: bool, window: tauri::WebviewWindow) {
    panel::drag(&window, begins);
}

#[tauri::command]
fn remove_server(at: usize, app: State<App>) {
    let mut settings = lock(&app.settings);
    let used = at == settings.active;
    settings.remove(at);
    settings.save();
    if used {
        app.engine.send(Command::Server(settings.server().map(|s| settings.client(&s.link))));
        #[cfg(mobile)]
        phone::server(&app);
    }
}

fn client_at(at: usize, app: &App) -> Option<Client> {
    let settings = lock(&app.settings);
    settings.servers.get(at).map(|s| settings.client(&s.link))
}

#[tauri::command(async)]
fn reachable(at: usize, app: State<App>) -> bool {
    client_at(at, &app).is_some_and(|c| c.reachable())
}

#[tauri::command(async)]
fn server_version(at: usize, app: State<App>) -> Option<String> {
    client_at(at, &app)?.version()
}

#[tauri::command(async)]
fn usage(fresh: bool, app: State<App>) -> Option<serde_json::Value> {
    let at = lock(&app.settings).active;
    client_at(at, &app)?.usage(fresh)
}

#[cfg(desktop)]
#[tauri::command]
fn on_top(on: bool, window: WebviewWindow, app: State<App>) -> tauri::Result<()> {
    window.set_always_on_top(on)?;
    let mut settings = lock(&app.settings);
    settings.on_top = on;
    settings.save();
    Ok(())
}

#[cfg(desktop)]
#[tauri::command]
fn to_tray(on: bool, app: State<App>) {
    let mut settings = lock(&app.settings);
    settings.to_tray = on;
    settings.save();
}

#[tauri::command]
fn choose(devices: Devices, app: State<App>) {
    *lock(&app.devices) = devices.clone();
    let mut settings = lock(&app.settings);
    settings.devices = devices;
    settings.save();
}

#[cfg(desktop)]
#[tauri::command]
fn autostart(on: bool, handle: AppHandle) -> bool {
    let auto = handle.autolaunch();
    let _ = if on { auto.enable() } else { auto.disable() };
    auto.is_enabled().unwrap_or(false)
}

/// Another key for "shortcut" (talk) or "dictate". If it is taken, the old one stays.
#[cfg(desktop)]
#[tauri::command]
fn shortcut(which: &str, keys: &str, handle: AppHandle, app: State<App>) -> bool {
    let mut settings = lock(&app.settings);
    let dictating = which == "dictate";
    let old = if dictating { settings.dictate.clone() } else { settings.shortcut.clone() };
    if keys == old {
        return true;
    }
    if bind(&handle, keys, dictating).is_err() {
        return false; // also if it is our other one
    }
    let _ = handle.global_shortcut().unregister(old.as_str());
    *if dictating { &mut settings.dictate } else { &mut settings.shortcut } = keys.into();
    settings.save();
    true
}

#[cfg(desktop)]
fn bind(handle: &AppHandle, keys: &str, dictating: bool) -> Result<(), tauri_plugin_global_shortcut::Error> {
    if handle.global_shortcut().is_registered(keys) {
        return Err(tauri_plugin_global_shortcut::Error::GlobalHotkey("taken".into()));
    }
    handle.global_shortcut().on_shortcut(keys, move |handle, _, event| {
        handle.state::<App>().engine.send(match (event.state(), dictating) {
            (ShortcutState::Pressed, false) => Command::Down,
            (ShortcutState::Released, false) => Command::Up,
            (ShortcutState::Pressed, true) => Command::DictateDown,
            (ShortcutState::Released, true) => Command::DictateUp,
        })
    })
}

/// A sound says when an answer is over.
#[tauri::command]
fn chime(on: bool, app: State<App>) {
    let mut settings = lock(&app.settings);
    settings.chime = on;
    settings.save();
    app.engine.send(Command::Chime(on));
}

#[tauri::command]
fn correct(on: bool, app: State<App>) {
    let mut settings = lock(&app.settings);
    settings.literal = !on;
    settings.save();
    app.engine.send(Command::Literal(!on));
}

/// What is dictated to the box appears here. Returns whether it is on.
#[tauri::command(async)]
fn from_box(on: bool, app: State<App>) -> bool {
    if on {
        let _ = Paste.here(); // now is the moment for the dialog of the system, not when the first text comes
    }
    let mut settings = lock(&app.settings);
    settings.from_box = on;
    settings.save();
    on
}

/// The window knows the language, so it brings the texts of the menu.
#[cfg(desktop)]
#[tauri::command]
fn menu(open: &str, new: &str, quit: &str, handle: AppHandle) -> tauri::Result<()> {
    if let Some(tray) = handle.tray_by_id("kiste") {
        tray.set_menu(Some(tray_menu(&handle, open, new, quit)?))?;
    }
    Ok(())
}

#[cfg(desktop)]
fn tray_menu(handle: &AppHandle, open: &str, new: &str, quit: &str) -> tauri::Result<Menu<tauri::Wry>> {
    let item = |id: &str, text: &str| MenuItem::with_id(handle, id, text, true, None::<&str>);
    Menu::with_items(handle, &[&item("open", open)?, &item("new", new)?, &item("quit", quit)?])
}

/// A phone has one window, and it is always the one that is seen.
#[cfg(mobile)]
fn open(_: &AppHandle) {}

#[cfg(mobile)]
fn show(_: &AppHandle) {}

#[cfg(desktop)]
fn show(handle: &AppHandle) {
    if let Some(window) = handle.get_webview_window("main") {
        let _ = window.show();
        panel::to_the_front();
    }
}

#[cfg(desktop)]
fn open(handle: &AppHandle) {
    if let Some(window) = handle.get_webview_window("main") {
        let _ = window.show();
        let _ = window.unminimize();
        panel::take_the_keys();
        let _ = window.set_focus();
    }
}

/// Everything but the window.
fn begin(config: &Path, data: &Path) -> App {
    let mut settings = Settings::load(config.join("settings.json"));
    settings.connect();
    let devices = Arc::new(Mutex::new(settings.devices.clone()));
    let view: Arc<Mutex<View>> = Arc::default();
    let seen = view.clone();
    let scribe = Scribe::new(Arc::new(Paste));
    #[cfg(desktop)]
    let (sound, table) = (Box::new(Computer::new(devices.clone())), Box::new(Table::new(devices.clone())));
    #[cfg(all(target_os = "ios", target_abi = "sim"))]
    let (sound, table) = practice::sound(config, &devices);
    #[cfg(all(mobile, not(target_abi = "sim")))]
    let (sound, table) = phone::sound(&devices);
    let engine = Engine::start(sound, scribe.clone(), settings.server().map(|s| settings.client(&s.link)), move |v| {
        let before = std::mem::replace(&mut *lock(&seen), v.clone());
        tell("view", v);
        #[cfg(mobile)]
        phone::changed(&before, v);
        // Whoever dictates looks at another program and would not learn what has become of the text
        if before.error != v.error
            && matches!(v.error.as_str(), "copied" | "unchanged" | "absent" | "access" | "old")
            && let Some(window) = WINDOW.get()
        {
            show(window);
        }
    });
    engine.send(Command::Acts(
        DOES,
        Box::new(move |what| {
            // Not on the thread of the engine: it must never wait for the settings
            let (what, Some(handle)) = (what.to_string(), WINDOW.get()) else { return };
            let _ = handle.run_on_main_thread(move || do_it(&what, handle));
        }),
    ));
    engine.send(Command::Mute(settings.muted));
    engine.send(Command::Literal(settings.literal));
    engine.send(Command::Chime(settings.chime));
    let settings = Arc::new(Mutex::new(settings));
    let servers = settings.clone();
    let meetings = Meetings::start(
        data.join("meetings"),
        table,
        Box::new(move |url| {
            let settings = lock(&servers);
            settings.servers.iter().find(|s| s.link.url == url).map(|s| settings.client(&s.link))
        }),
        move |v| {
            tell("meeting", v);
            #[cfg(mobile)]
            phone::meeting(v);
        },
        move |m| tell("news", m),
    );
    App { engine: Arc::new(engine), scribe, settings, devices, view, meetings: Arc::new(meetings) }
}

fn setup(app: &mut tauri::App) -> Result<(), Box<dyn std::error::Error>> {
    let handle = app.handle().clone();
    let _ = WINDOW.set(handle.clone());
    #[cfg(mobile)]
    let kiste = phone::kiste(&app.path().app_config_dir()?, &app.path().app_data_dir()?);
    #[cfg(desktop)]
    let kiste = begin(&app.path().app_config_dir()?, &app.path().app_data_dir()?);
    app.manage(kiste.clone());
    #[cfg(desktop)]
    of_computer(app, &kiste)?;
    Ok(())
}

/// The keys that work everywhere, the window among those of other programs, and what is dictated to the box.
#[cfg(desktop)]
fn of_computer(app: &tauri::App, kiste: &App) -> Result<(), Box<dyn std::error::Error>> {
    let handle = app.handle().clone();
    paste::watch(handle.clone());
    {
        let settings = lock(&kiste.settings);
        for (keys, dictating) in [(&settings.shortcut, false), (&settings.dictate, true)] {
            if let Err(e) = bind(&handle, keys, dictating) {
                eprintln!("shortcut {keys}: {e}");
            }
        }
        if let Some(window) = handle.get_webview_window("main") {
            panel::leaves_the_cursor(&window);
            window.set_zoom(0.5)?; // the 480 x 480 of the box on half as many points: its real size, and on a good screen no pixel is lost
            window.set_always_on_top(settings.on_top)?;
        }
    }
    connect_later(handle.clone());
    let writes = handle.clone();
    kiste_core::listen(kiste.scribe.clone(), move || {
        let app = writes.state::<App>();
        let settings = lock(&app.settings);
        let server = settings.server().filter(|_| settings.from_box)?;
        paste::untouched().map(|idle| (settings.client(&server.link), idle))
    });
    symbol(app)?;
    Ok(())
}

/// In the menu bar, or next to the clock.
#[cfg(desktop)]
fn symbol(app: &tauri::App) -> tauri::Result<()> {
    let handle = app.handle();
    let symbol = TrayIconBuilder::with_id("kiste")
        .icon(tray::white())
        .tooltip("Kiste")
        .menu(&tray_menu(handle, "Open", "New conversation", "Quit")?)
        .on_menu_event(|handle, event| match event.id().as_ref() {
            "open" => open(handle),
            "new" => handle.state::<App>().engine.send(Command::New),
            "quit" => handle.exit(0),
            _ => {}
        })
        .build(app)?;
    tray::follow(&symbol);
    Ok(())
}

#[cfg_attr(target_os = "android", tauri::mobile_entry_point)]
pub fn run() {
    let app = tauri::Builder::default();
    #[cfg(desktop)]
    let app = app
        .plugin(tauri_plugin_single_instance::init(|handle, _, _| open(handle)))
        .plugin(tauri_plugin_autostart::Builder::new().build())
        .plugin(tauri_plugin_global_shortcut::Builder::new().build())
        .on_window_event(|window, event| {
            // The keys work without the window, so closing it does not end the app
            match event {
                WindowEvent::CloseRequested { api, .. } => {
                    api.prevent_close();
                    let _ = window.hide();
                    let _ = window.emit("hidden", ());
                }
                WindowEvent::Resized(_) => minimised(window),
                WindowEvent::Focused(false) => panel::has_lost_them(),
                _ => {}
            }
        });
    app.invoke_handler(tauri::generate_handler![
            #[cfg(desktop)] install, #[cfg(desktop)] frame, #[cfg(desktop)] drag, #[cfg(desktop)] to_the_front, #[cfg(desktop)] typing, #[cfg(desktop)] on_top,
            #[cfg(desktop)] to_tray, #[cfg(desktop)] autostart, #[cfg(desktop)] shortcut, #[cfg(desktop)] menu,
            #[cfg(mobile)] phone::looks, #[cfg(mobile)] phone::sounds, #[cfg(mobile)] phone::offered, #[cfg(mobile)] phone::widget,
            act, about, dictates, dictate_to, computers, insert_there, call_it, kids, insert, called, dictations, forget_dictation, conversations, conversation, go_on, read_again, copy, meeting, record, meetings, view, page, servers, set_server, use_server, remove_server, reachable, server_version, usage, choose, correct, chime, from_box
        ])
        .setup(setup)
        .build(tauri::generate_context!())
        .expect("the app starts")
        .run(|_handle, _event| {
            #[cfg(target_os = "macos")]
            if let tauri::RunEvent::Reopen { .. } = _event {
                open(_handle);
            }
            #[cfg(target_os = "ios")] // Android tells phone.rs itself: here it says nothing if the link starts the app
            if let tauri::RunEvent::Opened { urls } = _event {
                phone::opened(&urls);
            }
        });
}
