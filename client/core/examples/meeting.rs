//! Sends a WAV as if it were a meeting that has just been recorded, and waits until it is written down:
//! KISTE_LINK='http://server:10041/phone#token' cargo run --example meeting -- talk.wav
use kiste_core::*;
use std::sync::mpsc::channel;
use std::time::{Duration, Instant};

struct Tape(Clip);

impl Microphone for Tape {
    fn open(&mut self) -> Result<u32, &'static str> {
        Ok(self.0.rate)
    }
    fn read(&mut self) -> Option<Vec<f32>> {
        Some(std::mem::take(&mut self.0.samples))
    }
    fn level(&self) -> f32 {
        0.0
    }
    fn close(&mut self) {}
}

fn main() {
    let link = std::env::var("KISTE_LINK").ok().and_then(|l| Link::parse(&l)).expect("KISTE_LINK");
    let file = std::env::args().nth(1).expect("a WAV file");
    let clip = Clip::from_wav(&std::fs::read(file).expect("the file")).expect("a WAV file");
    let (url, seconds) = (link.url.clone(), clip.seconds() as u64);
    let client = Client::new(link, "desktop", "example");
    let ((view, views), (tell, news)) = (channel(), channel());
    let folder = std::env::temp_dir().join("kiste-example");
    let (known, began) = (client.clone(), Instant::now());
    let show = move |v: &MeetingView| drop(view.send(v.clone()));
    let meetings = Meetings::start(folder, Box::new(Tape(clip)), Box::new(move |_| Some(known.clone())), show, move |m| drop(tell.send(m.clone())));
    meetings.record(Some(url));
    while views.recv().expect("a view").seconds < seconds {}
    meetings.stop();
    let mut before = String::new();
    loop {
        for m in meetings.list(&client).meetings.iter().filter(|m| m.s.abs_diff(seconds) < 2).take(1) {
            if m.state != before {
                println!("{:5.1} s  {} {}", began.elapsed().as_secs_f32(), m.id, m.state);
                before.clone_from(&m.state);
            }
        }
        if let Ok(m) = news.recv_timeout(Duration::from_secs(1)) {
            return println!("{:5.1} s  done: {} \"{}\", {} s, {}", began.elapsed().as_secs_f32(), m.state, m.title, m.s, m.id);
        }
        assert!(began.elapsed() < Duration::from_secs(300), "never written down");
    }
}
