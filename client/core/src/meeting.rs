//! Meetings: hours of sound go to the disk while they are recorded, piece by piece, and then to the server they were recorded
//! for. What becomes of them there: docs/protocol.md. The copy here goes when the server has written everything down.
//!
//! One folder each: meta.json, the pieces 000.opus … (WAV inside, the server looks at the content), end.json, and here.json, which
//! stays here. A piece that is not finished is 000-48000.raw, as the microphone gave it. If the app dies, it is finished at the next start.
use crate::server::{Client, Meeting};
use crate::sound::Clip;
use serde::{Deserialize, Serialize};
use std::fs::{self, File};
use std::io::{self, BufWriter, Write};
use std::path::{Path, PathBuf};
use std::sync::mpsc::{Receiver, RecvTimeoutError, Sender, channel};
use std::sync::{Arc, Mutex, MutexGuard};
use std::thread::{self, JoinHandle, sleep};
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

const RATE: u32 = 16000;
/// The box makes them of the same length. As WAV they just fit into what the server takes.
const PIECE_SECONDS: usize = 300;
/// A microphone that gives nothing for so long is gone, whether it says so or not.
const GONE: Duration = Duration::from_secs(3);
/// So much silence without the slightest noise at the beginning: the system does not let us listen.
const DEAF_SECONDS: f32 = 3.0;

/// The microphone of a meeting, besides the one for questions.
pub trait Microphone: Send {
    /// Its rate. Errors as in `Sound`.
    fn open(&mut self) -> Result<u32, &'static str>;
    /// What came since the last time, one channel. None: it is gone, open it again.
    fn read(&mut self) -> Option<Vec<f32>>;
    fn level(&self) -> f32;
    fn close(&mut self);
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum Phase {
    #[default]
    Idle,
    Recording,
    Saving,
}

#[derive(Clone, Debug, Default, PartialEq, Serialize)]
pub struct MeetingView {
    pub phase: Phase,
    /// Of this recording, or of the last one.
    pub seconds: u64,
    pub level: f32,
    /// "microphone", "silent", "disk", "setup"
    pub error: String,
    /// Those that are not at their server yet.
    pub waiting: usize,
    pub sending: bool,
}

/// What the list shows.
#[derive(Debug, Serialize)]
pub struct Listing {
    pub online: bool,
    pub meetings: Vec<Meeting>,
}

/// Only for this computer, the server never sees it.
#[derive(Default, Serialize, Deserialize)]
#[serde(default)]
struct Here {
    /// The server it was recorded for. It never goes to another one.
    url: String,
    /// How many of its files are there.
    sent: usize,
    all: bool,
    seconds: u64,
}

type Clients = dyn Fn(&str) -> Option<Client> + Send;
type Show = dyn Fn(&MeetingView) + Send + Sync;

pub struct Meetings {
    folder: PathBuf,
    tx: Sender<Option<String>>,
    view: Arc<Shown>,
}

struct Shown {
    view: Mutex<MeetingView>,
    show: Box<Show>,
}

impl Shown {
    fn change(&self, what: impl FnOnce(&mut MeetingView)) {
        let mut view = lock(&self.view);
        let before = view.clone();
        what(&mut view);
        if *view != before {
            (self.show)(&view);
        }
    }
}

fn lock<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|e| e.into_inner())
}

impl Meetings {
    /// `clients` finds the server for a url, if it is still known. `news`: one that was recorded here has been written down.
    pub fn start(
        folder: PathBuf,
        mic: Box<dyn Microphone>,
        clients: Box<Clients>,
        show: impl Fn(&MeetingView) + Send + Sync + 'static,
        news: impl Fn(&Meeting) + Send + 'static,
    ) -> Meetings {
        let view = Arc::new(Shown { view: Mutex::default(), show: Box::new(show) });
        let ((tx, wishes), (ready, look)) = (channel(), channel());
        let recorder = Recorder { folder: folder.clone(), mic, view: view.clone(), ready };
        thread::Builder::new().name("meeting".into()).spawn(move || recorder.run(wishes)).expect("a thread");
        let courier = Courier { folder: folder.clone(), clients, view: view.clone(), news: Box::new(news) };
        thread::Builder::new().name("courier".into()).spawn(move || courier.run(look)).expect("a thread");
        Meetings { folder, tx, view }
    }

    /// For this server, None: there is none yet.
    pub fn record(&self, url: Option<String>) {
        match url {
            Some(url) => drop(self.tx.send(Some(url))),
            None => self.view.change(|v| v.error = "setup".into()),
        }
    }

