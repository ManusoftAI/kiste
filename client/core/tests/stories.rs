//! Whole conversations: the real engine and client against a small server and a sound that only pretends.
use kiste_core::*;
use std::collections::{HashMap, VecDeque};
use std::io::{BufRead, BufReader, Read, Write};
use std::net::{TcpListener, TcpStream};
use std::sync::{Arc, Mutex};
use std::thread::{self, sleep};
use std::time::{Duration, Instant};

fn ms(n: u64) -> Duration {
    Duration::from_millis(n)
}

// ---------------------------------------------------------------------- server

/// How the server answers one question. Part n of question q is a sound of q * 100 + n samples, so it can be told apart.
#[derive(Clone, Default)]
struct Script {
    parts: usize,
    /// Until the first part is there.
    think: u64,
    empty: bool,
    /// It began with "Dictate".
    dictated: &'static str,
    /// What to do after the answer.
    wants: &'static str,
    refuse: u16,
}

struct Job {
    script: Script,
    number: usize,
    at: Instant,
}

#[derive(Default)]
struct Kiste {
    scripts: VecDeque<Script>,
    jobs: HashMap<String, Job>,
    asked: Vec<HashMap<String, String>>,
    fetched: Vec<usize>,
    /// The other computer that takes what is dictated for it.
    there: &'static str,
    sent_to: Vec<String>,
    /// What the next dictations become: text or an error.
    texts: VecDeque<Result<&'static str, u16>>,
    dictated: Vec<String>,
    /// Dictated to the box: id and text for this computer, and what it says has become of them.
    wanted: VecDeque<(&'static str, Option<&'static str>)>,
    taken: Option<&'static str>,
    done: Vec<String>,
    down: bool,
}

type Shared<T> = Arc<Mutex<T>>;

