#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]
//! The window, the symbol in the menu bar and the key that works everywhere. Everything else is in kiste-core.
mod settings;

use kiste_core::{Client, Command, Computer, Devices, Engine, Failure, Link, View};
use serde::Serialize;
use settings::Settings;
use std::sync::{Arc, Mutex, MutexGuard};
use tauri::menu::{Menu, MenuItem};
use tauri::tray::TrayIconBuilder;
use tauri::{AppHandle, Emitter, LogicalSize, Manager, State, WebviewWindow, WindowEvent};
use tauri_plugin_autostart::ManagerExt;
use tauri_plugin_global_shortcut::{GlobalShortcutExt, ShortcutState};

struct App {
    engine: Engine,
    settings: Mutex<Settings>,
    devices: Arc<Mutex<Devices>>,
    view: Arc<Mutex<View>>,
}

fn lock<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|e| e.into_inner())
}

fn client(link: &Link) -> Client {
    let name = if cfg!(target_os = "macos") { "mac" } else { std::env::consts::OS };
    Client::new(link.clone(), "desktop", name)
}

/// What the settings page shows. Never the token.
#[derive(Serialize)]
struct Page {
    server: String,
    shortcut: String,
    autostart: bool,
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
        "stop" => Command::Stop,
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

#[tauri::command]
fn view(app: State<App>) -> View {
    lock(&app.view).clone()
}

#[tauri::command(async)]
fn page(handle: AppHandle, app: State<App>) -> Page {
    let (microphones, speakers) = Devices::list();
    let settings = lock(&app.settings);
    Page {
        server: settings.link.as_ref().map(|l| l.url.clone()).unwrap_or_default(),
        shortcut: settings.shortcut.clone(),
        autostart: handle.autolaunch().is_enabled().unwrap_or(false),
        microphones,
        speakers,
        devices: settings.devices.clone(),
        version: env!("CARGO_PKG_VERSION"),
    }
}

/// Errors have the same names as in View::error.
#[tauri::command(async)]
fn connect(text: &str, app: State<App>) -> Result<String, &'static str> {
    let link = Link::parse(text).ok_or("link")?;
    let client = client(&link);
    client.check().map_err(|e| match e {
        Failure::Refused(401, _) => "token",
        Failure::Refused(..) => "refused",
        Failure::Unreachable(_) => "unreachable",
    })?;
    app.engine.send(Command::Server(Some(client)));
    let url = link.url.clone();
    let mut settings = lock(&app.settings);
    settings.link = Some(link);
    settings.save();
    Ok(url)
}

#[tauri::command]
fn choose(devices: Devices, app: State<App>) {
    *lock(&app.devices) = devices.clone();
    let mut settings = lock(&app.settings);
    settings.devices = devices;
    settings.save();
}

#[tauri::command]
fn autostart(on: bool, handle: AppHandle) -> bool {
    let auto = handle.autolaunch();
    let _ = if on { auto.enable() } else { auto.disable() };
    auto.is_enabled().unwrap_or(false)
}

/// Another key. If it is taken, the old one stays.
#[tauri::command]
fn shortcut(keys: &str, handle: AppHandle, app: State<App>) -> bool {
    let mut settings = lock(&app.settings);
    let _ = handle.global_shortcut().unregister_all();
    if handle.global_shortcut().register(keys).is_err() {
        let _ = handle.global_shortcut().register(settings.shortcut.as_str());
        return false;
    }
    settings.shortcut = keys.into();
    settings.save();
    true
}

/// The display of the box in its real size: its 480 x 480 on half as many points, so on a good screen no pixel is lost.
/// The settings need more room than that.
fn size(window: &WebviewWindow, settings: bool) -> tauri::Result<()> {
    let (width, height, zoom) = if settings { (360.0, 440.0, 0.8) } else { (240.0, 240.0, 0.5) };
    window.set_zoom(zoom)?;
    window.set_size(LogicalSize::new(width, height))
}

#[tauri::command]
fn room(settings: bool, window: WebviewWindow) -> tauri::Result<()> {
    size(&window, settings)
}

/// The window knows the language, so it brings the texts of the menu.
#[tauri::command]
fn menu(open: &str, new: &str, quit: &str, handle: AppHandle) -> tauri::Result<()> {
    if let Some(tray) = handle.tray_by_id("kiste") {
        tray.set_menu(Some(tray_menu(&handle, open, new, quit)?))?;
    }
    Ok(())
}

fn tray_menu(handle: &AppHandle, open: &str, new: &str, quit: &str) -> tauri::Result<Menu<tauri::Wry>> {
    let item = |id: &str, text: &str| MenuItem::with_id(handle, id, text, true, None::<&str>);
    Menu::with_items(handle, &[&item("open", open)?, &item("new", new)?, &item("quit", quit)?])
}

fn open(handle: &AppHandle) {
    if let Some(window) = handle.get_webview_window("main") {
        let _ = window.show();
        let _ = window.unminimize();
        let _ = window.set_focus();
    }
}

fn setup(app: &mut tauri::App) -> Result<(), Box<dyn std::error::Error>> {
    let handle = app.handle().clone();
    let settings = Settings::load(app.path().app_config_dir()?.join("settings.json"));
    let devices = Arc::new(Mutex::new(settings.devices.clone()));
    let view: Arc<Mutex<View>> = Arc::default();
    let (seen, window) = (view.clone(), handle.clone());
    let engine = Engine::start(Box::new(Computer::new(devices.clone())), settings.link.as_ref().map(client), move |v| {
        *lock(&seen) = v.clone();
        let _ = window.emit("view", v);
    });
    engine.send(Command::Mute(settings.muted));
    if let Err(e) = handle.global_shortcut().register(settings.shortcut.as_str()) {
        eprintln!("shortcut {}: {e}", settings.shortcut);
    }
    if let Some(window) = handle.get_webview_window("main") {
        size(&window, false)?;
    }
    app.manage(App { engine, settings: Mutex::new(settings), devices, view });

    TrayIconBuilder::with_id("kiste")
        .icon_templated(tauri::include_image!("icons/tray.png"))
        .tooltip("Kiste")
        .menu(&tray_menu(&handle, "Open", "New conversation", "Quit")?)
        .on_menu_event(|handle, event| match event.id().as_ref() {
            "open" => open(handle),
            "new" => handle.state::<App>().engine.send(Command::New),
            "quit" => handle.exit(0),
            _ => {}
        })
        .build(app)?;
    Ok(())
}

fn main() {
    tauri::Builder::default()
        .plugin(tauri_plugin_single_instance::init(|handle, _, _| open(handle)))
        .plugin(tauri_plugin_autostart::Builder::new().build())
        .plugin(
            tauri_plugin_global_shortcut::Builder::new()
                .with_handler(|handle, _, event| {
                    handle.state::<App>().engine.send(match event.state() {
                        ShortcutState::Pressed => Command::Down,
                        ShortcutState::Released => Command::Up,
                    })
                })
                .build(),
        )
        .invoke_handler(tauri::generate_handler![act, view, page, connect, choose, autostart, shortcut, menu, room])
        .setup(setup)
        .on_window_event(|window, event| {
            // The key works without the window, so closing it does not end the app
            if let WindowEvent::CloseRequested { api, .. } = event {
                api.prevent_close();
                let _ = window.hide();
            }
        })
        .build(tauri::generate_context!())
        .expect("the app starts")
        .run(|_handle, _event| {
            #[cfg(target_os = "macos")]
            if let tauri::RunEvent::Reopen { .. } = _event {
                open(_handle);
            }
        });
}
