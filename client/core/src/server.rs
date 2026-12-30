//! The HTTP interface of the server, see docs/protocol.md.
use crate::link::Link;
use crate::scribe::Said;
use crate::target::Target;
use serde::{Deserialize, Serialize};
use std::time::Duration;

pub enum Question {
    Wav(Vec<u8>),
    Text(String),
}

pub struct Ask {
    pub id: String,
    pub question: Question,
    pub new: bool,
    /// A conversation of its own about something, as in `meetings:<id>`.
    pub about: Option<String>,
    /// If it begins with "Dictate", its text can be inserted: "1", or "literal" for one that is not corrected. Empty: it cannot.
    pub inserts: &'static str,
    /// And the computer it then goes to, empty: this one.
    pub to: String,
    /// Answered like a child, whoever speaks. A path of its own: an older server must refuse it instead of answering as always.
    pub kids: bool,
    /// An answer the user talked into: its id, and how many parts were heard completely.
    pub cut: Option<(String, usize)>,
    /// What this device can be told to do by voice, and the servers it can change to, see docs/protocol.md.
    pub does: &'static str,
    pub servers: String,
}

fn kids(on: bool) -> &'static str {
    if on { "kids/" } else { "" }
}

#[derive(Clone, Debug, PartialEq)]
pub enum Failure {
    /// Nobody answers. Worth another try.
    Unreachable(String),
    /// The server does not want it, trying again does not help.
    Refused(u16, String),
}

#[derive(Debug, Default, Deserialize)]
#[serde(default)]
pub struct Next {
    pub ready: String,
    pub more: String,
    pub empty: String,
    pub part: usize,
    pub url: String,
    pub text: Option<String>,
    pub transcript: Option<String>,
    /// It was no question, this belongs where the cursor stands.
    pub dictated: Option<String>,
    /// "Enter" was said after it.
    pub enter: bool,
    /// To be done after the answer, as in `open.meetings server.2`.
    #[serde(rename = "do")]
    pub wants: Option<String>,
}

/// One line of the list of meetings, see docs/protocol.md.
#[derive(Clone, Debug, Default, Deserialize, Serialize)]
#[serde(default)]
pub struct Meeting {
    pub id: String,
    /// When it began, Unix time. 0: nobody knows.
    pub t: u64,
    pub s: u64,
    /// As the server says it, and "here" and "sending" for those that are not there yet.
    pub state: String,
    /// Until the sound is deleted.
    pub days: i64,
    pub title: String,
    pub done: bool,
}

/// What was dictated. Empty: nobody spoke.
#[derive(Clone, Debug, Default, Deserialize)]
pub struct Dictated {
    pub text: String,
    /// "Enter" was said after it: the key is pressed when the text is there.
    #[serde(default)]
    pub enter: bool,
    /// The other computer that has it now. Empty: it was not asked for, or did not take it.
    #[serde(default)]
    pub inserted: String,
    /// What happens to what stands there: empty: nothing, it is a new text. "change", "delete", "undo", or "failed": nothing may be touched.
    #[serde(default)]
    pub change: String,
}

#[derive(Clone)]
pub struct Client {
    agent: ureq::Agent,
    pub(crate) link: Link,
    source: String,
    device: String,
    /// What it is called where one can choose the computer for a dictation.
    name: String,
    /// Between two tries.
    pub(crate) pause: Duration,
}

impl Client {
    /// source: what kind of device it is, the voice is learned for each. device: its own name, that of its meetings stays the same.
    pub fn new(link: Link, source: &str, device: &str) -> Client {
        let agent = ureq::Agent::config_builder()
            .timeout_connect(Some(Duration::from_secs(5)))
            .timeout_global(Some(Duration::from_secs(70)))
            .http_status_as_error(false)
            .proxy(None) // the server is at home, not on the other side of a company proxy
            .build()
            .new_agent();
        Client { agent, link, source: source.into(), device: device.into(), name: device.into(), pause: Duration::from_secs(1) }
    }

    /// If there are two of the same kind, their user gives them names.
    pub fn named(self, name: &str) -> Client {
        Client { name: name.into(), ..self }
    }

    /// For tests: do not wait long before trying again.
    #[doc(hidden)]
    pub fn impatient(self) -> Client {
        Client { pause: Duration::from_millis(20), ..self }
    }

    /// Is a server there, and does it take the token?
    pub fn check(&self) -> Result<(), Failure> {
        self.get("/api/jobs?limit=1&brief=1", 8).map(|_| ())
    }

