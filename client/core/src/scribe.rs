//! Writes dictated texts into other programs, and changes what stands there: what is marked, or the text that was dictated last.
//! It never replaces anything it has not just read there. In doubt everything stays, and the new text is only in the clipboard.
use crate::hands::{Hands, Seen};
use crate::server::{Client, Dictated};
use crate::target::{Behavior, Code, Insert, Press, Replace, SYSTEM, Selection, Target};
use serde::Serialize;
use std::sync::{Arc, Mutex, MutexGuard, PoisonError};
use std::time::{Duration, Instant};
use unicode_segmentation::UnicodeSegmentation;

/// So long the last text may still be meant.
const REMEMBERED: Duration = Duration::from_secs(15 * 60);
/// Marking goes key by key, a longer text would take too long.
const SELECT_MAX: usize = 1500;
/// So long a program may need until it has marked everything, key by key. Before that it says that only the end is marked.
const CATCHES_UP: Duration = Duration::from_secs(1);
/// Without being able to look, only what surely stands there as it was written. Some programs show longer texts only as a placeholder.
const BACKSPACE_MAX: usize = 500;

/// Where the next text goes and what stands there.
#[derive(Clone, Debug, Default)]
pub struct Place {
    program: i64,
    behavior: Behavior,
    marked: String,
    pub(crate) said: Said,
}

/// What the server learns of it. Neither the title of the window nor which program it is.
#[derive(Clone, Debug, Default, PartialEq, Serialize)]
pub struct Said {
    pub marked: String,
    pub before: String,
    pub undo: bool,
    pub target: String,
    pub system: &'static str,
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Outcome {
    Written,
    /// Only in the clipboard.
    Copied,
    /// What should have changed is as before.
    Unchanged,
}

/// What was done last, so that it can be changed or taken back.
struct Last {
    program: i64,
    behavior: Behavior,
    text: String,
    /// What stood there before.
    was: String,
    at: Instant,
}

#[derive(Default)]
struct Desk {
    last: Option<Last>,
    seen: Option<(Seen, String)>,
}

pub struct Scribe {
    hands: Arc<dyn Hands>,
    /// Two texts at once would get each other's clipboard.
    desk: Mutex<Desk>,
}

impl Scribe {
    pub fn new(hands: Arc<dyn Hands>) -> Arc<Scribe> {
        Arc::new(Scribe { hands, desk: Mutex::default() })
    }

    pub fn hands(&self) -> &dyn Hands {
        &*self.hands
    }

    fn desk(&self) -> MutexGuard<'_, Desk> {
        self.desk.lock().unwrap_or_else(PoisonError::into_inner)
    }

    /// The program of the last dictation and the target that was used, for whoever writes one.
    pub fn seen(&self) -> Option<(Seen, String)> {
        self.desk().seen.clone()
    }

    /// `read`: also what is marked there. An older server knows nothing of targets, then everything is as always.
    pub fn look(&self, client: &Client, program: i64, read: bool) -> Option<Place> {
        let targets = client.targets(SYSTEM).ok()?;
        let mut desk = self.desk();
        let seen = self.hands.seen(program).unwrap_or_default();
        let target = Target::find(targets, &seen);
        desk.seen = Some((seen, target.id.clone()));
        let marked = if read && self.hands.ready(program) { self.selected(&target.behavior).unwrap_or_default() } else { String::new() };
        let last = desk.last.as_ref().filter(|l| read && l.program == program && l.at.elapsed() < REMEMBERED && target.behavior.replace != Replace::None);
        let said = Said {
            marked: marked.trim().into(),
            before: last.map(|l| l.text.trim().into()).unwrap_or_default(),
            undo: last.is_some(),
            target: target.id,
            system: SYSTEM,
        };
        Some(Place { program, behavior: target.behavior, marked, said })
    }

    /// `program`: only if the user is still in it, or in this one here.
    pub fn write(&self, said: &Dictated, program: Option<i64>, place: Option<&Place>) -> Outcome {
        let mut desk = self.desk();
        let place = place.filter(|p| Some(p.program) == program);
        let how = place.map(|p| p.behavior.clone()).unwrap_or_default();
        let there = program.filter(|p| self.hands.ready(*p));
        let marked = place.map(|p| p.marked.as_str()).filter(|m| !m.trim().is_empty());
        let (old, new) = match (said.change.as_str(), marked, &desk.last) {
            ("", ..) => return self.new_text(&mut desk, said, there, how, marked.unwrap_or_default()),
            ("change" | "delete", Some(old), _) => (old.to_string(), edges(old, &said.text)),
            ("change" | "delete", None, Some(last)) if there == Some(last.program) => (last.text.clone(), how.shape(&said.text, !last.text.ends_with(' '))),
            ("undo", _, Some(last)) if there == Some(last.program) => (last.text.clone(), last.was.clone()),
            _ => return self.not_there(&said.text),
        };
        let Some(program) = there else { return self.not_there(&said.text) };
        let about_marked = marked.is_some() && said.change != "undo";
        if !self.replace(&old, &new, &how, about_marked, desk.last.as_ref().map(|l| l.at)) {
            return self.not_there(&new);
        }
        if said.enter {
            self.enter(program, &how);
        }
        desk.last = Some(Last { program, behavior: how, text: new, was: old, at: Instant::now() });
        Outcome::Written
    }

    /// What was done last is taken back, and a second time done again.
    pub fn undo(&self) -> Outcome {
        let last = self.desk().last.as_ref().map(|l| (l.program, l.behavior.clone()));
        let Some((program, behavior)) = last else { return Outcome::Unchanged };
        self.write(&Dictated { change: "undo".into(), ..Dictated::default() }, Some(program), Some(&Place { program, behavior, ..Place::default() }))
    }

