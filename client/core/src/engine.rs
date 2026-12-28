//! From the key to the answer. One thread owns the state; every question has a thread of its own that sends it and fetches the
//! parts of its answer. Talking into an answer cuts it short, talking while the model still thinks adds something: then both
//! answers are played in their order.
use crate::key::{Act, Key};
use crate::server::{Ask, Client, Failure, Question};
use crate::sound::{Clip, Sound, Tone};
use serde::Serialize;
use std::collections::VecDeque;
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};
use std::sync::mpsc::{Receiver, RecvTimeoutError, Sender, channel};
use std::thread;
use std::time::{Duration, Instant};

/// The server takes ten minutes.
const MAX_RECORDING: Duration = Duration::from_secs(590);
/// Shorter than this nobody has said anything.
const MIN_SECONDS: f32 = 0.25;
const SEND_TRIES: u32 = 6;
const FETCH_TRIES: u32 = 30;

pub enum Command {
    Down,
    Up,
    Text(String),
    /// Throws the recording away, or ends the answer.
    Stop,
    Pause,
    Mute(bool),
    /// The next question starts a new conversation.
    New,
    /// Sends the question again that did not get to the server.
    Again,
    Server(Option<Client>),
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
    Done,
    Error,
}

/// All a window has to know.
#[derive(Clone, Debug, Default, PartialEq, Serialize)]
pub struct View {
    pub state: State,
    /// The key was only pressed shortly, the next press sends.
    pub latched: bool,
    pub paused: bool,
    pub muted: bool,
    /// The next question starts a new conversation.
    pub new: bool,
    /// Length of the recording.
    pub seconds: u64,
    pub level: f32,
    pub question: String,
    pub answer: Vec<String>,
    /// "microphone", "silent", "speaker", "unreachable", "token", "refused", "setup"
    pub error: String,
    /// What the server says about it.
    pub detail: String,
    /// There is a question that did not get to the server.
    pub unsent: bool,
}

pub struct Engine {
    tx: Sender<Input>,
}

enum Input {
    Command(Command),
    News(String, News),
    Quit,
}

enum News {
    Sent,
    Question(String),
    Part { text: String, clip: Clip, empty: bool },
    End { empty: bool },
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
    /// How many parts went to the speaker.
    given: usize,
    /// How many were heard before it was cut short.
    heard: usize,
    /// The answer this question was talked into. Goes on if nothing was said.
    cut: Option<Box<Talk>>,
    empty: bool,
    end: bool,
    failed: Option<Failure>,
    unsent: Option<Ask>,
    wanted: Wanted,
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
    pub fn start(sound: Box<dyn Sound>, client: Option<Client>, show: impl Fn(&View) + Send + 'static) -> Engine {
        let (tx, rx) = channel();
        let desk = Desk {
            tx: tx.clone(),
            sound,
            client,
            show: Box::new(show),
            began: Instant::now(),
            key: Key::default(),
            recording: None,
            cut: None,
            talks: VecDeque::new(),
            unsent: None,
            view: View::default(),
            shown: None,
        };
        thread::Builder::new().name("engine".into()).spawn(move || desk.run(rx)).expect("a thread");
        Engine { tx }
    }

