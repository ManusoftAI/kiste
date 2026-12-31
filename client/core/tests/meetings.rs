//! Meetings from the microphone to the server, which here is only a small one, on a disk that is real.
use kiste_core::*;
use std::collections::{BTreeMap, VecDeque};
use std::fs;
use std::io::{BufRead, BufReader, Read, Write};
use std::net::{TcpListener, TcpStream};
use std::path::PathBuf;
use std::sync::{Arc, Mutex};
use std::thread::{self, sleep};
use std::time::{Duration, Instant};

type Shared<T> = Arc<Mutex<T>>;

// ---------------------------------------------------------------------- server

#[derive(Default)]
struct Kiste {
    /// meeting/file, in the order they came.
    files: Vec<(String, Vec<u8>)>,
    down: bool,
    /// What it says about every meeting: state and whether it is done.
    state: &'static str,
    done: bool,
}

fn serve() -> (Shared<Kiste>, Link) {
    let kiste: Shared<Kiste> = Arc::new(Mutex::new(Kiste { state: "waiting", ..Kiste::default() }));
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let link = Link::parse(&format!("http://{}/phone#secret", listener.local_addr().unwrap())).unwrap();
    let shared = kiste.clone();
    thread::spawn(move || {
        for stream in listener.incoming().flatten() {
            let kiste = shared.clone();
            thread::spawn(move || while one_call(&stream, &kiste).is_some() {});
        }
    });
    (kiste, link)
}

fn one_call(mut stream: &TcpStream, kiste: &Shared<Kiste>) -> Option<()> {
    let mut from = BufReader::new(stream);
    let mut line = String::new();
    from.read_line(&mut line).ok().filter(|n| *n > 0)?;
    let (mut length, mut head) = (0, String::new());
    while from.read_line(&mut head).ok()? > 2 {
        if let Some(n) = head.to_lowercase().strip_prefix("content-length: ") {
            length = n.trim().parse().ok()?;
        }
        head.clear();
    }
    let mut body = vec![0; length];
    from.read_exact(&mut body).ok()?;
    let mut k = kiste.lock().unwrap();
    if k.down {
        return None;
    }
    let path = line.split(' ').nth(1)?.split('?').next()?.to_string();
    let out = if line.starts_with("POST") {
        k.files.push((path.strip_prefix("/api/box/meetings/")?.into(), body));
        "{}".to_string()
    } else {
        let mut ids: Vec<&str> = k.files.iter().filter_map(|(f, _)| f.split('/').next()).collect();
        ids.dedup();
        let all: Vec<_> = ids.iter().map(|id| serde_json::json!({"id": id, "t": 5, "s": 1, "state": k.state, "days": 7, "title": "Budget", "done": k.done})).collect();
        serde_json::json!({ "meetings": all }).to_string()
    };
    write!(stream, "HTTP/1.1 200 X\r\nContent-Length: {}\r\n\r\n{out}", out.len()).ok()
}

// ---------------------------------------------------------------------- microphone

/// Every reading takes the next one. Nothing left: silence that is not perfect.
#[derive(Default)]
struct Ears {
    rates: VecDeque<u32>,
    comes: VecDeque<Option<Vec<f32>>>,
    deaf: bool,
}

struct Pretend(Shared<Ears>, u32);

impl Microphone for Pretend {
    fn open(&mut self) -> Result<u32, &'static str> {
        self.1 = self.0.lock().unwrap().rates.pop_front().ok_or("microphone")?;
        Ok(self.1)
    }
    fn read(&mut self) -> Option<Vec<f32>> {
        let mut ears = self.0.lock().unwrap();
        let quiet = if ears.deaf { 0.0 } else { 0.001 };
        ears.comes.pop_front().unwrap_or(Some(vec![quiet; self.1 as usize]))
    }
    fn level(&self) -> f32 {
        0.5
    }
    fn close(&mut self) {}
}

struct Room {
    meetings: Option<Meetings>,
    kiste: Shared<Kiste>,
    link: Link,
    ears: Shared<Ears>,
    news: Shared<Vec<String>>,
    folder: PathBuf,
}

fn room(rates: &[u32], comes: Vec<Option<Vec<f32>>>) -> Room {
    let mut room = closed_room(rates, comes);
    room.start();
    room
}

/// The app is not running yet.
fn closed_room(rates: &[u32], comes: Vec<Option<Vec<f32>>>) -> Room {
    let folder = std::env::temp_dir().join(format!("kiste-meetings-{:?}-{}", thread::current().id(), std::process::id()));
    let _ = fs::remove_dir_all(&folder);
    let (kiste, link) = serve();
    let ears = Arc::new(Mutex::new(Ears { rates: rates.to_vec().into(), comes: comes.into(), deaf: false }));
    Room { meetings: None, kiste, link, ears, news: Arc::default(), folder }
}