    fn new_text(&self, desk: &mut Desk, said: &Dictated, there: Option<i64>, how: Behavior, marked: &str) -> Outcome {
        if said.text.is_empty() {
            return Outcome::Unchanged;
        }
        let text = how.shape(&said.text, said.enter);
        let fine = there.is_some() && how.before.iter().all(|k| self.hands.press(*k, 1)) && self.put(&text, &how) && how.after.iter().all(|k| self.hands.press(*k, 1));
        let Some(program) = there.filter(|_| fine) else {
            self.hands.copy(&said.text);
            return Outcome::Copied;
        };
        // After Enter it is sent, or the next line has begun
        desk.last = (!said.enter).then(|| Last { program, behavior: how.clone(), text, was: marked.into(), at: Instant::now() });
        if said.enter {
            self.enter(program, &how);
        }
        Outcome::Written
    }

    /// In a chat this sends the message, so only if it is still the same program.
    fn enter(&self, program: i64, how: &Behavior) {
        if self.hands.ready(program) {
            self.hands.press(how.enter, 1);
        }
    }

    fn not_there(&self, text: &str) -> Outcome {
        if text.trim().is_empty() || !self.hands.copy(text.trim()) { Outcome::Unchanged } else { Outcome::Copied }
    }

    fn put(&self, text: &str, how: &Behavior) -> bool {
        match how.insert {
            _ if text.is_empty() => true,
            Insert::Paste => self.hands.paste(text, how.paste),
            Insert::Type => self.hands.typed(text),
        }
    }

    /// Empty: nothing is marked. None: nobody knows.
    fn selected(&self, how: &Behavior) -> Option<String> {
        let copied = || {
            let text = self.hands.copied(how.copy)?;
            let whole_line = how.copies_line && text.ends_with('\n') && text.lines().count() == 1;
            Some(if whole_line { String::new() } else { text })
        };
        match how.selection {
            Selection::None => None,
            Selection::Accessibility => self.hands.marked(),
            Selection::Copy => copied(),
            Selection::Auto => self.hands.marked().or_else(copied),
        }
    }

    /// What is marked after we have marked the old text.
    fn by_now(&self, old: &str, how: &Behavior) -> Option<String> {
        let (old, began) = (plain(old), Instant::now());
        loop {
            let there = self.selected(how)?;
            let so_far = plain(&there);
            if so_far.len() >= old.trim_end().len() || !old.ends_with(&so_far) || began.elapsed() > CATCHES_UP {
                return Some(there);
            }
            std::thread::sleep(Duration::from_millis(50));
        }
    }

    /// Some fields drop the space at the end, like the address of a browser. Then as much of what stands before it got marked, too.
    fn too_much(&self, there: &str, old: &str, how: &Behavior) -> bool {
        let spaces = old.graphemes(true).count() - old.trim_end().graphemes(true).count();
        before_it(there, old).is_some_and(|more| {
            (1..=spaces).contains(&more)
                && self.hands.press(Press { shift: true, ..Press::of(Code::Right) }, more)
                && self.selected(how).is_some_and(|now| same(&now, old))
        })
    }

    /// `marked`: the old text is marked, otherwise it is the one before the cursor, written at `at`.
    fn replace(&self, old: &str, new: &str, how: &Behavior, marked: bool, at: Option<Instant>) -> bool {
        let backspace = Press::of(Code::Backspace);
        let length = old.graphemes(true).count();
        if !marked && !old.is_empty() {
            match how.replace {
                Replace::None => return false,
                Replace::Backspace => {
                    // Nobody has touched anything since: then the cursor still stands behind it
                    let untouched = self.hands.untouched().zip(at).is_some_and(|(idle, at)| idle + 0.3 >= at.elapsed().as_secs_f64());
                    return untouched && length <= BACKSPACE_MAX && !old.contains('\n') && self.hands.press(backspace, length) && self.put(new, how);
                }
                Replace::Select => {
                    if length > SELECT_MAX || !self.hands.press(Press { shift: true, ..Press::of(Code::Left) }, length) {
                        return false;
                    }
                }
            }
        }
        let there = || if marked { self.selected(how) } else { self.by_now(old, how) };
        if !old.is_empty() && !there().is_some_and(|there| same(&there, old) || (!marked && self.too_much(&there, old, how))) {
            if !marked {
                self.hands.press(Press::of(Code::Right), 1); // nothing is marked any more, and the cursor is where it was
            }
            return false;
        }
        if new.is_empty() { old.is_empty() || self.hands.press(backspace, 1) } else { self.put(new, how) }
    }
}

/// How much of it stands before the old text, if that is at its end.
fn before_it(there: &str, old: &str) -> Option<usize> {
    let starts = there.char_indices().map(|(at, _)| at).filter(|at| same(&there[*at..], old)).last()?;
    Some(there[..starts].graphemes(true).count())
}

/// The new text with the spaces and new lines around the old one.
fn edges(old: &str, new: &str) -> String {
    if new.is_empty() {
        return String::new();
    }
    let start = &old[..old.len() - old.trim_start().len()];
    let end = &old[old.trim_end().len()..];
    format!("{start}{}{end}", new.trim())
}

/// Programs change quotes, dashes and spaces while one writes. That is still the same text.
fn plain(text: &str) -> String {
    text.replace("\r\n", "\n").replace(['\r', '\u{2028}', '\u{2029}'], "\n").replace(['\u{a0}', '\u{202f}'], " ").replace(['‘', '’', '‚'], "'").replace(['“', '”', '„'], "\"").replace(['–', '—'], "-").replace('…', "...")
}

fn same(a: &str, b: &str) -> bool {
    plain(a).trim_end() == plain(b).trim_end()
}
