//! Lists microphones and speakers, and plays half a second of silence to see whether the clock of the speaker runs.
use kiste_core::*;
use std::time::{Duration, Instant};

fn main() {
    let (microphones, speakers) = Devices::list();
    println!("microphones: {:?}\nspeakers: {:?}", names(&microphones), names(&speakers));
    let mut sound = Computer::new(Default::default());
    let began = Instant::now();
    for _ in 0..2 {
        sound.play(Clip { rate: 24000, samples: vec![0.0; 6000] }).expect("a speaker");
    }
    let open = began.elapsed();
    while sound.waiting() > 0 && began.elapsed() < Duration::from_secs(5) {
        std::thread::sleep(Duration::from_millis(5));
    }
    println!("opened after {open:?}, played 0.5 s after {:?}", began.elapsed());
}

fn names(all: &[(String, String)]) -> Vec<&str> {
    all.iter().map(|(_, name)| name.as_str()).collect()
}