    pub fn send(&self, command: Command) {
        let _ = self.tx.send(Input::Command(command));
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
    client: Option<Client>,
    show: Box<dyn Fn(&View) + Send>,
    began: Instant,
    key: Key,
    recording: Option<Instant>,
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
                Ok(Input::Command(c)) => self.command(c),
                Ok(Input::News(id, news)) => self.news(&id, news),
                Err(RecvTimeoutError::Timeout) => {}
                Ok(Input::Quit) | Err(RecvTimeoutError::Disconnected) => return,
            }
            self.play();
            self.sound.tick();
            self.draw();
        }
    }

    fn command(&mut self, command: Command) {
        let now = self.began.elapsed().as_millis() as u64;
        match command {
            Command::Down => match self.key.down(now, self.recording.is_some()) {
                Act::Start => self.listen(),
                Act::Send => self.send_recording(),
                Act::Nothing => {}
            },
            Command::Up => {
                if self.key.up(now) == Act::Send && self.recording.is_some() {
                    self.send_recording();
                }
            }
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
                }
                self.sound.silence();
                self.view.paused = false;
                self.clear_error();
            }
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
            Command::New => self.view.new = !self.view.new,
            Command::Again => {
                if self.connected()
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
                self.talks.clear();
                self.sound.silence();
                self.clear_error();
            }
        }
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
        let cut = self.cut.take();
        self.ask(Question::Wav(clip.at_rate(16000).to_wav()), String::new(), cut);
    }

    // ------------------------------------------------------------------ questions

    fn ask(&mut self, question: Question, text: String, cut: Option<Box<Talk>>) {
        self.clear_error();
        let id = uuid::Uuid::new_v4().to_string();
        let ask = Ask { id: id.clone(), question, new: std::mem::take(&mut self.view.new), cut: cut.as_ref().map(|c| (c.id.clone(), c.heard)) };
        self.start(Talk { id, question: text, cut, ..Talk::default() }, Some(ask), 0);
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
        talk.clips.clear();
        talk.given = talk.heard;
        (talk.end, talk.failed) = (false, None);
        let after = talk.heard;
        self.start(*talk, None, after);
        self.talks.rotate_right(1);
    }

    fn news(&mut self, id: &str, news: News) {
        let Some(talk) = self.talks.iter_mut().find(|t| t.id == id && !t.wanted.0.load(Relaxed)) else { return };
        match news {
            News::Sent => talk.sent = true,
            News::Question(text) => talk.question = text,
            News::Part { text, clip, empty } => {
                talk.empty |= empty;
                talk.texts.push(text);
                talk.clips.push_back(clip);
            }
            News::End { empty } => {
                talk.empty |= empty;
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
            self.view.paused = false;
            self.view.question = std::mem::take(&mut talk.question);
            self.view.answer = std::mem::take(&mut talk.texts);
            if let Some(failure) = talk.failed.clone() {
                self.sound.tone(Tone::Dull);
                match failure {
                    Failure::Unreachable(why) => self.error("unreachable", &why),
                    Failure::Refused(401, why) => self.error("token", &why),
                    Failure::Refused(_, why) => self.error("refused", &why),
                }
                if talk.unsent.is_some() {
                    self.unsent = Some(talk);
                }
            }
        }
    }

    fn draw(&mut self) {
        let v = &mut self.view;
        v.unsent = self.unsent.is_some();
        v.latched = self.key == Key::Latched;
        v.seconds = self.recording.map_or(0, |r| r.elapsed().as_secs());
        let speaking = self.sound.waiting() > 0;
        v.level = if self.recording.is_some() || speaking { (self.sound.level() * 50.0).round() / 50.0 } else { 0.0 };
        if let Some(talk) = self.talks.front() {
            v.question.clone_from(&talk.question);
            v.answer.clone_from(&talk.texts);
        }
        v.state = match self.talks.front() {
            _ if self.recording.is_some() => State::Listening,
            Some(_) if speaking => State::Speaking,
            Some(talk) if !talk.sent && talk.given == 0 => State::Sending,
            Some(_) => State::Thinking,
            None if !v.error.is_empty() => State::Error,
            None if !v.answer.is_empty() => State::Done,
            None => State::Ready,
        };
        if self.shown.as_ref() != Some(v) {
            (self.show)(v);
            self.shown = Some(v.clone());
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

    /// Again after a second, if that may help.
    fn retry<T>(&self, tries: u32, what: impl Fn() -> Result<T, Failure>) -> Result<T, Failure> {
        let mut n = 0;
        loop {
            n += 1;
            match what() {
                Err(Failure::Unreachable(_)) if n < tries && !self.dead() => thread::sleep(self.client.pause),
                Err(Failure::Refused(500.., _)) if n < 3 && !self.dead() => thread::sleep(self.client.pause),
                result => return result,
            }
        }
    }

    fn run(mut self, ask: Option<Ask>, after: usize) {
        if let Some(ask) = ask
            && let Err(failure) = self.retry(SEND_TRIES, || self.client.ask(&ask))
        {
            return self.tell(News::Failed(failure, Some(ask)));
        }
        self.tell(News::Sent);
        match self.fetch(after) {
            Ok(empty) => self.tell(News::End { empty }),
            Err(failure) => self.tell(News::Failed(failure, None)),
        }
    }

    fn fetch(&mut self, mut after: usize) -> Result<bool, Failure> {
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
                return Ok(false);
            }
            let empty = next.empty == "yes";
            if next.ready == "yes" {
                let wav = self.retry(FETCH_TRIES, || self.client.sound(&next.url))?;
                let clip = Clip::from_wav(&wav).ok_or_else(|| Failure::Refused(200, "no WAV".into()))?;
                self.tell(News::Part { text: next.text.unwrap_or_default(), clip, empty });
                after = next.part.max(after + 1);
            }
            if next.more != "yes" {
                return Ok(empty);
            }
            if next.ready != "yes" && asked.elapsed() < Duration::from_millis(200) {
                thread::sleep(Duration::from_millis(200)); // a server that does not wait must not be flooded
            }
        }
    }
}
