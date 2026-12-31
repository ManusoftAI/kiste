//! From the key to the answer. One thread owns the state; every question has a thread of its own that sends it and fetches the
//! parts of its answer. Talking into an answer cuts it short, talking while the model still thinks adds something: then both
//! answers are played in their order. A dictation is no question: its text goes into the program the user is in.
use crate::scribe::{Outcome, Scribe};
use crate::key::{Act, Key};
use crate::server::{Ask, Client, Dictated, Failure, Question};
use crate::sound::{Clip, Sound, Tone};
use serde::Serialize;
use std::collections::VecDeque;
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};
use std::sync::mpsc::{Receiver, RecvTimeoutError, Sender, channel};
use std::thread;
use std::time::{Duration, Instant, SystemTime};

/// The server takes ten minutes.
const MAX_RECORDING: Duration = Duration::from_secs(590);
/// Shorter than this nobody has said anything.
const MIN_SECONDS: f32 = 0.25;
const SEND_TRIES: u32 = 6;
const FETCH_TRIES: u32 = 30;
/// As long as on the box, see CHOSEN_S in kiste/cursors.py: then nobody remembers the choice either.
const CHOSEN: Duration = Duration::from_secs(30 * 60);
/// Somebody waits for the text in front of another program.
const DICTATE_TRIES: u32 = 3;

pub type Doer = Box<dyn Fn(&str) + Send>;