    /// Does a server answer there? Without the token: in another network it may be a stranger with the same address.
    pub fn reachable(&self) -> bool {
        let wait = Some(Duration::from_millis(2500));
        let answer = self.agent.get(format!("{}/health", self.link.url)).config().timeout_connect(wait).timeout_global(wait).build().call();
        answer.is_ok_and(|a| a.status() == 200)
    }

    /// For people to read. None: not reachable, or older than this question.
    pub fn version(&self) -> Option<String> {
        #[derive(Deserialize)]
        struct Said {
            version: String,
        }
        serde_json::from_slice::<Said>(&self.get("/api/version", 4).ok()?).ok().map(|s| s.version)
    }

    /// The quota of the language model, in the shape of `GET /api/box/usage`. `fresh`: ask the vendor again.
    pub fn usage(&self, fresh: bool) -> Option<serde_json::Value> {
        serde_json::from_slice(&self.get(if fresh { "/api/box/usage?refresh=1" } else { "/api/box/usage" }, 20).ok()?).ok()
    }

    /// Returns as soon as the server has stored it. The same id again stays one question.
    pub fn ask(&self, ask: &Ask) -> Result<(), Failure> {
        let line = format!("kiste-{}", uuid::Uuid::new_v4().simple());
        let mut body = Vec::new();
        let mut field = |name: &str, more: &str, value: &[u8]| {
            body.extend_from_slice(format!("--{line}\r\nContent-Disposition: form-data; name=\"{name}\"{more}\r\n\r\n").as_bytes());
            body.extend_from_slice(value);
            body.extend_from_slice(b"\r\n");
        };
        field("id", "", ask.id.as_bytes());
        field("source", "", self.source.as_bytes());
        field("device", "", self.name.as_bytes());
        if let Some(about) = &ask.about {
            field("about", "", about.as_bytes());
        }
        if !ask.inserts.is_empty() {
            field("inserts", "", ask.inserts.as_bytes());
            field("to", "", ask.to.as_bytes());
        }
        if !ask.does.is_empty() {
            field("can", "", b"4");
            field("does", "", ask.does.as_bytes());
            field("servers", "", ask.servers.as_bytes());
        }
        if ask.new {
            field("new", "", b"1");
        }
        if let Some((job, heard)) = &ask.cut {
            field("interrupted", "", job.as_bytes());
            field("heard", "", heard.to_string().as_bytes());
        }
        match &ask.question {
            Question::Text(text) => field("text", "", text.as_bytes()),
            Question::Wav(wav) => field("audio", "; filename=\"question.wav\"\r\nContent-Type: audio/wav", wav),
        }
        body.extend_from_slice(format!("--{line}--\r\n").as_bytes());
        let answer = self
            .agent
            .post(format!("{}/api/{}ask?wait=0", self.link.url, kids(ask.kids)))
            .header("Authorization", format!("Bearer {}", self.link.token))
            .header("Content-Type", format!("multipart/form-data; boundary={line}"))
            .send(&body[..]);
        read(answer).map(|_| ())
    }

    /// `own`: only what this computer has recorded, also what was deleted since.
    pub fn meetings(&self, own: bool) -> Result<Vec<Meeting>, Failure> {
        #[derive(Deserialize)]
        struct All {
            meetings: Vec<Meeting>,
        }
        let which = if own { format!("?device={}", self.device) } else { String::new() };
        let all = self.get(&format!("/api/box/meetings{which}"), 8)?;
        serde_json::from_slice::<All>(&all).map(|a| a.meetings).map_err(|e| Failure::Refused(200, e.to_string()))
    }

    /// One file of a meeting. The same one again replaces it.
    pub fn piece(&self, meeting: &str, file: &str, data: &[u8]) -> Result<(), Failure> {
        let answer = self
            .agent
            .post(format!("{}/api/box/meetings/{meeting}/{file}?device={}", self.link.url, self.device))
            .config()
            .timeout_global(Some(Duration::from_secs(600))) // 10 MB, perhaps through a slow line
            .build()
            .header("Authorization", format!("Bearer {}", self.link.token))
            .header("Content-Type", "application/octet-stream")
            .send(data);
        read(answer).map(|_| ())
    }