impl Room {
    fn client(&self) -> Client {
        Client::new(self.link.clone(), "desktop", "test").impatient()
    }

    fn start(&mut self) {
        let (link, news) = (self.link.clone(), self.news.clone());
        let clients = move |url: &str| (url == link.url).then(|| Client::new(link.clone(), "desktop", "test").impatient());
        self.meetings = Some(Meetings::start(
            self.folder.clone(),
            Box::new(Pretend(self.ears.clone(), 0)),
            Box::new(clients),
            |_| {},
            move |m| news.lock().unwrap().push(format!("{} {}", m.title, m.state)),
        ));
    }

    fn meetings(&self) -> &Meetings {
        self.meetings.as_ref().unwrap()
    }

    fn record(&self) {
        self.meetings().record(Some(self.link.url.clone()));
        self.until("recording", |r| r.meetings().view().phase == Phase::Recording);
    }

    fn until(&self, what: &str, test: impl Fn(&Room) -> bool) {
        let began = Instant::now();
        while !test(self) {
            assert!(began.elapsed() < Duration::from_secs(8), "never: {what}. {:?}", self.meetings().view());
            sleep(Duration::from_millis(10));
        }
    }

    fn arrived(&self) -> BTreeMap<String, Vec<u8>> {
        self.kiste.lock().unwrap().files.iter().map(|(f, d)| (f.split('/').nth(1).unwrap().to_string(), d.clone())).collect()
    }

    fn on_disk(&self) -> usize {
        fs::read_dir(&self.folder).map_or(0, |d| d.count())
    }
}

impl Drop for Room {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.folder);
    }
}

// ---------------------------------------------------------------------- stories

#[test]
fn from_the_table_to_the_transcript() {
    let r = room(&[16000], vec![Some(vec![0.25; 16000 * 299]), Some(vec![0.25; 16000 * 2])]);
    r.record();
    r.until("the second piece", |r| r.meetings().view().seconds >= 302);
    r.meetings().stop();
    r.until("sent", |r| r.arrived().contains_key("end.json"));
    r.until("saved", |r| r.meetings().view().phase == Phase::Idle);
    assert_eq!(r.meetings().view().error, "");
    let names: Vec<String> = r.kiste.lock().unwrap().files.iter().map(|(f, _)| f.split('/').nth(1).unwrap().into()).collect();
    assert_eq!(names, ["meta.json", "000.opus", "001.opus", "end.json"], "end.json comes last");
    let files = r.arrived();
    let (one, two) = (Clip::from_wav(&files["000.opus"]).unwrap(), Clip::from_wav(&files["001.opus"]).unwrap());
    assert_eq!((one.rate, two.rate), (16000, 16000));
    assert!(files["000.opus"].len() < 10 << 20, "the server takes no more");
    assert!((one.samples[16000 * 200] - 0.25).abs() < 0.01);
    let end: serde_json::Value = serde_json::from_slice(&files["end.json"]).unwrap();
    let ms = ((one.samples.len() + two.samples.len()) / 16) as i64;
    assert!((end["ms"].as_i64().unwrap() - ms).abs() < 2 && end["why"] == "user");

    // The copy stays until everything is written down
    sleep(Duration::from_millis(300));
    assert_eq!(r.on_disk(), 1);
    let list = r.meetings().list(&r.client());
    assert!(list.online && list.meetings.len() == 1 && list.meetings[0].state == "waiting");
    (r.kiste.lock().unwrap().state, r.kiste.lock().unwrap().done) = ("names", true);
    r.until("tidied up", |r| r.on_disk() == 0);
    assert_eq!(*r.news.lock().unwrap(), ["Budget names"]);
}

#[test]
fn without_a_server_it_waits_here() {
    let r = room(&[16000], vec![Some(vec![0.1; 16000 * 5])]);
    r.kiste.lock().unwrap().down = true;
    r.record();
    r.until("some seconds", |r| r.meetings().view().seconds >= 5);
    r.meetings().stop();
    r.until("saved", |r| r.meetings().view().phase == Phase::Idle && r.meetings().view().waiting == 1);
    let list = r.meetings().list(&r.client());
    assert!(!list.online && list.meetings.len() == 1 && list.meetings[0].s >= 5, "{list:?}");
    assert!(["here", "sending"].contains(&list.meetings[0].state.as_str()));
    r.kiste.lock().unwrap().down = false;
    r.until("sent", |r| r.arrived().contains_key("end.json"));
}

