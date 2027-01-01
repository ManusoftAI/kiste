//! Writing into programs, and changing what stands there: a pretended editor that behaves like real ones, and a small server around it.
use kiste_core::*;
use std::collections::VecDeque;
use std::io::{BufRead, BufReader, Read, Write};
use std::net::TcpListener;
use std::sync::{Arc, Mutex};
use std::thread::{self, sleep};
use std::time::{Duration, Instant};

#[derive(Default)]
struct Page {
    text: Vec<char>,
    cursor: usize,
    /// The other end of what is marked.
    anchor: Option<usize>,
    clipboard: String,
    name: &'static str,
    title: &'static str,
    /// The system says what is marked.
    speaks: bool,
    /// Copying with nothing marked takes the whole line.
    copies_line: bool,
    /// The program corrects what is written.
    corrects: bool,
    /// It has no marking with the keys, like a terminal.
    plain: bool,
    /// It drops the space at the end, like the address of a browser.
    trims: bool,
    /// So often it says that less is marked than in the end.
    lags: usize,
    gone: bool,
    touched: Option<Instant>,
    pressed: Vec<Press>,
    copies: usize,
}

struct Editor(Arc<Mutex<Page>>);

impl Page {
    fn range(&self) -> (usize, usize) {
        let other = self.anchor.unwrap_or(self.cursor);
        (other.min(self.cursor), other.max(self.cursor))
    }
    fn marked(&self) -> String {
        let (a, b) = self.range();
        self.text[a..b].iter().collect()
    }
    fn put(&mut self, text: &str) {
        let text = if self.corrects { text.replace('H', "J") } else { text.to_string() };
        let text = if self.trims { text.trim_end() } else { &text };
        let (a, b) = self.range();
        self.text.splice(a..b, text.chars());
        (self.cursor, self.anchor) = (a + text.chars().count(), None);
    }
}

impl Hands for Editor {
    fn here(&self) -> Result<i64, &'static str> {
        Ok(1)
    }
    fn seen(&self, _: i64) -> Option<Seen> {
        let p = self.0.lock().unwrap();
        Some(Seen { name: p.name.into(), title: p.title.into() })
    }
    fn ready(&self, program: i64) -> bool {
        program == 1 && !self.0.lock().unwrap().gone
    }
    fn copy(&self, text: &str) -> bool {
        self.0.lock().unwrap().clipboard = text.into();
        true
    }
    fn paste(&self, text: &str, _: Press) -> bool {
        self.0.lock().unwrap().put(text);
        true
    }
    fn typed(&self, text: &str) -> bool {
        self.0.lock().unwrap().put(&format!("[{text}]"));
        true
    }
    fn press(&self, keys: Press, times: usize) -> bool {
        let mut p = self.0.lock().unwrap();
        p.pressed.push(keys);
        for _ in 0..times {
            match keys.key {
                Code::Left if keys.shift && !p.plain => {
                    p.anchor = p.anchor.or(Some(p.cursor));
                    p.cursor = p.cursor.saturating_sub(1);
                }
                Code::Right if keys.shift => p.cursor += 1,
                Code::Right => (p.cursor, p.anchor) = (p.range().1, None),
                Code::Backspace => {
                    if p.anchor.is_none() {
                        p.anchor = Some(p.cursor.saturating_sub(1));
                    }
                    p.put("");
                }
                Code::Enter => p.put("⏎"),
                _ => {}
            }
        }
        true
    }
    fn marked(&self) -> Option<String> {
        let mut p = self.0.lock().unwrap();
        let left = if p.anchor.is_some() { p.lags } else { 0 };
        p.lags -= left.min(1);
        p.speaks.then(|| p.marked().chars().skip(left * 3).collect())
    }
    fn copied(&self, _: Press) -> Option<String> {
        let mut p = self.0.lock().unwrap();
        p.copies += 1;
        if p.marked().is_empty() && p.copies_line { Some(p.text.iter().chain(&['\n']).collect()) } else { Some(p.marked()) }
    }
    fn untouched(&self) -> Option<f64> {
        self.0.lock().unwrap().touched.map(|at| at.elapsed().as_secs_f64())
    }
}

type Shared<T> = Arc<Mutex<T>>;