    /// Turns a recording into text. The server keeps nothing of it, so it may be sent again.
    /// The same `id` again is the same dictation. `to`: the computer it is inserted on, empty: that is up to us.
    pub fn dictate(&self, wav: &[u8], literal: bool, id: &str, to: &str, place: &str) -> Result<Dictated, Failure> {
        let there = if to.is_empty() { String::new() } else { format!("&insert=1&to={}", in_url(to)) };
        let there = if place.is_empty() { there } else { format!("{there}&place={}", in_url(place)) };
        let answer = self
            .agent
            .post(format!("{}/api/dictate?id={id}&device={}{}{there}", self.link.url, in_url(&self.name), if literal { "&literal=1" } else { "" }))
            .config()
            .timeout_global(Some(Duration::from_secs(300))) // ten minutes of speech take it more than one
            .build()
            .header("Authorization", format!("Bearer {}", self.link.token))
            .header("Content-Type", "audio/wav")
            .send(wav);
        serde_json::from_slice(&read(answer)?).map_err(|e| Failure::Refused(200, e.to_string()))
    }

    pub(crate) fn same_server(&self, other: &Client) -> bool {
        self.link.url == other.link.url
    }

    /// Waits up to `wait` seconds for a text from another device that belongs where the cursor stands here. Only its id: whoever
    /// wakes up later must not write it any more. `idle`: seconds since somebody has touched this computer.
    /// True: it is not a text, but the question what stands here, see `looked`.
    pub fn wanted(&self, idle: u64, wait: u32) -> Result<Option<(String, bool)>, Failure> {
        #[derive(Deserialize)]
        struct Wanted {
            id: String,
            #[serde(default)]
            look: bool,
        }
        let said = self.get(&format!("/api/cursor?device={}&idle={idle}&looks=1&wait={wait}", in_url(&self.name)), wait as u64 + 15)?;
        let wanted = serde_json::from_slice::<Wanted>(&said).map_err(|e| Failure::Refused(200, e.to_string()))?;
        Ok(Some((wanted.id, wanted.look)).filter(|(id, _)| !id.is_empty()))
    }

    pub(crate) fn looked(&self, id: &str, place: &Said) -> Result<(), Failure> {
        self.send(&format!("/api/cursor/{id}/place"), place).map(|_| ())
    }

    /// What stands where the next dictation goes. The id is for `dictate`.
    pub(crate) fn place(&self, place: &Said) -> Result<String, Failure> {
        #[derive(Deserialize)]
        struct Kept {
            id: String,
        }
        serde_json::from_slice::<Kept>(&self.send("/api/place", place)?).map(|k| k.id).map_err(|e| Failure::Refused(200, e.to_string()))
    }

    /// The programs that need something special. One that a newer server describes in a way we do not know is left out.
    pub(crate) fn targets(&self, system: &str) -> Result<Vec<Target>, Failure> {
        #[derive(Deserialize)]
        struct All {
            targets: Vec<serde_json::Value>,
        }
        let all: All = serde_json::from_slice(&self.get(&format!("/api/targets?os={system}"), 2)?).map_err(|e| Failure::Refused(200, e.to_string()))?;
        Ok(all.targets.into_iter().filter_map(|t| serde_json::from_value(t).ok()).collect())
    }

    /// The text, if it is not too late.
    pub fn take(&self, id: &str) -> Result<Dictated, Failure> {
        let said = self.post(&format!("/api/cursor/{id}"), 3)?;
        serde_json::from_slice(&said).map_err(|e| Failure::Refused(200, e.to_string()))
    }

    pub fn written(&self, id: &str, fine: bool) -> Result<(), Failure> {
        self.post(&format!("/api/cursor/{id}/done?ok={}", u8::from(fine)), 3).map(|_| ())
    }

    /// The other computers that wait for a text now.
    pub fn computers(&self) -> Result<Vec<String>, Failure> {
        #[derive(Deserialize)]
        struct There {
            #[serde(default)]
            names: Vec<String>, // an older server knows only one
        }
        let said = self.get(&format!("/api/box/cursor?device={}", in_url(&self.name)), 8)?;
        serde_json::from_slice::<There>(&said).map(|t| t.names).map_err(|e| Failure::Refused(200, e.to_string()))
    }

    /// One from before, now where the cursor stands on another computer. Every call writes it again.
    pub fn insert(&self, id: &str, to: &str) -> Result<bool, Failure> {
        #[derive(Deserialize)]
        struct Said {
            inserted: String,
        }
        let said = self.post(&format!("/api/dictations/{id}/insert?device={}&to={}", in_url(&self.name), in_url(to)), 15)?;
        serde_json::from_slice::<Said>(&said).map(|s| !s.inserted.is_empty()).map_err(|e| Failure::Refused(200, e.to_string()))
    }