    pub fn stop(&self) {
        let _ = self.tx.send(None);
    }

    pub fn view(&self) -> MeetingView {
        lock(&self.view.view).clone()
    }

    /// All meetings of this server, newest first: those of the boxes as well, and what is still here.
    pub fn list(&self, client: &Client) -> Listing {
        let there = client.meetings(false);
        let online = there.is_ok();
        let mut meetings = there.unwrap_or_default();
        let mut sending = self.view().sending;
        for (dir, here) in finished(&self.folder).into_iter().filter(|(_, h)| h.url == client.link.url) {
            let id = name(&dir);
            // Sent and not in the list: deleted there, the courier will find out
            if meetings.iter().any(|m| m.id == id && here.all) || (here.all && online) {
                continue;
            }
            meetings.retain(|m| m.id != id); // half of it is there
            let state = if here.all { "waiting" } else if std::mem::take(&mut sending) { "sending" } else { "here" };
            meetings.push(Meeting { id, t: started(&dir), s: here.seconds, state: state.into(), days: -1, ..Meeting::default() });
        }
        meetings.sort_by(|a, b| b.t.cmp(&a.t).then_with(|| b.id.cmp(&a.id)));
        Listing { online, meetings }
    }
}

// ---------------------------------------------------------------------- files

fn name(dir: &Path) -> String {
    dir.file_name().unwrap_or_default().to_string_lossy().into()
}

/// Whole or not at all.
fn write(path: &Path, content: &[u8]) -> io::Result<()> {
    let part = path.with_extension("part");
    fs::write(&part, content)?;
    fs::rename(part, path)
}

fn json(path: &Path) -> serde_json::Value {
    fs::read(path).ok().and_then(|text| serde_json::from_slice(&text).ok()).unwrap_or_default()
}

fn started(dir: &Path) -> u64 {
    json(&dir.join("meta.json"))["t"].as_u64().unwrap_or(0)
}

fn here(dir: &Path) -> Here {
    serde_json::from_value(json(&dir.join("here.json"))).unwrap_or_default()
}

fn remember(dir: &Path, here: &Here) -> io::Result<()> {
    write(&dir.join("here.json"), &serde_json::to_vec(here)?)
}

fn folders(folder: &Path) -> Vec<PathBuf> {
    let mut all: Vec<_> = fs::read_dir(folder).into_iter().flatten().flatten().map(|e| e.path()).filter(|p| p.is_dir()).collect();
    all.sort_by_key(|dir| started(dir));
    all
}

/// Those that are not being recorded, oldest first.
fn finished(folder: &Path) -> Vec<(PathBuf, Here)> {
    folders(folder).into_iter().filter(|dir| dir.join("end.json").exists()).map(|dir| (dir.clone(), here(&dir))).collect()
}

/// What the server gets, in this order: with end.json it knows that nothing is missing.
fn files(dir: &Path) -> Vec<String> {
    let mut pieces: Vec<String> = fs::read_dir(dir).into_iter().flatten().flatten().map(|e| e.file_name().to_string_lossy().into()).collect();
    pieces.retain(|name| name.ends_with(".opus"));
    pieces.sort();
    [vec!["meta.json".into()], pieces, vec!["end.json".into()]].concat()
}

/// 000-48000.raw becomes 000.opus.
fn finish_piece(raw: &Path) -> io::Result<()> {
    let stem = raw.file_stem().unwrap_or_default().to_string_lossy().into_owned();
    let (number, rate) = stem.split_once('-').and_then(|(n, r)| Some((n, r.parse().ok()?))).ok_or(io::ErrorKind::InvalidData)?;
    let data = fs::read(raw)?;
    let samples = data.as_chunks::<2>().0.iter().map(|b| i16::from_le_bytes(*b) as f32 / 32768.0).collect::<Vec<_>>();
    if !samples.is_empty() {
        write(&raw.with_file_name(format!("{number}.opus")), &Clip { rate, samples }.at_rate(RATE).to_wav())?;
    }
    fs::remove_file(raw)
}