/// Knows targets, and notes the places it is told.
fn server(targets: &'static str) -> (Client, Shared<Vec<serde_json::Value>>) {
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let link = Link::parse(&format!("http://{}/phone#secret", listener.local_addr().unwrap())).unwrap();
    let places: Shared<Vec<serde_json::Value>> = Arc::default();
    let told = places.clone();
    // What comes from the box: first the question what stands there, then the text
    let wanted = Mutex::new(VecDeque::from([r#"{"id":"q","look":true}"#, r#"{"id":"t"}"#]));
    thread::spawn(move || {
        for stream in listener.incoming() {
            let mut stream = stream.unwrap();
            let mut reader = BufReader::new(stream.try_clone().unwrap());
            loop {
                let (mut first, mut length) = (String::new(), 0);
                if reader.read_line(&mut first).unwrap_or(0) == 0 {
                    break;
                }
                loop {
                    let mut line = String::new();
                    reader.read_line(&mut line).unwrap();
                    if line.trim().is_empty() {
                        break;
                    }
                    if let Some(n) = line.to_lowercase().strip_prefix("content-length:") {
                        length = n.trim().parse().unwrap();
                    }
                }
                let mut body = vec![0; length];
                reader.read_exact(&mut body).unwrap();
                let path = first.split(' ').nth(1).unwrap();
                let answer = match path {
                    p if p.starts_with("/api/targets?os=") && !targets.is_empty() => format!(r#"{{"targets":{targets}}}"#),
                    p if p.ends_with("/place") => {
                        told.lock().unwrap().push(serde_json::from_slice(&body).unwrap());
                        r#"{"ok":true,"id":"p"}"#.into()
                    }
                    p if p.starts_with("/api/cursor?") => wanted.lock().unwrap().pop_front().unwrap_or(r#"{"id":""}"#).into(),
                    "/api/cursor/t" => r#"{"text":"der Screen","enter":false,"change":"change"}"#.into(),
                    p if p.contains("/done?ok=") => {
                        told.lock().unwrap().push(p.into());
                        "{}".into()
                    }
                    _ => String::new(),
                };
                let code = if answer.is_empty() { "404 Not Found" } else { "200 OK" };
                write!(stream, "HTTP/1.1 {code}\r\nContent-Length: {}\r\n\r\n{answer}", answer.len()).unwrap();
            }
        }
    });
    (Client::new(link, "desktop", "test").impatient(), places)
}

struct Desk {
    page: Shared<Page>,
    scribe: Arc<Scribe>,
    client: Client,
    places: Shared<Vec<serde_json::Value>>,
}

const ANY: &str = r#"[{"id":"","programs":[],"title":[],"behavior":{}}]"#;
const TERMINAL: &str = r#"[{"id":"nano","programs":["term"],"title":["nano"],"behavior":{"selection":"none","replace":"backspace"}},
    {"id":"new","behavior":{"insert":"by magic"}}, {"id":"term","programs":["term"],"title":[],"behavior":{"selection":"none","replace":"backspace","one_line":true}}]"#;

fn desk(targets: &'static str, page: Page) -> Desk {
    let (client, places) = server(targets);
    let page = Arc::new(Mutex::new(page));
    Desk { scribe: Scribe::new(Arc::new(Editor(page.clone()))), page, client, places }
}

impl Desk {
    fn say(&self, change: &str, text: &str) -> Outcome {
        let place = self.scribe.look(&self.client, 1, true);
        self.scribe.write(&Dictated { text: text.into(), change: change.into(), ..Dictated::default() }, Some(1), place.as_ref())
    }
    fn text(&self) -> String {
        self.page.lock().unwrap().text.iter().collect()
    }
    fn mark(&self, from: usize, to: usize) {
        let mut p = self.page.lock().unwrap();
        (p.anchor, p.cursor) = (Some(from), to);
    }
    fn clipboard(&self) -> String {
        self.page.lock().unwrap().clipboard.clone()
    }
}

fn page(text: &str) -> Page {
    let text: Vec<char> = text.chars().collect();
    Page { cursor: text.len(), text, ..Page::default() }
}

#[test]
fn the_last_one_is_changed_and_taken_back() {
    for speaks in [true, false] {
        let d = desk(ANY, Page { speaks, ..page("Vorher. ") });
        assert_eq!(d.say("", "Das Screen."), Outcome::Written);
        assert_eq!(d.say("", "Hallo."), Outcome::Written);
        assert_eq!((d.say("change", "Hallo Anna."), d.text()), (Outcome::Written, "Vorher. Das Screen. Hallo Anna. ".into()));
        assert_eq!((d.say("undo", ""), d.text()), (Outcome::Written, "Vorher. Das Screen. Hallo. ".into()));
        assert_eq!((d.say("undo", ""), d.text()), (Outcome::Written, "Vorher. Das Screen. Hallo Anna. ".into()), "and done again");
        assert_eq!((d.say("delete", ""), d.text()), (Outcome::Written, "Vorher. Das Screen. ".into()));
        assert_eq!((d.scribe.undo(), d.text()), (Outcome::Written, "Vorher. Das Screen. Hallo Anna. ".into()), "with the button");
        assert!(d.clipboard().is_empty());
    }
}

#[test]
fn a_program_that_takes_its_time_to_mark() {
    let d = desk(ANY, Page { speaks: true, ..page("Vorher. ") });
    d.say("", "Das ist ein langer Satz.");
    d.page.lock().unwrap().lags = 3;
    assert_eq!((d.say("change", "Das ist kurz."), d.text()), (Outcome::Written, "Vorher. Das ist kurz. ".into()));
    d.page.lock().unwrap().lags = 2;
    assert_eq!((d.say("delete", ""), d.text()), (Outcome::Written, "Vorher. ".into()));
}

#[test]
fn a_new_text_is_taken_back() {
    let d = desk(ANY, page("Vorher. "));
    d.say("", "Hallo.");
    assert_eq!((d.scribe.undo(), d.text()), (Outcome::Written, "Vorher. ".into()));
}

#[test]
fn a_field_without_spaces_at_the_end() {
    for speaks in [true, false] {
        let d = desk(ANY, Page { speaks, trims: true, ..page("") });
        d.say("", "Wie geht es dir?");
        d.say("", "Das klappt.");
        assert_eq!((d.say("change", "Das geht."), d.text()), (Outcome::Written, "Wie geht es dir?Das geht.".into()));
        assert_eq!((d.say("delete", ""), d.text()), (Outcome::Written, "Wie geht es dir?".into()));
        d.page.lock().unwrap().put("!");
        assert_eq!((d.say("undo", ""), d.text()), (Outcome::Written, "Wie geht es dir?!Das geht.".into()), "nothing to look for, it goes where the cursor is");
        d.page.lock().unwrap().put("!");
        assert_eq!((d.say("delete", ""), d.text()), (Outcome::Unchanged, "Wie geht es dir?!Das geht.!".into()));
    }
}

#[test]
fn only_if_it_still_stands_there() {
    let d = desk(ANY, page(""));
    d.say("", "Hallo.");
    d.page.lock().unwrap().put("Und mehr");
    assert_eq!((d.say("change", "Hallo Anna."), d.text()), (Outcome::Copied, "Hallo. Und mehr".into()));
    let p = d.page.lock().unwrap();
    assert_eq!((p.cursor, p.anchor, p.clipboard.as_str()), (15, None, "Hallo Anna."), "the cursor is where it was");
    drop(p);
    assert_eq!((d.say("delete", ""), d.text()), (Outcome::Unchanged, "Hallo. Und mehr".into()));
    let corrects = desk(ANY, Page { corrects: true, ..page("") });
    corrects.say("", "Hallo.");
    assert_eq!((corrects.say("change", "Nein."), corrects.text()), (Outcome::Copied, "Jallo. ".into()));
}

#[test]
fn what_is_marked_is_replaced() {
    for speaks in [true, false] {
        let d = desk(ANY, Page { speaks, ..page("Wo ist das Screen hin?") });
        d.mark(18, 7); // with a space at both ends
        assert_eq!((d.say("change", "der Screen"), d.text()), (Outcome::Written, "Wo ist der Screen hin?".into()));
        let place = d.places.lock().unwrap().clone();
        assert!(place.is_empty(), "looking alone tells the server nothing");
        assert_eq!((d.scribe.undo(), d.text()), (Outcome::Written, "Wo ist das Screen hin?".into()));
        d.mark(17, 22);
        assert_eq!((d.say("failed", ""), d.text()), (Outcome::Unchanged, "Wo ist das Screen hin?".into()));
        assert_eq!((d.say("delete", ""), d.text()), (Outcome::Written, "Wo ist das Screen".into()));
    }
}

#[test]
fn marked_something_else_meanwhile() {
    let d = desk(ANY, page("Eins zwei drei"));
    d.mark(0, 4);
    let place = d.scribe.look(&d.client, 1, true);
    d.mark(5, 9);
    let said = Dictated { text: "Vier".into(), change: "change".into(), ..Dictated::default() };
    assert_eq!((d.scribe.write(&said, Some(1), place.as_ref()), d.text(), d.clipboard()), (Outcome::Copied, "Eins zwei drei".into(), "Vier".into()));
}

#[test]
fn a_whole_line_is_not_marked() {
    let copies = r#"[{"id":"code","behavior":{"copies_line":true}}]"#;
    let d = desk(copies, Page { copies_line: true, ..page("let a = 1;") });
    assert_eq!(d.say("change", "Nein."), Outcome::Copied, "nothing is marked and nothing was dictated");
    assert_eq!(d.text(), "let a = 1;");
}

#[test]
fn a_terminal_only_if_nobody_has_touched_it() {
    let d = desk(TERMINAL, Page { name: "term", title: "notes", plain: true, touched: Some(Instant::now()), ..page("$ ") });
    assert_eq!((d.say("", "git\nstatus"), d.text()), (Outcome::Written, "$ git status ".into()));
    assert_eq!((d.say("change", "git log"), d.text()), (Outcome::Written, "$ git log ".into()));
    sleep(Duration::from_millis(500));
    d.page.lock().unwrap().touched = Some(Instant::now());
    assert_eq!((d.say("change", "ls"), d.text(), d.clipboard()), (Outcome::Copied, "$ git log ".into(), "ls".into()));
    assert_eq!(d.page.lock().unwrap().copies, 0, "the keys that copy could stop a program there");
    assert_eq!(d.scribe.seen().unwrap().1, "term");
    d.page.lock().unwrap().title = "GNU nano 8";
    d.page.lock().unwrap().touched = Some(Instant::now());
    d.say("", "a\nb");
    assert!(d.text().ends_with("a\nb ") && d.scribe.seen().unwrap().1 == "nano");
    assert_eq!(d.say("delete", ""), Outcome::Unchanged, "more than one line: it may look different there");
}

#[test]
fn as_the_target_wants_it() {
    let d = desk(r#"[{"id":"x","behavior":{"insert":"type","space_after":false,"before":["escape","i"],"after":["escape"],"enter":"ctrl+enter"}}]"#, page(""));
    let place = d.scribe.look(&d.client, 1, true);
    d.scribe.write(&Dictated { text: "Hallo.".into(), enter: true, ..Dictated::default() }, Some(1), place.as_ref());
    assert_eq!(d.text(), "[Hallo.]⏎");
    let keys = ["escape", "i", "escape", "ctrl+enter"].map(|k| Press::try_from(k.to_string()).unwrap());
    assert_eq!(d.page.lock().unwrap().pressed, keys);
}

#[test]
fn after_enter_nothing_can_be_taken_back() {
    let d = desk(ANY, page(""));
    d.scribe.write(&Dictated { text: "Hallo.".into(), enter: true, ..Dictated::default() }, Some(1), None);
    assert_eq!((d.scribe.undo(), d.text()), (Outcome::Unchanged, "Hallo.⏎".into()), "it is sent");
}

#[test]
fn an_older_server_and_a_program_that_is_gone() {
    let d = desk("", page(""));
    assert!(d.scribe.look(&d.client, 1, true).is_none());
    assert_eq!((d.say("", "Hallo."), d.text()), (Outcome::Written, "Hallo. ".into()));
    d.page.lock().unwrap().gone = true;
    assert_eq!((d.say("", "Weg."), d.clipboard()), (Outcome::Copied, "Weg.".into()));
    assert_eq!(d.scribe.undo(), Outcome::Unchanged);
}

#[test]
fn asked_by_the_box() {
    let d = desk(ANY, page("Wo ist das Screen hin?"));
    d.mark(7, 17);
    let client = d.client.clone();
    listen(d.scribe.clone(), move || Some((client.clone(), 1)));
    let end = Instant::now() + Duration::from_secs(5);
    while d.places.lock().unwrap().len() < 2 && Instant::now() < end {
        sleep(Duration::from_millis(10));
    }
    let told = d.places.lock().unwrap().clone();
    assert_eq!((told[0]["marked"].as_str(), told[0]["undo"].as_bool(), told[1].as_str()), (Some("das Screen"), Some(false), Some("/api/cursor/t/done?ok=1")));
    assert!(told[0].get("title").is_none());
    assert_eq!(d.text(), "Wo ist der Screen hin?");
}
