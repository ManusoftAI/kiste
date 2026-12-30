//! Asks a server without a window and without sound:  KISTE_LINK='http://server:10041/phone#token' cargo run --example ask -- "What time is it?"
use kiste_core::*;
use std::sync::mpsc::channel;
use std::time::{Duration, Instant};

struct Quiet;

impl Sound for Quiet {
    fn listen(&mut self) -> Result<(), &'static str> {
        Err("microphone")
    }
    fn heard(&mut self) -> Result<Clip, &'static str> {
        Err("microphone")
    }
    fn level(&self) -> f32 {
        0.0
    }
    fn play(&mut self, clip: Clip) -> Result<(), &'static str> {
        println!("  [{:.1} s of sound, {} Hz]", clip.seconds(), clip.rate);
        Ok(())
    }
    fn waiting(&self) -> usize {
        0
    }
    fn pause(&mut self, _: bool) {}
    fn silence(&mut self) {}
    fn tone(&mut self, _: Tone) {}
}

fn main() {
    let link = std::env::var("KISTE_LINK").ok().and_then(|l| Link::parse(&l)).expect("KISTE_LINK");
    let question = std::env::args().nth(1).expect("a question");
    let client = Client::new(link, "desktop", "example");
    client.check().expect("the server");
    let (tx, rx) = channel();
    let began = Instant::now();
    let engine = Engine::start(Box::new(Quiet), kiste_core::Scribe::new(std::sync::Arc::new(())), Some(client), move |v| drop(tx.send(v.clone())));
    engine.send(Command::Text(question));
    let mut shown = 0;
    while let Ok(v) = rx.recv_timeout(Duration::from_secs(120)) {
        println!("{:5.1} s  {:?}", began.elapsed().as_secs_f32(), v.state);
        for text in v.answer.iter().skip(shown) {
            println!("  {text}");
        }
        shown = v.answer.len();
        if matches!(v.state, State::Done | State::Error) {
            println!("{} {}", v.error, v.detail);
            return;
        }
    }
}