/// Its length is that of the pieces: the server compares it with what it has understood.
fn finish(dir: &Path, why: &str) -> io::Result<()> {
    let raws = fs::read_dir(dir)?.flatten().map(|e| e.path()).filter(|p| p.extension().is_some_and(|e| e == "raw"));
    for raw in raws.collect::<Vec<_>>() {
        finish_piece(&raw)?; // the app or the disk gave up in the middle of it
    }
    let bytes: u64 = files(dir).iter().filter(|f| f.ends_with(".opus")).map(|f| fs::metadata(dir.join(f)).map_or(0, |m| m.len().saturating_sub(44))).sum();
    if bytes == 0 {
        return fs::remove_dir_all(dir); // nothing was recorded
    }
    let ms = bytes * 1000 / 2 / RATE as u64;
    remember(dir, &Here { seconds: ms / 1000, ..here(dir) })?;
    write(&dir.join("end.json"), serde_json::json!({"ms": ms, "why": why}).to_string().as_bytes())
}

/// What the app was recording when it died.
fn repair(folder: &Path) {
    for dir in folders(folder).into_iter().filter(|dir| !dir.join("end.json").exists()) {
        if let Err(e) = finish(&dir, "broken") {
            eprintln!("meeting: {}: {e}", dir.display());
        }
    }
}

// ---------------------------------------------------------------------- recording

struct Recorder {
    folder: PathBuf,
    mic: Box<dyn Microphone>,
    view: Arc<Shown>,
    /// To the courier: there is something to send.
    ready: Sender<()>,
}

struct Piece {
    path: PathBuf,
    file: BufWriter<File>,
    rate: u32,
    samples: usize,
}

impl Piece {
    fn new(dir: &Path, number: usize, rate: u32) -> io::Result<Piece> {
        let path = dir.join(format!("{number:03}-{rate}.raw"));
        Ok(Piece { file: BufWriter::new(File::create(&path)?), path, rate, samples: 0 })
    }

    fn add(&mut self, samples: &[f32]) -> io::Result<()> {
        for s in samples {
            self.file.write_all(&((s.clamp(-1.0, 1.0) * 32767.0) as i16).to_le_bytes())?;
        }
        self.samples += samples.len();
        self.file.flush() // a crash costs a moment, not a piece
    }

    /// In a thread of its own: five minutes take a moment, and the clock goes on.
    fn end(self) -> JoinHandle<io::Result<()>> {
        thread::spawn(move || {
            drop(self.file);
            finish_piece(&self.path)
        })
    }
}

/// Why a recording ends, for end.json and for the window.
enum End {
    Stopped,
    Error(&'static str),
    /// The app ends.
    Quit,
}

impl Recorder {
    fn run(mut self, wishes: Receiver<Option<String>>) {
        repair(&self.folder);
        let _ = self.ready.send(());
        while let Ok(wish) = wishes.recv() {
            let Some(url) = wish else { continue };
            self.view.change(|v| *v = MeetingView { phase: Phase::Recording, waiting: v.waiting, sending: v.sending, ..MeetingView::default() });
            let dir = self.folder.join(uuid::Uuid::new_v4().simple().to_string());
            let mut work = Vec::new();
            let mut end = self.record(&dir, url, &wishes, &mut work);
            self.mic.close();
            self.view.change(|v| (v.phase, v.level) = (Phase::Saving, 0.0));
            for piece in work {
                if let Ok(Err(e)) = piece.join() {
                    end = Err(e);
                }
            }
            let (why, error) = match end {
                Ok(End::Stopped) => ("user", ""),
                Ok(End::Quit) => ("quit", ""),
                Ok(End::Error(what)) => (what, what),
                Err(e) => {
                    eprintln!("meeting: {e}");
                    ("disk", "disk")
                }
            };
            if error == "silent" {
                let _ = fs::remove_dir_all(&dir);
            }
            if dir.exists()
                && let Err(e) = finish(&dir, why)
            {
                eprintln!("meeting: {e}"); // the next start tries again
            }
            let _ = self.ready.send(());
            let nothing = !dir.exists();
            self.view.change(|v| {
                (v.phase, v.error) = (Phase::Idle, error.into());
                if nothing {
                    v.seconds = 0;
                }
            });
        }
    }

