//! The simulator of the iPhone has no microphone until somebody at the Mac allows it, and aborts the program that asks for one. With a file
//! "practice" beside the settings it gets sound that nobody hears, which takes as long as the real one.
use crate::phone;
use kiste_core::{Clip, Devices, Microphone, Sound, Tone};
use std::collections::VecDeque;
use std::path::Path;
use std::sync::{Arc, Mutex};
use std::time::Instant;

const RATE: u32 = 16000;

#[derive(Default)]
pub struct Practice {
    since: Option<Instant>,
    clips: VecDeque<f32>,
    /// Heard of the first one, in seconds.
    at: f32,
    ticked: Option<Instant>,
    paused: bool,
}

pub fn sound(config: &Path, devices: &Arc<Mutex<Devices>>) -> (Box<dyn Sound>, Box<dyn Microphone>) {
    if config.join("practice").exists() { (Box::new(Practice::default()), Box::new(Practice::default())) } else { phone::sound(devices) }
}

fn hum(seconds: f32) -> Vec<f32> {
    (0..(seconds * RATE as f32) as usize).map(|i| (i as f32 * 0.1).sin() * 0.2).collect()
}

impl Sound for Practice {
    fn listen(&mut self) -> Result<(), &'static str> {
        self.since = Some(Instant::now());
        Ok(())
    }
    fn heard(&mut self) -> Result<Clip, &'static str> {
        let since = self.since.take().ok_or("microphone")?;
        Ok(Clip { rate: RATE, samples: hum(since.elapsed().as_secs_f32()) })
    }
    fn level(&self) -> f32 {
        0.4
    }
    fn play(&mut self, clip: Clip) -> Result<(), &'static str> {
        self.clips.push_back(clip.seconds());
        Ok(())
    }
    fn waiting(&self) -> usize {
        self.clips.len()
    }
    fn pause(&mut self, on: bool) {
        self.paused = on;
    }
    fn silence(&mut self) {
        self.clips.clear();
        (self.at, self.paused) = (0.0, false);
    }
    fn tone(&mut self, _: Tone) {}
    fn tick(&mut self, _: bool) {
        let past = self.ticked.replace(Instant::now()).map_or(0.0, |t| t.elapsed().as_secs_f32());
        if self.paused || self.clips.is_empty() {
            return;
        }
        self.at += past;
        if self.at >= self.clips[0] {
            self.clips.pop_front();
            self.at = 0.0;
        }
    }
}

impl Microphone for Practice {
    fn open(&mut self) -> Result<u32, &'static str> {
        self.since = Some(Instant::now());
        Ok(RATE)
    }
    fn read(&mut self) -> Option<Vec<f32>> {
        self.since.replace(Instant::now()).map(|t| hum(t.elapsed().as_secs_f32()))
    }
    fn level(&self) -> f32 {
        0.4
    }
    fn close(&mut self) {
        self.since = None;
    }
}