pub enum Command {
    Down,
    Up,
    /// The window shows the dictations: a text that could not be inserted can be read there. What a key does stays the same.
    Dictates(bool),
    /// From now on every question is answered in the kids mode, whoever speaks.
    Kids(bool),
    /// What is dictated from now on goes to this computer, empty: here. Forgotten after a while without a dictation.
    DictateTo(String),
    /// The same for the key that dictates.
    DictateDown,
    DictateUp,
    /// The last dictation is taken back, or what it has changed.
    Undo,
    /// Dictated text is inserted as it was heard, without correction.
    Literal(bool),
    /// The answer has been read: back to the start.
    Home,
    /// Reads an earlier answer out again, the one of this job.
    Read(String),
    /// A sound says that the answer is over.
    Chime(bool),
    Text(String),
    /// Throws the recording away, or ends the answer.
    Stop,
    Pause,
    Mute(bool),
    /// From now on it is about this, as in `meetings:<id>`, and it listens at once. None: that is over.
    About(Option<String>),
    /// Something is ready that took its time. Not while muted, nor into something else.
    Gong,
    /// The next question starts a new conversation.
    New,
    /// Sends the question again that did not get to the server.
    Again,
    Server(Option<Client>),
    /// What it can be told to do by voice, and who does it once the answer has been read out.
    Acts(&'static str, Doer),
    /// The servers one can change to by voice, as in docs/protocol.md.
    Servers(String),
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum State {
    #[default]
    Ready,
    Listening,
    Sending,
    Thinking,
    Speaking,
    /// What was dictated becomes text.
    Writing,
    Done,
    Error,
}

/// All a window has to know.
#[derive(Clone, Debug, Default, PartialEq, Serialize)]
pub struct View {
    pub state: State,
    /// The recording becomes text for another program.
    pub dictation: bool,
    /// The computer that gets it, empty: this one.
    pub to: String,
    /// The key was only pressed shortly, the next press sends.
    pub latched: bool,
    pub paused: bool,
    pub muted: bool,
    /// The next question starts a new conversation.
    pub new: bool,
    /// What the conversation is about, empty: nothing special.
    pub about: String,
    /// Length of the recording.
    pub seconds: u64,
    pub level: f32,
    pub question: String,
    pub answer: Vec<String>,
    /// How far it is read out: 2.5 is the middle of the third part. As many as there are parts: nothing is being read.
    pub read: f32,
    /// "microphone", "silent", "speaker", "unreachable", "token", "refused", "setup", "access" (may not write into other programs), "system" (cannot),
    /// "old" (this server cannot take dictation), "copied" (the text is in the clipboard and in `answer`),
    /// "unchanged" (a text should have changed, but it does not stand there any more),
    /// "absent" (the computer in `detail` did not take it, it is with the dictations)
    pub error: String,
    /// What the server says about it.
    pub detail: String,
    /// There is a question that did not get to the server.
    pub unsent: bool,
    /// What the last dictation has done to a text that stood there, and can be taken back: "change", "delete", "undo".
    pub changed: String,
}

pub struct Engine {
    tx: Sender<Input>,
}

enum Input {
    /// With the moment it was given: opening a microphone may take a second, and a key pressed shortly must not count as held.
    Command(Command, Instant),
    News(String, News),
    Written(u64, Result<Written, (Failure, Vec<u8>)>),
    Quit,
}

enum News {
    Sent,
    Question(String),
    Part { text: String, clip: Clip, empty: bool },
    End { empty: bool, wants: Option<String> },
    Dictated(Dictated),
    Failed(Failure, Option<Ask>),
}

/// A question and what has arrived of its answer.
#[derive(Default)]
struct Talk {
    id: String,
    sent: bool,
    question: String,
    texts: Vec<String>,
    clips: VecDeque<Clip>,
    seconds: Vec<f32>,
    /// How many parts went to the speaker.
    given: usize,
    /// How many were heard before it was cut short.
    heard: usize,
    /// The answer this question was talked into. Goes on if nothing was said.
    cut: Option<Box<Talk>>,
    empty: bool,
    end: bool,
    /// What to do after the answer.
    wants: Option<String>,
    failed: Option<Failure>,
    unsent: Option<Ask>,
    /// An answer from before: it does nothing a second time, and the model need not know that it was cut short.
    again: bool,
    /// Where the user was, in case it turns out to be a dictation.
    program: Option<i64>,
    wanted: Wanted,
}

/// A dictation on its way to text.
struct Page {
    number: u64,
    client: Client,
    what: ToWrite,
    literal: bool,
    /// Where it belongs. None: it comes too late to be inserted.
    program: Option<i64>,
    /// Another computer, then the server passes it on.
    to: String,
    dead: Arc<AtomicBool>,
}

enum ToWrite {
    Wav(Vec<u8>),
    /// The server has already done its part.
    Text(Dictated),
    /// What was done last is taken back.
    Undo,
}

struct Written {
    text: String,
    to: String,
    outcome: Outcome,
    change: String,
}

/// Tells the thread of a question to stop, at the latest when nobody has the question any more.
#[derive(Default)]
struct Wanted(Arc<AtomicBool>);

impl Wanted {
    fn no_more(&self) {
        self.0.store(true, Relaxed);
    }
}

impl Drop for Wanted {
    fn drop(&mut self) {
        self.no_more();
    }
}

impl Engine {
    pub fn start(sound: Box<dyn Sound>, scribe: Arc<Scribe>, client: Option<Client>, show: impl Fn(&View) + Send + 'static) -> Engine {
        let (tx, rx) = channel();
        let (pages, to_write) = channel();
        let (written, writes) = (tx.clone(), scribe.clone());
        thread::spawn(move || write(to_write, writes, written));
        let desk = Desk {
            tx: tx.clone(),
            sound,
            scribe,
            client,
            show: Box::new(show),
            began: Instant::now(),
            at: Instant::now(),
            key: Key::default(),
            recording: None,
            dictating: false,
            by: false,
            dictates: false,
            chosen: None,
            to: String::new(),
            kids: false,
            acts: None,
            servers: String::new(),
            literal: false,
            chime: false,
            pages,
            writing: VecDeque::new(),
            unwritten: None,
            count: 0,
            cut: None,
            talks: VecDeque::new(),
            reading: (0, 0.0, Instant::now()),
            unsent: None,
            view: View::default(),
            shown: None,
        };
        thread::Builder::new().name("engine".into()).spawn(move || desk.run(rx)).expect("a thread");
        Engine { tx }
    }

    pub fn send(&self, command: Command) {
        let _ = self.tx.send(Input::Command(command, Instant::now()));
    }
}

impl Drop for Engine {
    fn drop(&mut self) {
        let _ = self.tx.send(Input::Quit);
    }
}

struct Desk {
    tx: Sender<Input>,
    sound: Box<dyn Sound>,
    scribe: Arc<Scribe>,
    client: Option<Client>,
    show: Box<dyn Fn(&View) + Send>,
    began: Instant,
    /// When the command was given that is being carried out.
    at: Instant,
    /// The part that is read out, how much of it in seconds, and when that was looked at.
    reading: (usize, f32, Instant),
    key: Key,
    recording: Option<Instant>,
    /// What the recording is for, or the last one was.
    dictating: bool,
    /// The key that began it, there are two.
    by: bool,
    /// Their list is in sight.
    dictates: bool,
    /// The computer that gets them, and when that was last of use.
    chosen: Option<(String, SystemTime)>,
    /// The one that was chosen when the recording began: that was on the display.
    to: String,
    kids: bool,
    acts: Option<(&'static str, Doer)>,
    servers: String,
    literal: bool,
    chime: bool,
    /// To the thread that turns them into text, one after the other, so that they keep their order.
    pages: Sender<Page>,
    writing: VecDeque<(u64, Wanted)>,
    /// A dictation that did not get to the server.
    unwritten: Option<Vec<u8>>,
    count: u64,
    /// Cut short by the recording that is running.
    cut: Option<Box<Talk>>,
    /// Their answers are played in this order.
    talks: VecDeque<Talk>,
    unsent: Option<Talk>,
    view: View,
    shown: Option<View>,
}

impl Desk {
    fn run(mut self, rx: Receiver<Input>) {
        loop {
            let busy = self.recording.is_some() || !self.talks.is_empty();
            match rx.recv_timeout(Duration::from_millis(if busy { 50 } else { 500 })) {
                Ok(Input::Command(c, at)) => {
                    self.at = at;
                    self.command(c);
                }
                Ok(Input::News(id, news)) => self.news(&id, news),
                Ok(Input::Written(number, result)) => self.written(number, result),
                Err(RecvTimeoutError::Timeout) => {}
                Ok(Input::Quit) | Err(RecvTimeoutError::Disconnected) => return,
            }
            self.play();
            self.sound.tick(self.recording.is_some() || !self.talks.is_empty() || !self.writing.is_empty());
            self.draw();
        }
    }

    fn command(&mut self, command: Command) {
        match command {
            Command::Down => self.down(false),
            Command::Up => self.up(false),
            Command::DictateDown => self.down(true),
            Command::DictateUp => self.up(true),
            Command::Undo => self.undo(),
            Command::Dictates(on) => self.dictates = on,
            Command::DictateTo(name) => self.chosen = Some((name, SystemTime::now())).filter(|(name, _)| !name.is_empty()),
            Command::Kids(on) => self.kids = on,
            Command::Literal(on) => self.literal = on,
            Command::Text(text) => {
                let text = text.trim();
                if !text.is_empty() && self.recording.is_none() && self.connected() {
                    let cut = self.cut_short();
                    self.ask(Question::Text(text.into()), text.into(), cut);
                }
            }
            Command::Stop => {
                if self.recording.take().is_some() {
                    let _ = self.sound.heard();
                    self.key = Key::Idle;
                    self.cut = None;
                } else {
                    self.talks.clear();
                    self.writing.clear();
                }
                self.sound.silence();
                self.view.paused = false;
                self.clear_error();
            }
            Command::Home => {
                if self.recording.is_none() && self.talks.is_empty() && self.writing.is_empty() {
                    self.view.question.clear();
                    self.view.answer.clear();
                    self.view.changed.clear();
                    self.clear_error();
                }
            }
            Command::Read(id) => {
                if self.recording.is_none() && self.connected() {
                    self.cut_short();
                    self.clear_error();
                    self.start(Talk { id, again: true, ..Talk::default() }, None, 0);
                    self.talks.rotate_right(1); // before one that is still awaited
                }
            }
            Command::Chime(on) => self.chime = on,
            Command::Pause => {
                if self.view.paused || self.sound.waiting() > 0 {
                    self.view.paused = !self.view.paused;
                    self.sound.pause(self.view.paused);
                }
            }
            Command::Mute(on) => {
                self.view.muted = on;
                if on {
                    self.sound.silence();
                    self.view.paused = false;
                }
            }
            Command::About(about) => {
                if self.recording.take().is_some() {
                    let _ = self.sound.heard();
                }
                (self.key, self.cut) = (Key::Idle, None);
                self.talks.clear();
                self.sound.silence();
                self.view.paused = false;
                self.view.question.clear();
                self.view.answer.clear();
                self.view.changed.clear();
                self.clear_error();
                self.view.about = about.unwrap_or_default();
                if !self.view.about.is_empty() {
                    self.down(false);
                    self.up(false);
                }
            }
            Command::Gong => {
                if !self.view.muted && self.recording.is_none() && self.talks.is_empty() {
                    self.sound.tone(Tone::Gong);
                }
            }
            Command::New => self.view.new = !self.view.new,
            Command::Again => {
                if self.unwritten.is_some() {
                    if self.connected() {
                        self.clear_error();
                        let wav = self.unwritten.take().expect("it was there");
                        self.dictate(ToWrite::Wav(wav), None, String::new()); // the cursor may be anywhere by now
                    }
                } else if self.connected()
                    && let Some(mut talk) = self.unsent.take()
                    && let Some(ask) = talk.unsent.take()
                {
                    (talk.failed, talk.end) = (None, false);
                    self.clear_error();
                    self.start(talk, Some(ask), 0);
                }
            }
            Command::Server(client) => {
                self.client = client;
                self.chosen = None; // others wait there
                self.view.about.clear();
                self.talks.clear();
                self.writing.clear();
                self.sound.silence();
                self.clear_error();
            }
            Command::Acts(does, act) => self.acts = Some((does, act)),
            Command::Servers(all) => self.servers = all,
        }
    }

    /// `by`: true for the key that dictates.
    fn down(&mut self, by: bool) {
        match self.key.down(self.now(), self.recording.is_some()) {
            Act::Start => {
                (self.by, self.dictating) = (by, by);
                self.to = self.chosen();
                self.listen();
            }
            Act::Send => self.send_recording(), // whichever key it was: the first one decided what becomes of it
            Act::Nothing => {}
        }
    }

    fn up(&mut self, by: bool) {
        if by == self.by && self.key.up(self.now()) == Act::Send && self.recording.is_some() {
            self.send_recording();
        }
    }

    fn chosen(&mut self) -> String {
        // By the clock of the wall: the other one stands still while the computer sleeps
        self.chosen.take_if(|(_, at)| at.elapsed().is_ok_and(|gone| gone >= CHOSEN));
        self.chosen.as_ref().map(|(name, _)| name.clone()).unwrap_or_default()
    }

    fn now(&self) -> u64 {
        self.at.duration_since(self.began).as_millis() as u64
    }

    fn connected(&mut self) -> bool {
        if self.client.is_none() {
            self.error("setup", "");
        }
        self.client.is_some()
    }

    fn error(&mut self, what: &str, detail: &str) {
        self.view.error = what.into();
        self.view.detail = detail.into();
    }

    fn clear_error(&mut self) {
        self.error("", "");
    }

    // ------------------------------------------------------------------ recording

    /// Takes the answer that is being read out off the desk. One that has not begun stays: something is being added to it.
    fn cut_short(&mut self) -> Option<Box<Talk>> {
        let speaking = self.sound.waiting() > 0;
        self.view.paused = false;
        if !speaking {
            return None;
        }
        let mut talk = self.talks.pop_front()?;
        talk.heard = talk.given.saturating_sub(self.sound.waiting());
        talk.wanted.no_more(); // the server takes every part that is fetched from now on as heard
        self.sound.silence();
        Some(Box::new(talk))
    }

    fn listen(&mut self) {
        self.clear_error();
        if !self.connected() {
            self.key = Key::Idle;
            return;
        }
        if self.dictating
            && self.to.is_empty()
            && !self.dictates // then there is a list where it can be read
            && let Err(what) = self.scribe.hands().here()
        {
            return self.no_recording(what); // better now than after a long text
        }
        self.cut = self.cut_short();
        match self.sound.listen() {
            Ok(()) => {
                self.recording = Some(Instant::now());
                self.sound.tone(Tone::Listening);
            }
            Err(what) => self.no_recording(what),
        }
    }

    fn no_recording(&mut self, error: &str) {
        self.key = Key::Idle;
        self.sound.tone(Tone::Dull);
        self.error(error, "");
        let cut = self.cut.take();
        self.go_on(cut);
    }

    fn send_recording(&mut self) {
        self.recording = None;
        self.key = Key::Idle;
        let clip = match self.sound.heard() {
            Ok(clip) => clip,
            Err(what) => return self.no_recording(what),
        };
        if clip.seconds() < MIN_SECONDS {
            return self.no_recording("");
        }
        if clip.samples.iter().all(|s| s.abs() < 1e-6) {
            return self.no_recording("silent"); // the system does not let us listen, and does not say so
        }
        self.sound.tone(Tone::Over);
        let (cut, wav) = (self.cut.take(), clip.at_rate(16000).to_wav());
        if self.dictating {
            self.go_on(cut);
            let to = self.to.clone();
            let program = if to.is_empty() { self.scribe.hands().here().ok() } else { None };
            self.dictate(ToWrite::Wav(wav), program, to);
        } else {
            self.ask(Question::Wav(wav), String::new(), cut);
        }
    }

    // ------------------------------------------------------------------ dictation

    fn dictate(&mut self, what: ToWrite, program: Option<i64>, to: String) {
        let Some(client) = self.client.clone() else { return };
        if let Some((_, at)) = self.chosen.as_mut().filter(|(name, _)| *name == to) {
            *at = SystemTime::now();
        }
        self.count += 1;
        self.view.question.clear();
        self.view.changed.clear();
        self.view.answer.clear(); // or it would look like the text of this one
        let wanted = Wanted::default();
        let _ = self.pages.send(Page { number: self.count, client, what, literal: self.literal, program, to, dead: wanted.0.clone() });
        self.writing.push_back((self.count, wanted));
    }

    fn undo(&mut self) {
        let program = self.scribe.hands().front();
        self.dictate(ToWrite::Undo, program, String::new());
    }

    fn written(&mut self, number: u64, result: Result<Written, (Failure, Vec<u8>)>) {
        let before = self.writing.len();
        self.writing.retain(|(n, _)| *n != number);
        if self.writing.len() == before {
            return; // stopped
        }
        match result {
            Ok(w) if w.text.is_empty() && w.change.is_empty() => self.sound.tone(Tone::Dull),
            Ok(w) => {
                let inserted = w.outcome == Outcome::Written;
                self.view.question.clear();
                self.view.answer = Some(w.text).filter(|t| !t.is_empty()).into_iter().collect();
                if !w.change.is_empty() && w.to.is_empty() {
                    self.view.changed = if inserted { w.change } else { String::new() };
                    if !inserted {
                        self.sound.tone(Tone::Dull);
                        self.error(if w.outcome == Outcome::Copied { "copied" } else { "unchanged" }, "");
                    }
                    return;
                }
                if !w.to.is_empty() {
                    if !inserted {
                        self.sound.tone(Tone::Dull);
                        self.error("absent", &w.to);
                    }
                    return;
                }
                if !inserted && !self.dictates {
                    self.sound.tone(Tone::Dull);
                }
                if !inserted && (!self.dictates || self.scribe.hands().front().is_some()) {
                    self.error("copied", "");
                }
            }
            Err((failure, wav)) => {
                self.sound.tone(Tone::Dull);
                match failure {
                    Failure::Refused(404, _) => self.error("old", ""),
                    failure => self.failed(&failure),
                }
                self.unwritten = Some(wav);
            }
        }
    }

    fn failed(&mut self, failure: &Failure) {
        match failure {
            Failure::Unreachable(why) => self.error("unreachable", why),
            Failure::Refused(401, why) => self.error("token", why),
            Failure::Refused(404 | 409, why) if self.kids => self.error("kids", why),
            Failure::Refused(_, why) => self.error("refused", why),
        }
    }

    // ------------------------------------------------------------------ questions

    fn ask(&mut self, question: Question, text: String, cut: Option<Box<Talk>>) {
        self.clear_error();
        let id = uuid::Uuid::new_v4().to_string();
        let about = Some(self.view.about.clone()).filter(|a| !a.is_empty());
        let program = if matches!(question, Question::Wav(_)) { self.scribe.hands().front() } else { None };
        let to = if matches!(question, Question::Wav(_)) { self.to.clone() } else { String::new() };
        let inserts = if (program.is_none() && to.is_empty()) || self.kids { "" } else if self.literal { "literal" } else { "1" };
        let ask = Ask { id: id.clone(), question, inserts, to, kids: self.kids, new: std::mem::take(&mut self.view.new), about, cut: cut.as_ref().filter(|c| !c.again).map(|c| (c.id.clone(), c.heard)), does: self.acts.as_ref().filter(|_| !self.kids).map_or("", |a| a.0), servers: self.servers.clone() };
        self.start(Talk { id, question: text, cut, program, ..Talk::default() }, Some(ask), 0);
    }

    fn start(&mut self, mut talk: Talk, ask: Option<Ask>, after: usize) {
        let Some(client) = self.client.clone() else { return };
        talk.wanted = Wanted::default();
        let work = Work { client, id: talk.id.clone(), known: !talk.question.is_empty(), dead: talk.wanted.0.clone(), tx: self.tx.clone() };
        thread::spawn(move || work.run(ask, after));
        self.talks.push_back(talk);
    }

    /// Nothing was said after all: the answer goes on with the first part that was not heard.
    fn go_on(&mut self, cut: Option<Box<Talk>>) {
        let Some(mut talk) = cut else { return };
        talk.texts.truncate(talk.heard);
        talk.seconds.truncate(talk.heard);
        talk.clips.clear();
        talk.given = talk.heard;
        (talk.end, talk.failed) = (false, None);
        let after = talk.heard;
        self.start(*talk, None, after);
        self.talks.rotate_right(1);
    }

    fn news(&mut self, id: &str, news: News) {
        if let News::Dictated(said) = news {
            let Some(at) = self.talks.iter().position(|t| t.id == id && !t.wanted.0.load(Relaxed)) else { return };
            let talk = self.talks.remove(at).expect("it was there");
            self.go_on(talk.cut);
            return self.dictate(ToWrite::Text(said), talk.program, String::new());
        }
        let Some(talk) = self.talks.iter_mut().find(|t| t.id == id && !t.wanted.0.load(Relaxed)) else { return };
        match news {
            News::Sent => talk.sent = true,
            News::Question(text) => talk.question = text,
            News::Dictated(_) => {}
            News::Part { text, clip, empty } => {
                talk.empty |= empty;
                talk.texts.push(text);
                talk.seconds.push(clip.seconds());
                talk.clips.push_back(clip);
            }
            News::End { empty, wants } => {
                talk.empty |= empty;
                talk.wants = wants;
                talk.end = true;
            }
            News::Failed(failure, ask) => {
                talk.failed = Some(failure);
                talk.unsent = ask;
                talk.end = true;
            }
        }
    }

    // ------------------------------------------------------------------ the answer

    fn play(&mut self) {
        if let Some(since) = self.recording {
            if since.elapsed() > MAX_RECORDING {
                self.send_recording();
            }
            return;
        }
        while let Some(talk) = self.talks.front_mut() {
            if talk.empty && talk.cut.is_some() {
                let cut = self.talks.pop_front().and_then(|mut t| t.cut.take());
                self.go_on(cut);
                return;
            }
            if !talk.clips.is_empty() {
                talk.cut = None;
            }
            while let Some(clip) = talk.clips.pop_front() {
                talk.given += 1;
                if !self.view.muted && self.sound.play(clip).is_err() {
                    self.view.error = "speaker".into(); // it can still be read
                }
            }
            if !talk.end || self.sound.waiting() > 0 {
                return;
            }
            let mut talk = self.talks.pop_front().expect("it was there");
            if self.chime && !self.view.muted && talk.given > 0 && talk.failed.is_none() && self.talks.is_empty() {
                self.sound.tone(Tone::Finished);
            }
            self.view.paused = false;
            self.view.question = std::mem::take(&mut talk.question);
            self.view.answer = std::mem::take(&mut talk.texts);
            if let (Some(wants), Some((_, act)), false) = (&talk.wants, &self.acts, talk.again) {
                wants.split_whitespace().for_each(act);
            }
            if let Some(failure) = talk.failed.clone() {
                self.sound.tone(Tone::Dull);
                self.failed(&failure);
                if talk.unsent.is_some() {
                    self.unsent = Some(talk);
                }
            }
        }
    }

    fn draw(&mut self) {
        let to = if self.recording.is_some() { self.to.clone() } else { self.chosen() };
        let v = &mut self.view;
        v.to = to;
        v.unsent = self.unsent.is_some() || self.unwritten.is_some();
        v.dictation = self.dictating && self.recording.is_some();
        v.latched = self.key == Key::Latched;
        v.seconds = self.recording.map_or(0, |r| r.elapsed().as_secs());
        let speaking = self.sound.waiting() > 0;
        v.level = if self.recording.is_some() || speaking { (self.sound.level() * 50.0).round() / 50.0 } else { 0.0 };
        if let Some(talk) = self.talks.front() {
            v.question.clone_from(&talk.question);
            v.answer.clone_from(&talk.texts);
            let part = talk.given.saturating_sub(self.sound.waiting());
            let (before, seconds, looked) = self.reading;
            let seconds = if part != before { 0.0 } else if v.paused { seconds } else { seconds + looked.elapsed().as_secs_f32() };
            self.reading = (part, seconds, Instant::now());
            // In steps: every change is drawn
            let share = talk.seconds.get(part).filter(|_| speaking).map_or(0.0, |all| (seconds / all.max(0.1) * 20.0).floor().min(19.0) / 20.0);
            v.read = part as f32 + share;
        }
        v.state = match self.talks.front() {
            _ if self.recording.is_some() => State::Listening,
            Some(_) if speaking => State::Speaking,
            Some(talk) if !talk.sent && talk.given == 0 => State::Sending,
            Some(_) => State::Thinking,
            None if !self.writing.is_empty() => State::Writing,
            None if !v.error.is_empty() && !matches!(v.error.as_str(), "copied" | "absent" | "unchanged") => State::Error,
            None if !v.answer.is_empty() || !v.changed.is_empty() => State::Done,
            None => State::Ready,
        };
        if self.shown.as_ref() != Some(v) {
            (self.show)(v);
            self.shown = Some(v.clone());
        }
    }
}

// ---------------------------------------------------------------------- dictations, one after the other

fn write(pages: Receiver<Page>, scribe: Arc<Scribe>, tx: Sender<Input>) {
    for page in pages {
        // What is marked is read now, and only if there is something to be done with it
        let read = matches!(page.what, ToWrite::Wav(_)) && !page.literal;
        let place = page.program.filter(|_| page.to.is_empty() && !matches!(page.what, ToWrite::Undo)).and_then(|p| scribe.look(&page.client, p, read));
        let result = match page.what {
            ToWrite::Undo => {
                let written = Written { outcome: scribe.undo(), text: String::new(), to: String::new(), change: "undo".into() };
                if tx.send(Input::Written(page.number, Ok(written))).is_err() {
                    return;
                }
                continue;
            }
            ToWrite::Text(said) => Ok(said),
            ToWrite::Wav(wav) => {
                let id = uuid::Uuid::new_v4().to_string();
                let known = place.as_ref().filter(|_| read).and_then(|p| page.client.place(&p.said).ok()).unwrap_or_default();
                retry(&page.client, &page.dead, DICTATE_TRIES, || page.client.dictate(&wav, page.literal, &id, &page.to, &known)).map_err(|e| (e, wav))
            }
        };
        if page.dead.load(Relaxed) {
            continue;
        }
        let result = result.map(|said| {
            let outcome = if page.to.is_empty() {
                scribe.write(&said, page.program, place.as_ref())
            } else if said.inserted.is_empty() {
                Outcome::Unchanged
            } else {
                Outcome::Written
            };
            Written { outcome, text: said.text, to: page.to, change: said.change }
        });
        if tx.send(Input::Written(page.number, result)).is_err() {
            return;
        }
    }
}

/// Again after a while, if that may help.
fn retry<T>(client: &Client, dead: &AtomicBool, tries: u32, what: impl Fn() -> Result<T, Failure>) -> Result<T, Failure> {
    let mut n = 0;
    loop {
        n += 1;
        match what() {
            Err(Failure::Unreachable(_)) if n < tries && !dead.load(Relaxed) => thread::sleep(client.pause),
            Err(Failure::Refused(500.., _)) if n < 3 && !dead.load(Relaxed) => thread::sleep(client.pause),
            result => return result,
        }
    }
}

// ---------------------------------------------------------------------- one question on its way

struct Work {
    client: Client,
    id: String,
    /// The text of the question is known.
    known: bool,
    dead: Arc<AtomicBool>,
    tx: Sender<Input>,
}

impl Work {
    fn tell(&self, news: News) {
        if !self.dead() {
            let _ = self.tx.send(Input::News(self.id.clone(), news));
        }
    }

    fn dead(&self) -> bool {
        self.dead.load(Relaxed)
    }

    fn retry<T>(&self, tries: u32, what: impl Fn() -> Result<T, Failure>) -> Result<T, Failure> {
        retry(&self.client, &self.dead, tries, what)
    }

    fn run(mut self, ask: Option<Ask>, after: usize) {
        if let Some(ask) = ask
            && let Err(failure) = self.retry(SEND_TRIES, || self.client.ask(&ask))
        {
            return self.tell(News::Failed(failure, Some(ask)));
        }
        self.tell(News::Sent);
        match self.fetch(after) {
            Ok((empty, wants)) => self.tell(News::End { empty, wants }),
            Err(failure) => self.tell(News::Failed(failure, None)),
        }
    }

    fn fetch(&mut self, mut after: usize) -> Result<(bool, Option<String>), Failure> {
        loop {
            let asked = Instant::now();
            // The question is shown as soon as it is understood, and the server only answers early for a part
            let wait = if self.known { 25 } else { 1 };
            let next = self.retry(FETCH_TRIES, || self.client.next(&self.id, after, wait))?;
            if let Some(text) = next.transcript.filter(|t| !t.is_empty() && !self.known) {
                self.known = true;
                self.tell(News::Question(text));
            }
            if self.dead() {
                return Ok((false, None));
            }
            let empty = next.empty == "yes";
            if next.ready == "yes" {
                let wav = self.retry(FETCH_TRIES, || self.client.sound(&next.url))?;
                let clip = Clip::from_wav(&wav).ok_or_else(|| Failure::Refused(200, "no WAV".into()))?;
                self.tell(News::Part { text: next.text.unwrap_or_default(), clip, empty });
                after = next.part.max(after + 1);
            }
            if let Some(text) = next.dictated.filter(|t| !t.is_empty()) {
                self.tell(News::Dictated(Dictated { text, enter: next.enter, ..Dictated::default() }));
                return Ok((false, None));
            }
            if next.more != "yes" {
                return Ok((empty, next.wants));
            }
            if next.ready != "yes" && asked.elapsed() < Duration::from_millis(200) {
                thread::sleep(Duration::from_millis(200)); // a server that does not wait must not be flooded
            }
        }
    }
}