    fn record(&mut self, dir: &Path, url: String, wishes: &Receiver<Option<String>>, work: &mut Vec<JoinHandle<io::Result<()>>>) -> io::Result<End> {
        let Ok(rate) = self.mic.open() else { return Ok(End::Error("microphone")) };
        fs::create_dir_all(dir)?;
        let now = SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_secs());
        write(&dir.join("meta.json"), serde_json::json!({"t": now, "piece_s": PIECE_SECONDS}).to_string().as_bytes())?;
        remember(dir, &Here { url, ..Here::default() })?;
        let (mut number, mut before, mut noise) = (0, 0.0, false);
        let mut piece = Piece::new(dir, number, rate)?;
        let (mut last, mut open) = (Instant::now(), true);
        loop {
            let end = match wishes.recv_timeout(Duration::from_millis(100)) {
                Ok(None) => Some(End::Stopped),
                Err(RecvTimeoutError::Disconnected) => Some(End::Quit),
                Ok(Some(_)) | Err(RecvTimeoutError::Timeout) => None,
            };
            let samples = if open { self.mic.read() } else { None };
            if let Some(samples) = &samples
                && !samples.is_empty()
            {
                last = Instant::now();
                noise |= samples.iter().any(|s| s.abs() > 1e-6);
                piece.add(samples)?;
            }
            let seconds = before + piece.samples as f32 / piece.rate as f32;
            let level = (self.mic.level() * 50.0).round() / 50.0;
            self.view.change(|v| (v.seconds, v.level) = (seconds as u64, level));
            if let Some(end) = end {
                work.push(piece.end());
                return Ok(end);
            }
            if !noise && seconds > DEAF_SECONDS {
                return Ok(End::Error("silent"));
            }
            let lost = samples.is_none() || last.elapsed() > GONE;
            if lost {
                // Unplugged, or the computer slept: go on with whatever is there now, and keep trying
                self.mic.close();
                open = false;
                last = Instant::now();
                match self.mic.open() {
                    Ok(rate) => {
                        open = true;
                        if piece.samples == 0 {
                            fs::remove_file(&piece.path)?;
                        } else {
                            number += 1;
                            before = seconds;
                            work.push(piece.end());
                        }
                        piece = Piece::new(dir, number, rate)?;
                    }
                    Err(_) => sleep(Duration::from_millis(400)),
                }
            } else if piece.samples >= PIECE_SECONDS * piece.rate as usize {
                number += 1;
                before = seconds;
                let next = Piece::new(dir, number, piece.rate)?;
                let full = std::mem::replace(&mut piece, next);
                work.push(full.end());
            }
        }
    }
}

// ---------------------------------------------------------------------- to the server

struct Courier {
    folder: PathBuf,
    clients: Box<Clients>,
    view: Arc<Shown>,
    news: Box<dyn Fn(&Meeting) + Send>,
}

impl Courier {
    fn run(self, look: Receiver<()>) {
        if look.recv().is_err() {
            return;
        }
        loop {
            let pause = self.round();
            if let Err(RecvTimeoutError::Disconnected) = look.recv_timeout(pause) {
                return;
            }
        }
    }

    /// Returns when to look again.
    fn round(&self) -> Duration {
        let mut pause = Duration::from_secs(3600);
        let mut left = 0;
        for (dir, mut here) in finished(&self.folder) {
            let client = (self.clients)(&here.url);
            let sent = here.all || client.as_ref().is_some_and(|c| self.send(c, &dir, &mut here));
            if !sent {
                left += 1;
            }
            // Written down an hour takes 10 to 20 minutes, a short one seconds
            let soon = client.as_ref().map_or(Duration::from_secs(30), |c| c.pause * if sent { 10 } else { 30 });
            if !(sent && client.is_some_and(|c| self.written(&c, &dir))) {
                pause = pause.min(soon);
            }
        }
        self.view.change(|v| (v.sending, v.waiting) = (false, left));
        pause
    }

    fn send(&self, client: &Client, dir: &Path, here: &mut Here) -> bool {
        for (n, file) in files(dir).iter().enumerate().skip(here.sent) {
            self.view.change(|v| (v.sending, v.waiting) = (true, v.waiting.max(1)));
            let done = fs::read(dir.join(file)).map_err(|e| e.to_string()).and_then(|data| client.piece(&name(dir), file, &data).map_err(|e| format!("{e:?}")));
            if let Err(e) = done {
                eprintln!("meeting: {file} was not sent: {e}");
                return false;
            }
            here.sent = n + 1;
            here.all = file == "end.json";
            let _ = remember(dir, here);
        }
        here.all
    }

    /// Has the server finished it, or was it deleted there? Then the copy here goes.
    fn written(&self, client: &Client, dir: &Path) -> bool {
        let id = name(dir);
        let Ok(all) = client.meetings(true) else { return false };
        let Some(meeting) = all.into_iter().find(|m| m.id == id && m.done) else { return false };
        if fs::remove_dir_all(dir).is_err() {
            return false;
        }
        if meeting.state != "gone" {
            (self.news)(&meeting);
        }
        true
    }
}