    /// What was dictated in the last days, by all devices, as the server says it, see docs/protocol.md.
    pub fn dictations(&self) -> Result<serde_json::Value, Failure> {
        serde_json::from_slice(&self.get("/api/dictations", 8)?).map_err(|e| Failure::Refused(200, e.to_string()))
    }

    /// What was asked before, newest first, see docs/protocol.md. `of_kids`: in the kids mode, otherwise those of the owner.
    pub fn conversations(&self, of_kids: bool) -> Result<serde_json::Value, Failure> {
        serde_json::from_slice(&self.get(&format!("/api/{}conversations", kids(of_kids)), 8)?).map_err(|e| Failure::Refused(200, e.to_string()))
    }

    pub fn conversation(&self, id: &str, of_kids: bool) -> Result<serde_json::Value, Failure> {
        serde_json::from_slice(&self.get(&format!("/api/{}conversations/{id}", kids(of_kids)), 8)?).map_err(|e| Failure::Refused(200, e.to_string()))
    }

    /// The next question belongs to this one.
    pub fn go_on(&self, id: &str, of_kids: bool) -> Result<(), Failure> {
        self.post(&format!("/api/{}conversations/{id}/continue", kids(of_kids)), 8).map(|_| ())
    }

    pub fn forget_dictation(&self, id: &str) -> Result<(), Failure> {
        let answer = self
            .agent
            .delete(format!("{}/api/dictations/{id}", self.link.url))
            .config()
            .timeout_global(Some(Duration::from_secs(8)))
            .build()
            .header("Authorization", format!("Bearer {}", self.link.token))
            .call();
        read(answer).map(|_| ())
    }

    /// Waits up to `wait` seconds for the part of the answer after number `after`.
    pub fn next(&self, id: &str, after: usize, wait: u32) -> Result<Next, Failure> {
        let body = self.get(&format!("/api/jobs/{id}/next?after={after}&wait={wait}"), wait as u64 + 15)?;
        serde_json::from_slice(&body).map_err(|e| Failure::Refused(200, e.to_string()))
    }

    /// The sound of a part as WAV. Takes the path from the server's own link, but never another host: the token goes along.
    pub fn sound(&self, url: &str) -> Result<Vec<u8>, Failure> {
        let path = url.split_once("://").and_then(|(_, rest)| rest.find('/').map(|i| &rest[i..])).unwrap_or(url);
        self.get(&format!("{path}?format=wav"), 30)
    }

    fn send(&self, path: &str, what: &impl Serialize) -> Result<Vec<u8>, Failure> {
        let body = serde_json::to_vec(what).map_err(|e| Failure::Refused(0, e.to_string()))?;
        read(
            self.agent
                .post(format!("{}{path}", self.link.url))
                .config()
                .timeout_global(Some(Duration::from_secs(3)))
                .build()
                .header("Authorization", format!("Bearer {}", self.link.token))
                .header("Content-Type", "application/json")
                .send(&body),
        )
    }

    fn post(&self, path: &str, seconds: u64) -> Result<Vec<u8>, Failure> {
        read(
            self.agent
                .post(format!("{}{path}", self.link.url))
                .config()
                .timeout_global(Some(Duration::from_secs(seconds)))
                .build()
                .header("Authorization", format!("Bearer {}", self.link.token))
                .send_empty(),
        )
    }

    fn get(&self, path: &str, seconds: u64) -> Result<Vec<u8>, Failure> {
        read(
            self.agent
                .get(format!("{}{path}", self.link.url))
                .config()
                .timeout_global(Some(Duration::from_secs(seconds)))
                .build()
                .header("Authorization", format!("Bearer {}", self.link.token))
                .call(),
        )
    }
}

fn in_url(name: &str) -> String {
    name.bytes().map(|b| if b.is_ascii_alphanumeric() || b == b'-' { char::from(b).to_string() } else { format!("%{b:02X}") }).collect()
}

fn read(answer: Result<ureq::http::Response<ureq::Body>, ureq::Error>) -> Result<Vec<u8>, Failure> {
    let lost = |e: ureq::Error| Failure::Unreachable(e.to_string());
    let mut answer = answer.map_err(lost)?;
    let body = answer.body_mut().with_config().limit(100 << 20).read_to_vec().map_err(lost)?;
    match answer.status().as_u16() {
        200..300 => Ok(body),
        code @ (502..=504) => Err(Failure::Unreachable(format!("HTTP {code}"))),
        code => {
            #[derive(Deserialize)]
            struct Said {
                error: String,
            }
            let said = serde_json::from_slice::<Said>(&body).map(|s| s.error).unwrap_or_default();
            Err(Failure::Refused(code, said))
        }
    }
}