#[test]
fn deleted_at_the_server() {
    let r = room(&[16000], vec![Some(vec![0.1; 16000 * 5])]);
    r.record();
    r.until("some seconds", |r| r.meetings().view().seconds >= 5);
    r.meetings().stop();
    r.until("sent", |r| r.arrived().contains_key("end.json"));
    (r.kiste.lock().unwrap().state, r.kiste.lock().unwrap().done) = ("gone", true);
    r.until("gone here, too", |r| r.on_disk() == 0);
    assert!(r.news.lock().unwrap().is_empty());
}

#[test]
fn another_microphone_in_the_middle() {
    let r = room(&[48000, 24000], vec![Some(vec![0.1; 48000 * 4]), None, Some(vec![0.2; 24000 * 4])]);
    r.record();
    r.until("both", |r| r.meetings().view().seconds >= 8);
    r.meetings().stop();
    r.until("sent", |r| r.arrived().contains_key("end.json"));
    let files = r.arrived();
    let two = Clip::from_wav(&files["001.opus"]).unwrap();
    assert!((two.samples[16000 * 2] - 0.2).abs() < 0.01 && two.seconds() >= 4.0);
}

#[test]
fn the_app_died() {
    let mut r = closed_room(&[], vec![]);
    // As it is left behind: a finished piece, and one in the middle of a sample
    let dir = r.folder.join("abc");
    fs::create_dir_all(&dir).unwrap();
    fs::write(dir.join("meta.json"), r#"{"t":77}"#).unwrap();
    fs::write(dir.join("here.json"), format!(r#"{{"url":"{}"}}"#, r.link.url)).unwrap();
    fs::write(dir.join("000.opus"), Clip { rate: 16000, samples: vec![0.1; 16000] }.to_wav()).unwrap();
    fs::write(dir.join("001-48000.raw"), vec![1u8; 48000 * 2 * 3 + 1]).unwrap();
    fs::create_dir_all(r.folder.join("empty")).unwrap();
    r.start();
    r.until("sent", |r| r.arrived().contains_key("end.json"));
    let files = r.arrived();
    assert_eq!(Clip::from_wav(&files["001.opus"]).unwrap().seconds(), 3.0);
    assert_eq!(serde_json::from_slice::<serde_json::Value>(&files["end.json"]).unwrap(), serde_json::json!({"ms": 4000, "why": "broken"}));
    assert!(!r.folder.join("empty").exists());
}

#[test]
fn a_microphone_that_may_not_listen() {
    let r = room(&[16000], vec![]);
    r.ears.lock().unwrap().deaf = true;
    r.meetings().record(Some(r.link.url.clone()));
    r.until("said so", |r| r.meetings().view().error == "silent" && r.meetings().view().phase == Phase::Idle);
    assert!(r.on_disk() == 0 && r.meetings().view().seconds == 0);
    r.meetings().record(Some(r.link.url.clone()));
    r.until("none left", |r| r.meetings().view().error == "microphone");
    r.meetings().record(None);
    assert_eq!(r.meetings().view().error, "setup");
}

#[test]
fn never_to_another_server() {
    let r = room(&[16000], vec![Some(vec![0.1; 16000 * 5])]);
    r.meetings().record(Some("http://elsewhere".into()));
    r.until("some seconds", |r| r.meetings().view().seconds >= 5);
    r.meetings().stop();
    r.until("saved", |r| r.meetings().view().waiting == 1 && r.meetings().view().phase == Phase::Idle);
    sleep(Duration::from_millis(200));
    assert!(r.arrived().is_empty() && r.on_disk() == 1);
    assert!(r.meetings().list(&r.client()).meetings.is_empty(), "nor does it show there");
}

/// The disk is full, or the folder may not be written: it says so, and the next one may work again.
#[test]
fn nowhere_to_put_it() {
    let mut r = closed_room(&[16000, 16000], vec![]);
    fs::write(&r.folder, "a file where the folder should be").unwrap();
    r.start();
    r.meetings().record(Some(r.link.url.clone()));
    r.until("it says so", |r| r.meetings().view().error == "disk");
    fs::remove_file(&r.folder).unwrap();
    r.record();
    r.until("it is recorded", |r| r.meetings().view().seconds > 0);
    r.meetings().stop();
    r.until("it arrives", |r| r.arrived().contains_key("end.json"));
}

/// Closing the app ends the recording properly, and nothing of it is lost.
#[test]
fn the_app_is_closed_while_it_records() {
    let mut r = room(&[16000], vec![]);
    r.record();
    r.until("something is there", |r| r.meetings().view().seconds > 1);
    r.meetings = None;
    r.start();
    r.until("it arrives", |r| r.arrived().contains_key("end.json"));
    assert!(r.arrived().contains_key("000.opus"));
}