fn serve(scripts: &[Script]) -> (Shared<Kiste>, Link) {
    let kiste: Shared<Kiste> = Arc::new(Mutex::new(Kiste { scripts: scripts.to_vec().into(), ..Kiste::default() }));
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

fn one_call(stream: &TcpStream, kiste: &Shared<Kiste>) -> Option<()> {
    if kiste.lock().unwrap().down {
        return None;
    }
    let mut from = BufReader::new(stream);
    let mut line = String::new();
    from.read_line(&mut line).ok().filter(|n| *n > 0)?;
    let path = line.split(' ').nth(1)?.to_string();
    let (mut length, mut token) = (0, false);
    loop {
        let mut head = String::new();
        from.read_line(&mut head).ok()?;
        let head = head.trim();
        if head.is_empty() {
            break;
        }
        let (name, value) = head.split_once(": ")?;
        match name.to_lowercase().as_str() {
            "content-length" => length = value.parse().ok()?,
            "authorization" => token = value == "Bearer secret",
            _ => {}
        }
    }
    let mut body = vec![0; length];
    from.read_exact(&mut body).ok()?;
    let (code, out) = if path == "/health" {
        // The token must not go there: it may be a stranger
        (if token { 500 } else { 200 }, b"{}".to_vec())
    } else if path == "/api/version" && token {
        (200, br#"{"version":"0.3.0 (1a2b3c4)"}"#.to_vec())
    } else if token { answer(&path, &body, kiste) } else { (401, br#"{"error":"wrong token"}"#.to_vec()) };
    let mut stream = stream;
    write!(stream, "HTTP/1.1 {code} X\r\nContent-Length: {}\r\n\r\n", out.len()).ok()?;
    stream.write_all(&out).ok()
}

fn answer(path: &str, body: &[u8], kiste: &Shared<Kiste>) -> (u16, Vec<u8>) {
    if path.starts_with("/api/dictate") {
        assert!(Clip::from_wav(body).is_some());
        let mut k = kiste.lock().unwrap();
        k.dictated.push(if path.contains("&literal=1") { "literal" } else { "corrected" }.into());
        assert!(path.contains("?id=") && path.contains("&device="));
        let to = path.split_once("&insert=1&to=").map_or("", |(_, to)| to);
        k.sent_to.push(to.into());
        let inserted = if !to.is_empty() && to == k.there { to } else { "" }.to_string();
        let next = k.texts.pop_front().unwrap_or(Err(404));
        drop(k);
        sleep(ms(50));
        return match next {
            Ok(text) if text.contains(':') => {
                let (change, text) = text.split_once(':').unwrap();
                (200, serde_json::json!({"text": text, "change": change}).to_string().into_bytes())
            }
            Ok(text) => (200, serde_json::json!({"text": text.trim_end_matches('⏎'), "heard": "", "corrected": true, "enter": text.ends_with('⏎'), "inserted": inserted}).to_string().into_bytes()),
            Err(code) => (code, br#"{"error":"no"}"#.to_vec()),
        };
    }
    if path.starts_with("/api/box/cursor?") {
        assert!(path.ends_with("?device=b%C3%BCro"));
        return (200, r#"{"name":"Mac","names":["Mac","Windows"],"chosen":false,"there":true}"#.into());
    }
    if path.starts_with("/api/dictations/") {
        return (200, if path.ends_with("/one/insert?device=b%C3%BCro&to=Windows") { r#"{"inserted":"windows"}"# } else { r#"{"inserted":""}"# }.into());
    }
    if path.starts_with("/api/cursor?") {
        assert!(path.contains("device=test&idle=7&looks=1&wait="));
        for _ in 0..20 {
            let mut k = kiste.lock().unwrap();
            if let Some((id, text)) = k.wanted.pop_front() {
                k.taken = text;
                return (200, serde_json::json!({"id": id}).to_string().into_bytes());
            }
            drop(k);
            sleep(ms(5));
        }
        return (200, br#"{"id":""}"#.to_vec());
    }
    if let Some(rest) = path.strip_prefix("/api/cursor/") {
        let mut k = kiste.lock().unwrap();
        if rest.contains("/done?ok=") {
            k.done.push(rest.into());
            return (200, b"{}".to_vec());
        }
        return match k.taken.take() {
            Some(text) if text.ends_with('⏎') => (200, serde_json::json!({"text": text.trim_end_matches('⏎'), "enter": true}).to_string().into_bytes()),
            Some(text) => (200, serde_json::json!({"text": text}).to_string().into_bytes()),
            None => (410, br#"{"error":"too late"}"#.to_vec()),
        };
    }
    if path.starts_with("/api/ask") || path.starts_with("/api/kids/ask") {
        let mut k = kiste.lock().unwrap();
        let script = k.scripts.pop_front().unwrap_or_default();
        if script.refuse > 0 {
            return (script.refuse, br#"{"error":"no"}"#.to_vec());
        }
        let mut form = form(body);
        form.insert("path".into(), path.into());
        let number = k.asked.len() + 1;
        k.jobs.insert(form["id"].clone(), Job { script, number, at: Instant::now() });
        k.asked.push(form);
        return (200, b"{}".to_vec());
    }
    let path = path.split('?').collect::<Vec<_>>();
    let steps: Vec<&str> = path[0].split('/').collect(); // "", api, jobs, id, next
    if steps.len() < 5 {
        return (200, b"[]".to_vec());
    }
    let id = steps[3];
    if steps[4] == "parts" {
        let mut k = kiste.lock().unwrap();
        let size = k.jobs[id].number * 100 + steps[5].parse::<usize>().unwrap();
        k.fetched.push(size);
        return (200, Clip { rate: 24000, samples: vec![0.1; size] }.to_wav());
    }
    let query: HashMap<&str, usize> = path[1].split('&').filter_map(|p| p.split_once('=')).map(|(k, v)| (k, v.parse().unwrap())).collect();
    let end = Instant::now() + Duration::from_secs(query["wait"] as u64);
    loop {
        {
            let k = kiste.lock().unwrap();
            let Job { script, number, at } = &k.jobs[id];
            let there = if at.elapsed() >= ms(script.think) { script.parts } else { 0 };
            let after = query["after"];
            if there > after || there == script.parts || Instant::now() > end {
                let ready = there > after;
                let part = if ready { after + 1 } else { after };
                let more = if there < script.parts || there > part { "yes" } else { "no" };
                let mut json = serde_json::json!({
                    "ready": if ready { "yes" } else { "no" }, "part": part, "more": more, "transcript": format!("question {number}"),
                    "url": format!("http://elsewhere/api/jobs/{id}/parts/{part}"), "text": format!("text {number}.{part}"),
                    "empty": if script.empty { "yes" } else { "" }
                });
                if more == "no" && !script.dictated.is_empty() {
                    json["dictated"] = script.dictated.trim_end_matches('⏎').into();
                    json["enter"] = script.dictated.ends_with('⏎').into();
                }
                if more == "no" && !script.wants.is_empty() {
                    json["do"] = script.wants.into();
                }
                return (200, json.to_string().into_bytes());
            }
        }
        sleep(ms(5));
    }
}

fn form(body: &[u8]) -> HashMap<String, String> {
    let body = String::from_utf8_lossy(body);
    let line = body.split("\r\n").next().unwrap().to_string();
    body.split(&line)
        .filter_map(|field| {
            let (head, value) = field.split_once("\r\n\r\n")?;
            let name = head.split("name=\"").nth(1)?.split('"').next()?;
            Some((name.to_string(), value.trim_end_matches("\r\n").to_string()))
        })
        .collect()
}

// ---------------------------------------------------------------------- sound

struct Ears {
    room: Vec<f32>,
    /// How long the microphone takes to begin.
    slow: Duration,
    /// How long a clip takes.
    each: Duration,
    queue: VecDeque<usize>,
    since: Instant,
    paused: bool,
    /// There is no speaker, or the microphone was taken away while somebody spoke.
    mute: bool,
    deaf: bool,
    /// Sizes of the clips that were heard to the end.
    heard: Vec<usize>,
    tones: Vec<Tone>,
}

impl Ears {
    fn pass(&mut self) {
        while !self.paused && !self.queue.is_empty() && self.since.elapsed() >= self.each {
            self.since += self.each;
            let clip = self.queue.pop_front().unwrap();
            self.heard.push(clip);
        }
    }
}

struct Pretend(Shared<Ears>);

impl Sound for Pretend {
    fn listen(&mut self) -> Result<(), &'static str> {
        let slow = self.0.lock().unwrap().slow;
        sleep(slow);
        if self.0.lock().unwrap().room.is_empty() { Err("microphone") } else { Ok(()) }
    }
    fn heard(&mut self) -> Result<Clip, &'static str> {
        if self.0.lock().unwrap().deaf {
            return Err("microphone");
        }
        Ok(Clip { rate: 48000, samples: self.0.lock().unwrap().room.clone() })
    }
    fn level(&self) -> f32 {
        0.5
    }
    fn play(&mut self, clip: Clip) -> Result<(), &'static str> {
        let mut ears = self.0.lock().unwrap();
        if ears.mute {
            return Err("speaker");
        }
        ears.pass();
        if ears.queue.is_empty() {
            ears.since = Instant::now();
        }
        ears.queue.push_back(clip.samples.len());
        Ok(())
    }
    fn waiting(&self) -> usize {
        let mut ears = self.0.lock().unwrap();
        ears.pass();
        ears.queue.len()
    }
    fn pause(&mut self, on: bool) {
        let mut ears = self.0.lock().unwrap();
        ears.pass();
        ears.paused = on;
        ears.since = Instant::now();
    }
    fn silence(&mut self) {
        let mut ears = self.0.lock().unwrap();
        ears.pass();
        ears.queue.clear();
        ears.paused = false;
    }
    fn tone(&mut self, tone: Tone) {
        self.0.lock().unwrap().tones.push(tone);
    }
}

// ---------------------------------------------------------------------- another program

struct Desktop {
    program: Result<i64, &'static str>,
    text: Vec<String>,
    copied: Vec<String>,
}

struct Pen(Shared<Desktop>);

impl Hands for Pen {
    fn here(&self) -> Result<i64, &'static str> {
        self.0.lock().unwrap().program
    }
    fn ready(&self, program: i64) -> bool {
        self.here() == Ok(program)
    }
    fn copy(&self, text: &str) -> bool {
        self.0.lock().unwrap().copied.push(text.into());
        true
    }
    fn paste(&self, text: &str, _: Press) -> bool {
        self.0.lock().unwrap().text.push(text.trim_end().into());
        true
    }
    fn press(&self, keys: Press, _: usize) -> bool {
        if keys == Press::of(Code::Enter) {
            self.0.lock().unwrap().text.last_mut().unwrap().push('⏎');
        }
        true
    }
}

// ---------------------------------------------------------------------- the table

struct Table {
    engine: Engine,
    kiste: Shared<Kiste>,
    ears: Shared<Ears>,
    desktop: Shared<Desktop>,
    views: Shared<Vec<View>>,
}

fn table(each: u64, scripts: &[Script]) -> Table {
    let (kiste, link) = serve(scripts);
    let ears = Arc::new(Mutex::new(Ears {
        room: vec![0.1; 48000],
        slow: ms(0),
        each: ms(each),
        queue: VecDeque::new(),
        since: Instant::now(),
        paused: false,
        mute: false,
        deaf: false,
        heard: vec![],
        tones: vec![],
    }));
    let desktop = Arc::new(Mutex::new(Desktop { program: Ok(1), text: vec![], copied: vec![] }));
    let views: Shared<Vec<View>> = Arc::default();
    let seen = views.clone();
    let client = Client::new(link, "desktop", "test").impatient();
    let engine = Engine::start(Box::new(Pretend(ears.clone())), Scribe::new(Arc::new(Pen(desktop.clone()))), Some(client), move |v| seen.lock().unwrap().push(v.clone()));
    Table { engine, kiste, ears, desktop, views }
}

impl Table {
    fn view(&self) -> View {
        self.views.lock().unwrap().last().cloned().unwrap_or_default()
    }

    fn until(&self, what: &str, fine: impl Fn(&View) -> bool) -> View {
        let end = Instant::now() + Duration::from_secs(5);
        while Instant::now() < end {
            let v = self.view();
            if fine(&v) {
                return v;
            }
            sleep(ms(5));
        }
        panic!("never {what}: {:?}, heard {:?}", self.view(), self.heard());
    }

    fn state(&self, state: State) -> View {
        self.until(&format!("{state:?}"), |v| v.state == state)
    }

    /// Press shortly, talk, press again.
    fn talk(&self) {
        self.engine.send(Command::Down);
        self.engine.send(Command::Up);
        self.state(State::Listening);
        self.engine.send(Command::Down);
        self.engine.send(Command::Up);
        self.until("sent", |v| v.state != State::Listening);
    }

    fn heard(&self) -> Vec<usize> {
        self.ears.lock().unwrap().heard.clone()
    }

    fn asked(&self, n: usize) -> HashMap<String, String> {
        self.kiste.lock().unwrap().asked[n].clone()
    }
}

fn parts(parts: usize) -> Script {
    Script { parts, ..Script::default() }
}

#[test]
fn question_and_answer() {
    let t = table(30, &[Script { think: 1300, ..parts(3) }]);
    t.talk();
    t.until("the question before the answer", |v| v.state == State::Thinking && v.question == "question 1");
    let v = t.state(State::Done);
    assert_eq!(v.answer, ["text 1.1", "text 1.2", "text 1.3"]);
    assert_eq!(t.heard(), [101, 102, 103]);
    assert_eq!(t.ears.lock().unwrap().tones, [Tone::Listening, Tone::Over]);
    let asked = t.asked(0);
    assert_eq!((asked["source"].as_str(), asked["device"].as_str()), ("desktop", "test"));
    assert!(asked["audio"].starts_with("RIFF") && !asked.contains_key("interrupted") && !asked.contains_key("new"));
}

#[test]
fn hold_to_talk() {
    let t = table(10, &[parts(1)]);
    t.engine.send(Command::Down);
    t.state(State::Listening);
    sleep(ms(450));
    assert!(!t.view().latched);
    t.engine.send(Command::Up);
    t.state(State::Done);
    assert_eq!(t.heard(), [101]);
}

#[test]
fn typed_and_a_new_conversation() {
    let t = table(10, &[parts(1)]);
    t.engine.send(Command::New);
    t.until("new", |v| v.new);
    t.engine.send(Command::Text(" What time is it? ".into()));
    let v = t.state(State::Done);
    assert!(!v.new && v.question == "What time is it?");
    assert_eq!((t.asked(0)["text"].as_str(), t.asked(0)["new"].as_str()), ("What time is it?", "1"));
}

#[test]
fn the_window_knows_what_is_read_out() {
    let t = table(120, &[parts(3)]);
    t.talk();
    for part in 0..3 {
        let v = t.until("being read", |v| v.state == State::Speaking && v.read as usize == part);
        assert!(v.answer.len() > part);
    }
    t.state(State::Done);
}

#[test]
fn muted_nothing_is_read_out() {
    let t = table(120, &[parts(3)]);
    t.engine.send(Command::Mute(true));
    t.talk();
    let v = t.state(State::Done);
    assert!(v.answer.len() == 3 && !t.views.lock().unwrap().iter().any(|v| (v.read as usize) < v.answer.len()));
}

#[test]
fn talk_into_an_answer() {
    let t = table(200, &[parts(4), parts(1)]);
    t.talk();
    t.until("second part", |_| t.heard().len() == 1);
    t.talk();
    t.state(State::Done);
    assert_eq!(t.heard(), [101, 201], "the rest of the first answer is not wanted any more");
    assert_eq!((&t.asked(1)["interrupted"], t.asked(1)["heard"].as_str()), (&t.asked(0)["id"], "1"));
}

#[test]
fn nothing_said_and_the_answer_goes_on() {
    let t = table(200, &[parts(3), Script { empty: true, ..parts(1) }]);
    t.talk();
    t.until("second part", |_| t.heard().len() == 1);
    t.talk();
    let v = t.state(State::Done);
    assert_eq!(t.heard(), [101, 102, 103]);
    assert_eq!((v.question.as_str(), v.answer.len()), ("question 1", 3));
    // The server has to learn that the rest was heard after all
    assert_eq!(t.kiste.lock().unwrap().fetched[3..], [201, 102, 103]);
}

#[test]
fn pressed_by_accident() {
    let t = table(200, &[parts(3)]);
    t.talk();
    t.until("second part", |_| t.heard().len() == 1);
    t.ears.lock().unwrap().room = vec![0.1; 4000];
    t.talk();
    t.state(State::Done);
    assert_eq!(t.heard(), [101, 102, 103]);
    assert_eq!(t.kiste.lock().unwrap().asked.len(), 1);
}

#[test]
fn something_more_while_it_thinks() {
    let t = table(20, &[Script { think: 400, ..parts(2) }, parts(1)]);
    t.talk();
    t.state(State::Thinking);
    t.talk();
    t.until("both", |_| t.heard().len() == 3);
    assert_eq!(t.heard(), [101, 102, 201], "in their order");
    assert!(!t.asked(1).contains_key("interrupted"));
}

#[test]
fn an_answer_waits_until_the_recording_is_over() {
    let t = table(20, &[Script { think: 150, ..parts(1) }, parts(1)]);
    t.talk();
    t.engine.send(Command::Down);
    t.engine.send(Command::Up);
    t.state(State::Listening);
    sleep(ms(400));
    assert!(t.heard().is_empty());
    t.engine.send(Command::Down);
    t.until("both", |_| t.heard().len() == 2);
}

#[test]
fn an_answer_put_together_with_the_next_one() {
    let t = table(20, &[Script { think: 100, ..parts(0) }, parts(1)]);
    t.talk();
    t.talk();
    let v = t.state(State::Done);
    assert_eq!((t.heard(), v.question.as_str()), (vec![201], "question 2"));
}

#[test]
fn server_away_and_back() {
    let t = table(10, &[parts(1)]);
    t.kiste.lock().unwrap().down = true;
    t.talk();
    let v = t.state(State::Error);
    assert_eq!((v.error.as_str(), v.unsent), ("unreachable", true));
    t.kiste.lock().unwrap().down = false;
    t.engine.send(Command::Again);
    let v = t.state(State::Done);
    assert_eq!((v.error.as_str(), v.unsent, t.heard()), ("", false, vec![101]));
}

#[test]
fn refused() {
    let t = table(10, &[Script { refuse: 413, ..parts(0) }]);
    t.talk();
    let v = t.state(State::Error);
    assert_eq!((v.error.as_str(), v.detail.as_str()), ("refused", "no"));
}

#[test]
fn wrong_token() {
    let t = table(10, &[]);
    let url = serve(&[]).1.url;
    let client = Client::new(Link { url, token: "wrong".into() }, "desktop", "test");
    assert_eq!(client.check(), Err(Failure::Refused(401, "wrong token".into())));
    t.engine.send(Command::Server(Some(client)));
    t.talk();
    assert_eq!(t.state(State::Error).error, "token");
}

#[test]
fn no_server_yet() {
    let t = table(10, &[]);
    t.engine.send(Command::Server(None));
    t.engine.send(Command::Down);
    assert_eq!(t.state(State::Error).error, "setup");
}

#[test]
fn a_microphone_that_stays_silent() {
    let t = table(10, &[parts(1)]);
    t.ears.lock().unwrap().room = vec![0.0; 48000];
    t.talk();
    assert_eq!(t.state(State::Error).error, "silent");
    t.ears.lock().unwrap().room.clear();
    t.engine.send(Command::Down);
    assert_eq!(t.until("microphone", |v| v.error == "microphone").state, State::Error);
}

#[test]
fn an_answer_from_before_is_read_out_again() {
    let t = table(200, &[Script { wants: "open.meetings", ..parts(3) }, parts(1), Script { think: 700, ..parts(1) }]);
    let done: Shared<usize> = Arc::default();
    let count = done.clone();
    t.engine.send(Command::Acts("open.meetings", Box::new(move |_| *count.lock().unwrap() += 1)));
    t.talk();
    t.state(State::Done);
    let first = t.asked(0)["id"].clone();
    t.engine.send(Command::Home);
    t.state(State::Ready);
    t.engine.send(Command::Read(first.clone()));
    t.state(State::Speaking);
    let v = t.state(State::Done);
    assert_eq!((v.question.as_str(), v.answer.len()), ("question 1", 3));
    assert_eq!(t.heard(), [101, 102, 103, 101, 102, 103]);
    assert_eq!((*done.lock().unwrap(), t.kiste.lock().unwrap().asked.len()), (1, 1), "it does nothing a second time, and nobody is asked");
    // A question into it is a question like any other: the model has not been interrupted
    t.engine.send(Command::Read(first.clone()));
    t.state(State::Speaking);
    t.talk();
    t.until("the new one", |v| v.state == State::Done && v.question == "question 2");
    assert!(!t.asked(1).contains_key("interrupted"));
    // While the model thinks there is time for it
    t.talk();
    t.state(State::Thinking);
    t.engine.send(Command::Read(first));
    t.until("the old one", |v| v.state == State::Speaking && v.question == "question 1");
    t.until("the awaited one", |v| v.state == State::Done && v.question == "question 3");
}

#[test]
fn a_sound_at_the_end_if_wanted() {
    let t = table(60, &[parts(2), parts(2), parts(2), parts(2)]);
    let chimes = || t.ears.lock().unwrap().tones.iter().filter(|x| **x == Tone::Finished).count();
    t.talk();
    t.state(State::Done);
    assert_eq!(chimes(), 0);
    t.engine.send(Command::Chime(true));
    t.talk();
    t.state(State::Speaking);
    assert_eq!(chimes(), 0, "not between two parts");
    t.state(State::Done);
    assert_eq!(chimes(), 1);
    t.talk();
    t.state(State::Speaking);
    t.engine.send(Command::Stop);
    t.state(State::Done);
    t.engine.send(Command::Mute(true));
    t.talk();
    t.until("muted", |v| v.state == State::Done && v.question == "question 4");
    assert_eq!(chimes(), 1, "neither stopped nor muted");
}

#[test]
fn stop_and_pause() {
    let t = table(200, &[parts(3), parts(1)]);
    t.talk();
    t.state(State::Speaking);
    t.engine.send(Command::Pause);
    t.until("paused", |v| v.paused);
    let heard = t.heard();
    sleep(ms(500));
    assert_eq!(t.heard(), heard);
    t.engine.send(Command::Pause);
    t.until("one more", |_| t.heard().len() > heard.len());
    t.engine.send(Command::Stop);
    t.until("quiet", |v| v.state == State::Done);
    assert!(t.heard().len() < 3);
    t.engine.send(Command::Down);
    t.state(State::Listening);
    t.engine.send(Command::Stop);
    t.until("thrown away", |v| v.state != State::Listening);
    assert_eq!(t.kiste.lock().unwrap().asked.len(), 1);
}

#[test]
fn muted_it_can_still_be_read() {
    let t = table(200, &[parts(3)]);
    t.engine.send(Command::Mute(true));
    t.until("muted", |v| v.muted);
    t.talk();
    assert_eq!(t.state(State::Done).answer.len(), 3);
    assert!(t.heard().is_empty());
}

#[test]
fn is_it_there_and_which_version() {
    let (kiste, link) = serve(&[]);
    let client = Client::new(link.clone(), "desktop", "test");
    assert!(client.reachable());
    assert_eq!(client.version().as_deref(), Some("0.3.0 (1a2b3c4)"));
    assert_eq!(Client::new(Link { token: "old".into(), ..link.clone() }, "desktop", "test").version(), None);
    kiste.lock().unwrap().down = true;
    assert!(!Client::new(link, "desktop", "test").reachable(), "a new one: the old one still has an open line");
}

// ---------------------------------------------------------------------- dictation

/// A server that makes these texts of the next dictations.
fn dictation(texts: &[Result<&'static str, u16>]) -> Table {
    let t = table(30, &[]);
    t.kiste.lock().unwrap().texts = texts.to_vec().into();
    t
}

impl Table {
    fn dictate(&self) {
        self.engine.send(Command::DictateDown);
        self.engine.send(Command::DictateUp);
        self.until("dictating", |v| v.state == State::Listening && v.dictation);
        self.engine.send(Command::DictateDown);
        self.engine.send(Command::DictateUp);
        self.until("dictated", |v| v.state != State::Listening);
    }

    fn written(&self) -> Vec<String> {
        self.desktop.lock().unwrap().text.clone()
    }
}

#[test]
fn dictated_text_goes_into_the_program() {
    let t = dictation(&[Ok("Hello."), Ok("And bye.")]);
    t.dictate();
    t.state(State::Writing);
    t.dictate(); // the first one is still on its way
    let v = t.until("both", |v| v.state == State::Done && v.answer == ["And bye."]);
    assert_eq!(t.written(), ["Hello.", "And bye."]);
    assert!(v.error.is_empty() && !v.dictation);
    let k = t.kiste.lock().unwrap();
    assert!(k.asked.is_empty() && k.dictated == ["corrected", "corrected"], "it is no question");
}

#[test]
fn a_dictation_that_changes_something() {
    let t = dictation(&[Ok("Hello."), Ok("change:Hello Anna."), Ok("delete:")]);
    t.dictate();
    t.until("written", |v| v.answer == ["Hello."] && v.changed.is_empty());
    t.dictate(); // this program does not show what is marked, so nothing may be replaced
    let v = t.until("copied", |v| v.error == "copied");
    assert_eq!((v.answer, v.changed.as_str(), t.written()), (vec!["Hello Anna.".to_string()], "", vec!["Hello.".to_string()]));
    t.dictate();
    let v = t.until("unchanged", |v| v.error == "unchanged");
    assert!(v.answer.is_empty() && t.written() == ["Hello."]);
    t.engine.send(Command::Undo);
    t.until("not taken back either", |v| v.error == "unchanged" && v.state != State::Writing);
}

#[test]
fn dictated_as_it_was_heard() {
    let t = dictation(&[Ok("Uh, hello.")]);
    t.engine.send(Command::Literal(true));
    t.dictate();
    t.state(State::Done);
    assert_eq!(t.kiste.lock().unwrap().dictated, ["literal"]);
}

#[test]
fn never_into_another_program() {
    let t = dictation(&[Ok("Dear Anna,")]);
    t.dictate();
    t.desktop.lock().unwrap().program = Ok(2);
    let v = t.state(State::Done);
    assert_eq!((v.error.as_str(), v.answer), ("copied", vec!["Dear Anna,".to_string()]));
    assert!(t.written().is_empty());
}

#[test]
fn may_not_write_there() {
    let t = dictation(&[]);
    t.desktop.lock().unwrap().program = Err("access");
    t.engine.send(Command::DictateDown);
    t.until("said so", |v| v.state == State::Error && v.error == "access");
    assert!(t.views.lock().unwrap().iter().all(|v| v.state != State::Listening), "before anybody has talked in vain");
}

#[test]
fn a_dictation_is_not_lost() {
    let t = dictation(&[Err(503), Err(503), Err(503), Ok("At last.")]);
    t.dictate();
    t.until("given up", |v| v.error == "unreachable" && v.unsent);
    t.engine.send(Command::Again);
    let v = t.state(State::Done);
    assert_eq!((v.error.as_str(), v.unsent), ("copied", false), "the window was clicked, the cursor is somewhere else");
    assert_eq!(t.desktop.lock().unwrap().copied, ["At last."]);
}

#[test]
fn a_server_that_cannot_do_it() {
    let t = dictation(&[]);
    t.dictate();
    t.until("said so", |v| v.state == State::Error && v.error == "old");
}

#[test]
fn nothing_dictated_and_stopped() {
    let t = dictation(&[Ok(""), Ok("Never mind.")]);
    t.dictate();
    t.state(State::Ready);
    t.dictate();
    t.engine.send(Command::Stop);
    t.state(State::Ready);
    sleep(ms(150));
    assert!(t.written().is_empty() && t.view().answer.is_empty());
}

#[test]
fn the_answer_goes_on_after_a_dictation() {
    let t = table(100, &[parts(3)]);
    t.kiste.lock().unwrap().texts = [Ok("Note.")].into();
    t.talk();
    t.until("second part", |v| v.state == State::Speaking && t.heard().len() == 1);
    t.dictate();
    t.state(State::Done);
    t.until("written", |_| t.written() == ["Note."]);
    assert_eq!(t.heard(), [101, 102, 103], "only the part it broke into comes again");
}

#[test]
fn either_key_ends_it_but_the_first_one_decides() {
    let t = dictation(&[Ok("Still a text.")]);
    t.engine.send(Command::DictateDown);
    t.engine.send(Command::DictateUp);
    t.state(State::Listening);
    t.engine.send(Command::Down);
    t.engine.send(Command::Up);
    t.state(State::Done);
    assert_eq!(t.written(), ["Still a text."]);
}

#[test]
fn back_to_the_start() {
    let t = table(30, &[parts(2)]);
    t.kiste.lock().unwrap().texts = [Ok("Note.")].into();
    t.talk();
    t.until("speaking", |v| v.state == State::Speaking);
    t.engine.send(Command::Home); // too early: it is still being read out
    t.state(State::Done);
    assert_eq!(t.heard(), [101, 102]);
    assert_eq!(t.view().answer.len(), 2);
    t.engine.send(Command::Home);
    let v = t.state(State::Ready);
    assert!(v.answer.is_empty() && v.question.is_empty());
    t.dictate();
    t.state(State::Done);
    t.engine.send(Command::Home);
    t.state(State::Ready);
}

#[test]
fn talking_about_a_meeting() {
    let t = table(30, &[parts(2), parts(1)]);
    t.engine.send(Command::About(Some("meetings:abc".into())));
    t.until("it listens at once", |v| v.state == State::Listening && v.about == "meetings:abc");
    t.engine.send(Command::Down);
    t.engine.send(Command::Up);
    t.state(State::Done);
    t.engine.send(Command::About(None));
    let v = t.state(State::Ready);
    assert!(v.about.is_empty() && v.answer.is_empty());
    t.talk();
    t.state(State::Done);
    let k = t.kiste.lock().unwrap();
    assert_eq!(k.asked[0]["about"], "meetings:abc");
    assert!(!k.asked[1].contains_key("about"));
}

/// The ⏎ stands for `enter` in the answer of the server, and for the key in the program.
#[test]
fn enter_is_pressed_after_the_text() {
    let t = dictation(&[Ok("On my way.⏎"), Ok("And a note.")]);
    t.dictate();
    t.dictate();
    t.until("both", |v| v.state == State::Done && v.answer == ["And a note."]);
    assert_eq!(t.written(), ["On my way.⏎", "And a note."]);

    let t = table(30, &[Script { dictated: "Dear Anna,⏎", ..Script::default() }]);
    t.talk();
    assert_eq!((t.state(State::Done).answer, t.written()), (vec!["Dear Anna,".to_string()], vec!["Dear Anna,⏎".to_string()]));

    assert_eq!(from_the_box(&[("a", Some("Hello.⏎")), ("b", Some("Bye."))], Ok(1), || true).0, ["Hello.⏎", "Bye."]); // an older server does not say `enter`
}

#[test]
fn dictated_for_another_computer() {
    let t = dictation(&[Ok("Dear Anna,⏎"), Ok("Hello."), Ok("For here.")]);
    t.kiste.lock().unwrap().there = "Windows";
    t.desktop.lock().unwrap().program = Err("access"); // here nothing has to be allowed for that
    t.engine.send(Command::DictateTo("Windows".into()));
    t.dictate();
    let v = t.state(State::Done);
    assert_eq!((v.to.as_str(), v.error.as_str(), v.answer), ("Windows", "", vec!["Dear Anna,".to_string()]));
    t.kiste.lock().unwrap().there = "";
    t.dictate();
    let v = t.until("not there", |v| v.error == "absent");
    assert_eq!((v.state, v.detail.as_str(), v.answer), (State::Done, "Windows", vec!["Hello.".to_string()]), "it can still be read");
    let desktop = t.desktop.lock().unwrap();
    assert!(desktop.text.is_empty() && desktop.copied.is_empty(), "never here");
    drop(desktop);
    t.desktop.lock().unwrap().program = Ok(1);
    t.engine.send(Command::DictateTo(String::new()));
    t.dictate();
    t.until("written", |v| v.answer == ["For here."] && v.to.is_empty());
    assert_eq!(t.written(), ["For here."]);
    assert_eq!(t.kiste.lock().unwrap().sent_to, ["Windows", "Windows", ""]);
}

#[test]
fn the_computer_on_the_display_when_it_began() {
    let t = dictation(&[Ok("Hello.")]);
    t.engine.send(Command::DictateTo("Windows".into()));
    t.engine.send(Command::DictateDown);
    t.engine.send(Command::DictateUp);
    t.state(State::Listening);
    t.engine.send(Command::DictateTo(String::new()));
    sleep(ms(80));
    assert_eq!(t.view().to, "Windows");
    t.engine.send(Command::DictateDown);
    t.until("sent", |v| v.state == State::Done && v.to.is_empty());
    assert_eq!(t.kiste.lock().unwrap().sent_to, ["Windows"]);
}

#[test]
fn another_server_has_other_computers() {
    let t = dictation(&[]);
    t.engine.send(Command::DictateTo("Windows".into()));
    t.until("chosen", |v| v.to == "Windows");
    t.engine.send(Command::Server(None));
    t.until("here again", |v| v.to.is_empty());
}

#[test]
fn a_question_that_may_be_a_dictation_for_another_computer() {
    let t = table(30, &[parts(1), parts(1), parts(1)]);
    t.desktop.lock().unwrap().program = Err("system");
    t.engine.send(Command::DictateTo("Windows".into()));
    t.talk();
    t.state(State::Done);
    t.engine.send(Command::Kids(true));
    t.talk();
    t.until("the second one", |v| v.state == State::Done && v.answer == ["text 2.1"]);
    let k = t.kiste.lock().unwrap();
    assert!(k.asked[0]["inserts"] == "1" && k.asked[0]["to"] == "Windows");
    assert!(!k.asked[1].contains_key("to"), "no child writes there");
}

#[test]
fn the_other_computers_and_a_name_of_its_own() {
    let (_kiste, link) = serve(&[]);
    let client = Client::new(link, "desktop", "test").named("büro");
    assert_eq!(client.computers().unwrap(), ["Mac", "Windows"]);
    assert!(client.insert("one", "Windows").unwrap() && !client.insert("two", "Windows").unwrap());
}

#[test]
fn a_question_that_is_a_dictation() {
    let t = table(30, &[Script { dictated: "Dear Anna,", ..Script::default() }]);
    t.talk();
    let v = t.state(State::Done);
    assert_eq!((t.written(), v.answer, v.question.as_str()), (vec!["Dear Anna,".to_string()], vec!["Dear Anna,".to_string()], ""));
    let k = t.kiste.lock().unwrap();
    assert!(k.asked[0]["inserts"] == "1" && k.dictated.is_empty());
}

#[test]
fn a_question_that_is_a_dictation_into_an_answer() {
    let t = table(200, &[parts(4), Script { dictated: "Dear Anna,", ..Script::default() }]);
    t.talk();
    t.state(State::Speaking);
    t.talk();
    t.until("written", |_| !t.written().is_empty());
    let v = t.until("the answer goes on", |v| v.state == State::Done && v.answer.len() == 4);
    assert_eq!(v.answer[3], "text 1.4");
}

#[test]
fn a_question_from_where_nothing_can_be_inserted() {
    let t = table(30, &[parts(1)]);
    t.desktop.lock().unwrap().program = Err("system");
    t.talk();
    t.state(State::Done);
    assert!(!t.kiste.lock().unwrap().asked[0].contains_key("inserts"));
}

#[test]
fn a_short_press_while_the_microphone_wakes_up() {
    let t = table(30, &[parts(1)]);
    t.ears.lock().unwrap().slow = ms(600); // a headset with Bluetooth
    t.engine.send(Command::Down);
    t.engine.send(Command::Up);
    t.until("it goes on", |v| v.state == State::Listening && v.latched);
    sleep(ms(150));
    assert_eq!(t.view().state, State::Listening, "it was not held");
    t.engine.send(Command::Down);
    t.state(State::Done);
}

#[test]
fn the_dictation_before_is_gone_while_the_next_is_written() {
    let t = dictation(&[Ok("Hello."), Ok("And bye.")]);
    t.dictate();
    t.until("the first", |v| v.state == State::Done && v.answer == ["Hello."]);
    t.dictate();
    let v = t.state(State::Writing);
    assert!(v.answer.is_empty() && v.question.is_empty(), "{v:?}");
    t.until("the second", |v| v.state == State::Done && v.answer == ["And bye."]);
}

#[test]
fn with_the_list_in_sight_each_key_does_what_it_always_does() {
    let t = dictation(&[Ok("One."), Ok("Two.")]);
    t.engine.send(Command::Dictates(true));
    t.desktop.lock().unwrap().program = Err("access"); // no reason to refuse: there is a list
    t.dictate();
    let v = t.until("the first", |v| v.answer == ["One."]);
    assert!(t.kiste.lock().unwrap().asked.is_empty() && v.error.is_empty());
    // The key to ask still asks
    t.engine.send(Command::Down);
    t.until("recording a question", |v| v.state == State::Listening && !v.dictation);
    t.engine.send(Command::Stop);
    // Switched off while the key is held: it is sent when it is released, and is still a dictation
    t.engine.send(Command::DictateDown);
    t.until("recording", |v| v.state == State::Listening && v.dictation);
    t.engine.send(Command::Dictates(false));
    sleep(ms(450));
    t.engine.send(Command::DictateUp);
    t.until("the second", |v| v.answer == ["Two."]);
}

#[test]
fn does_it_after_the_answer() {
    let t = table(200, &[Script { wants: "open.meetings server.2", ..parts(2) }, Script { wants: "server.1", ..parts(2) }]);
    let done: Shared<Vec<String>> = Arc::default();
    let list = done.clone();
    t.engine.send(Command::Acts("server open.meetings", Box::new(move |what| list.lock().unwrap().push(what.into()))));
    t.engine.send(Command::Servers("[1]".into()));
    t.talk();
    t.state(State::Speaking);
    assert!(done.lock().unwrap().is_empty(), "not into the answer");
    t.state(State::Done);
    assert_eq!(*done.lock().unwrap(), ["open.meetings", "server.2"]);
    let asked = t.asked(0);
    assert_eq!((asked["does"].as_str(), asked["servers"].as_str(), asked["can"].as_str()), ("server open.meetings", "[1]", "4"));
    // Whoever stops the answer does not want it any more
    t.talk();
    t.state(State::Speaking);
    t.engine.send(Command::Stop);
    t.until("stopped", |v| v.state != State::Speaking);
    sleep(ms(300));
    assert_eq!(done.lock().unwrap().len(), 2);
}

#[test]
fn kids_are_asked_for_at_a_path_of_their_own() {
    let t = table(20, &[parts(1), Script { refuse: 404, ..parts(1) }, parts(1)]);
    t.engine.send(Command::Acts("server", Box::new(|_| {})));
    t.engine.send(Command::Kids(true));
    t.talk();
    t.state(State::Done);
    let asked = t.asked(0);
    assert!(asked["path"].starts_with("/api/kids/ask") && !asked.contains_key("does") && !asked.contains_key("inserts"));
    t.talk(); // an older server: it must not be answered as the owner
    t.until("refused", |v| v.error == "kids");
    t.engine.send(Command::Kids(false));
    t.talk();
    t.state(State::Done);
    assert!(t.asked(1)["path"].starts_with("/api/ask"));
}

// ---------------------------------------------------------------------- dictated to the box

/// The box has a text for this computer. Returns what was written into the program, and what the server was told.
fn from_the_box(wanted: &[(&'static str, Option<&'static str>)], program: Result<i64, &'static str>, ready: impl Fn() -> bool + Send + 'static) -> (Vec<String>, Vec<String>) {
    let (kiste, link) = serve(&[]);
    kiste.lock().unwrap().wanted = wanted.to_vec().into();
    let desktop = Arc::new(Mutex::new(Desktop { program, text: vec![], copied: vec![] }));
    let client = Client::new(link, "desktop", "test").impatient();
    listen(Scribe::new(Arc::new(Pen(desktop.clone()))), move || ready().then(|| (client.clone(), 7)));
    sleep(ms(400));
    let (text, done) = (desktop.lock().unwrap().text.clone(), kiste.lock().unwrap().done.clone());
    (text, done)
}

#[test]
fn dictated_to_the_box_and_written_here() {
    let (text, done) = from_the_box(&[("a", Some("Hello.")), ("b", Some("And bye."))], Ok(1), || true);
    assert_eq!(text, ["Hello.", "And bye."]);
    assert_eq!(done, ["a/done?ok=1", "b/done?ok=1"]);
}

#[test]
fn too_late_for_the_text_of_the_box() {
    let (text, done) = from_the_box(&[("a", None), ("b", Some("And bye."))], Ok(1), || true);
    assert_eq!((text, done), (vec!["And bye.".to_string()], vec!["b/done?ok=1".to_string()]));
}

#[test]
fn locked_while_it_waited() {
    let asked = std::sync::atomic::AtomicUsize::new(0);
    let once = move || asked.fetch_add(1, std::sync::atomic::Ordering::Relaxed) == 0;
    assert_eq!(from_the_box(&[("a", Some("Hello."))], Ok(1), once), (vec![], vec![]));
}

#[test]
fn nothing_can_be_written_here() {
    assert_eq!(from_the_box(&[("a", Some("Hello."))], Err("system"), || true), (vec![], vec![]));
}

#[test]
fn thrown_away_while_speaking() {
    let t = table(30, &[parts(1)]);
    t.engine.send(Command::Down);
    t.state(State::Listening);
    t.engine.send(Command::Stop);
    t.state(State::Ready);
    t.engine.send(Command::Up);
    t.engine.send(Command::Gong);
    sleep(ms(100));
    assert!(t.kiste.lock().unwrap().asked.is_empty());
    assert_eq!(t.ears.lock().unwrap().tones, [Tone::Listening, Tone::Gong], "and it is ready for the next one");
}

#[test]
fn without_a_speaker_it_can_be_read() {
    let t = table(30, &[parts(2)]);
    t.ears.lock().unwrap().mute = true;
    t.talk();
    let v = t.until("the answer", |v| v.answer.len() == 2 && v.error == "speaker");
    assert_eq!(v.answer, ["text 1.1", "text 1.2"]);
}

#[test]
fn the_microphone_is_taken_away() {
    let t = table(30, &[parts(1)]);
    t.engine.send(Command::Down);
    t.engine.send(Command::Up);
    t.state(State::Listening);
    t.ears.lock().unwrap().deaf = true;
    t.engine.send(Command::Down);
    t.engine.send(Command::Up);
    assert_eq!(t.state(State::Error).error, "microphone");
    assert!(t.kiste.lock().unwrap().asked.is_empty());
}

/// A program without hands, such as an example or a phone: it can only talk.
#[test]
fn a_program_that_cannot_write_elsewhere() {
    let hands = ();
    assert_eq!((hands.here(), hands.front(), hands.seen(1), hands.ready(1)), (Err("system"), None, None, false));
    let keys = Press::of(Code::Enter);
    assert!(!hands.copy("x") && !hands.paste("x", keys) && !hands.typed("x") && !hands.press(keys, 1));
    assert_eq!((hands.marked(), hands.copied(keys), hands.untouched()), (None, None, None));
}

#[test]
fn a_recording_in_other_numbers() {
    let mut out = std::io::Cursor::new(Vec::new());
    let spec = |bits, format| hound::WavSpec { channels: 2, sample_rate: 8000, bits_per_sample: bits, sample_format: format };
    let mut wav = hound::WavWriter::new(&mut out, spec(32, hound::SampleFormat::Float)).unwrap();
    [0.5f32, 0.0, -0.5, -0.5].iter().for_each(|s| wav.write_sample(*s).unwrap());
    wav.finalize().unwrap();
    let clip = Clip::from_wav(&out.into_inner()).unwrap();
    assert_eq!((clip.rate, clip.samples), (8000, vec![0.25, -0.5]));
}
