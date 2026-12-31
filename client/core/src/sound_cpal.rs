//! Microphone and speaker of a computer. Both are only open while they are needed: a headset that is listened to sounds worse,
//! and the system shows a light.
use crate::meeting::Microphone;
use crate::sound::{Clip, Sound, Tone};
use cpal::traits::{DeviceTrait, HostTrait, StreamTrait};
use cpal::{Device, FromSample, SampleFormat, SizedSample, Stream, StreamConfig};
use serde::{Deserialize, Serialize};
use std::collections::VecDeque;
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering::Relaxed};
use std::sync::{Arc, Mutex, MutexGuard};
use std::time::{Duration, Instant};

/// Ids of the devices, None = what the system uses.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct Devices {
    pub microphone: Option<String>,
    pub speaker: Option<String>,
}

impl Devices {
    /// (id, name) of all microphones and all speakers.
    #[allow(clippy::type_complexity)]
    pub fn list() -> (Vec<(String, String)>, Vec<(String, String)>) {
        let named = |d: Device| Some((d.id().ok()?.to_string(), d.description().ok()?.name().to_string()));
        let host = cpal::default_host();
        (
            host.input_devices().map(|all| all.filter_map(named).collect()).unwrap_or_default(),
            host.output_devices().map(|all| all.filter_map(named).collect()).unwrap_or_default(),
        )
    }
}

/// What the devices are needed for. A phone has to be told before they are opened, and that they are free again.
#[derive(Clone, Copy, Debug, Default, PartialEq, PartialOrd)]
pub enum Need {
    #[default]
    Nothing,
    Speaker,
    Microphone,
}

/// Tells the phone. False: it does not allow it.
pub type Phone = Box<dyn Fn(Need) -> bool + Send>;

fn pick(id: &Option<String>, default: impl Fn(&cpal::Host) -> Option<Device>) -> Option<Device> {
    let host = cpal::default_host();
    let chosen = id.as_ref().and_then(|id| host.device_by_id(&id.parse().ok()?));
    chosen.or_else(|| default(&host)) // unplugged: better another one than none
}

fn lock<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|e| e.into_inner())
}

#[derive(Default)]
struct Level(AtomicU32);

impl Level {
    fn set(&self, samples: impl Iterator<Item = f32>) {
        let (mut sum, mut n) = (0.0, 0);
        for s in samples {
            sum += s * s;
            n += 1;
        }
        // Speech is around 0.05 to 0.2: spread it over the whole wave
        let now = if n == 0 { 0.0 } else { ((sum / n as f32).sqrt() * 6.0).min(1.0) };
        let before = f32::from_bits(self.0.load(Relaxed));
        self.0.store(now.max(before * 0.85).to_bits(), Relaxed);
    }

    fn get(&self) -> f32 {
        f32::from_bits(self.0.load(Relaxed))
    }
}

/// Whether a device is still there. Some never say that they are gone, they only fail again and again.
#[derive(Default)]
struct Health {
    failed: AtomicU32,
    lost: AtomicBool,
}

impl Health {
    const MOST: u32 = 20; // in a row

    fn works(&self) {
        self.failed.store(0, Relaxed);
    }

    fn fails(&self, what: &str, e: &cpal::Error) {
        let before = self.failed.fetch_add(1, Relaxed);
        if before == 0 {
            eprintln!("{what}: {e}");
        }
        if before + 1 >= Health::MOST || matches!(e.kind(), cpal::ErrorKind::DeviceNotAvailable | cpal::ErrorKind::StreamInvalidated) {
            self.lost.store(true, Relaxed);
        }
    }

    fn lost(&self) -> bool {
        self.lost.load(Relaxed)
    }
}

struct Mic {
    _stream: Stream,
    rate: u32,
    samples: Arc<Mutex<Vec<f32>>>,
    level: Arc<Level>,
    health: Arc<Health>,
}

/// A headset with Bluetooth has to change over first. AirPods give half a second of perfect silence meanwhile, and swallow what is played.
/// Longer than this it is not waited for.
const WAKES_UP: Duration = Duration::from_millis(1500);

impl Mic {
    /// Returns when it really listens: only then comes the tone, and nobody talks into nothing.
    fn open(id: &Option<String>) -> Result<Mic, cpal::Error> {
        let gone = || cpal::Error::from(cpal::ErrorKind::DeviceNotAvailable);
        let began = Instant::now();
        let device = pick(id, |h| h.default_input_device()).ok_or_else(gone)?;
        let config = device.default_input_config()?;
        let (samples, level, health) = (Arc::new(Mutex::new(Vec::new())), Arc::new(Level::default()), Arc::<Health>::default());
        let (format, plain) = (config.sample_format(), config.config());
        let stream = match format {
            SampleFormat::F32 => record::<f32>(&device, plain, &samples, &level, &health),
            SampleFormat::I16 => record::<i16>(&device, plain, &samples, &level, &health),
            SampleFormat::U16 => record::<u16>(&device, plain, &samples, &level, &health),
            SampleFormat::I32 => record::<i32>(&device, plain, &samples, &level, &health),
            _ => Err(cpal::ErrorKind::UnsupportedConfig.into()),
        }?;
        stream.play()?;
        while level.get() < 1e-5 && began.elapsed() < WAKES_UP {
            std::thread::sleep(Duration::from_millis(5));
        }
        eprintln!("microphone: {} listens after {} ms", device.description().map_or_else(|_| "?".into(), |d| d.name().to_string()), began.elapsed().as_millis());
        Ok(Mic { _stream: stream, rate: config.sample_rate(), samples, level, health })
    }
}

fn record<T: SizedSample>(
    device: &Device,
    config: StreamConfig,
    samples: &Arc<Mutex<Vec<f32>>>,
    level: &Arc<Level>,
    health: &Arc<Health>,
) -> Result<Stream, cpal::Error>
where
    f32: FromSample<T>,
{
    let channels = config.channels.max(1) as usize;
    let (samples, level, health, failing) = (samples.clone(), level.clone(), health.clone(), health.clone());
    device.build_input_stream(
        config,
        move |data: &[T], _: &_| {
            health.works();
            let mut all = lock(&samples);
            let from = all.len();
            all.extend(data.chunks(channels).map(|c| c.iter().map(|&s| s.to_sample::<f32>()).sum::<f32>() / channels as f32));
            level.set(all[from..].iter().copied());
        },
        move |e| failing.fails("microphone", &e),
        None,
    )
}

#[derive(Default)]
struct Queue {
    clips: VecDeque<Vec<f32>>,
    at: usize,
    tone: Vec<f32>,
    tone_at: usize,
    paused: bool,
}

struct Out {
    _stream: Stream,
    rate: u32,
    queue: Arc<Mutex<Queue>>,
    level: Arc<Level>,
    health: Arc<Health>,
    used: Instant,
}

impl Out {
    fn open(id: &Option<String>) -> Result<Out, cpal::Error> {
        let gone = || cpal::Error::from(cpal::ErrorKind::DeviceNotAvailable);
        let device = pick(id, |h| h.default_output_device()).ok_or_else(gone)?;
        let config = device.default_output_config()?;
        let (rate, format, plain) = (config.sample_rate(), config.sample_format(), config.config());
        let (queue, level, health) = (Arc::<Mutex<Queue>>::default(), Arc::<Level>::default(), Arc::<Health>::default());
        let stream = match format {
            SampleFormat::F32 => replay::<f32>(&device, plain, &queue, &level, &health),
            SampleFormat::I16 => replay::<i16>(&device, plain, &queue, &level, &health),
            SampleFormat::U16 => replay::<u16>(&device, plain, &queue, &level, &health),
            SampleFormat::I32 => replay::<i32>(&device, plain, &queue, &level, &health),
            _ => Err(cpal::ErrorKind::UnsupportedConfig.into()),
        }?;
        stream.play()?;
        Ok(Out { _stream: stream, rate, queue, level, health, used: Instant::now() })
    }
}

fn replay<T: SizedSample + FromSample<f32>>(
    device: &Device,
    config: StreamConfig,
    queue: &Arc<Mutex<Queue>>,
    level: &Arc<Level>,
    health: &Arc<Health>,
) -> Result<Stream, cpal::Error> {
    let channels = config.channels.max(1) as usize;
    let (queue, level, health, failing) = (queue.clone(), level.clone(), health.clone(), health.clone());
    let mut mixed: Vec<f32> = Vec::new();
    device.build_output_stream(
        config,
        move |data: &mut [T], _: &_| {
            health.works();
            mixed.clear();
            mixed.resize(data.len() / channels, 0.0);
            lock(&queue).fill(&mut mixed);
            level.set(mixed.iter().copied());
            for (frame, s) in data.chunks_mut(channels).zip(&mixed) {
                frame.fill(T::from_sample(s.clamp(-1.0, 1.0)));
            }
        },
        move |e| failing.fails("speaker", &e),
        None,
    )
}

impl Queue {
    fn fill(&mut self, out: &mut [f32]) {
        let n = out.len().min(self.tone.len() - self.tone_at);
        out[..n].copy_from_slice(&self.tone[self.tone_at..self.tone_at + n]);
        self.tone_at += n;
        let mut done = 0;
        while !self.paused && done < out.len() {
            let Some(clip) = self.clips.front() else { break };
            let n = (out.len() - done).min(clip.len() - self.at);
            for (o, s) in out[done..done + n].iter_mut().zip(&clip[self.at..]) {
                *o += s;
            }
            done += n;
            self.at += n;
            if self.at == clip.len() {
                self.clips.pop_front();
                self.at = 0;
            }
        }
    }
}

pub struct Computer {
    devices: Arc<Mutex<Devices>>,
    mic: Option<Mic>,
    out: Option<Out>,
    phone: Option<Phone>,
}

impl Computer {
    /// Another choice in `devices` counts from the next recording or answer on.
    pub fn new(devices: Arc<Mutex<Devices>>) -> Computer {
        Computer { devices, mic: None, out: None, phone: None }
    }

    pub fn of_phone(devices: Arc<Mutex<Devices>>, phone: Phone) -> Computer {
        Computer { phone: Some(phone), ..Computer::new(devices) }
    }

    fn need(&self, what: Need) -> bool {
        self.phone.as_ref().is_none_or(|p| p(what))
    }

    fn out(&mut self) -> Option<&mut Out> {
        if self.out.as_ref().is_some_and(|o| o.health.lost()) {
            let old = self.out.take(); // unplugged in the middle of an answer: the rest comes out of another one
            let id = lock(&self.devices).speaker.clone();
            self.out = Out::open(&id).ok();
            if let (Some(old), Some(new)) = (old, &self.out) {
                if old.rate == new.rate {
                    std::mem::swap(&mut *lock(&old.queue), &mut *lock(&new.queue));
                } else {
                    let mut from = lock(&old.queue);
                    let clips = from.clips.drain(..).map(|samples| Clip { rate: old.rate, samples }.at_rate(new.rate).samples);
                    lock(&new.queue).clips.extend(clips);
                }
            }
        }
        if self.out.is_none() {
            if self.mic.is_none() {
                self.need(Need::Speaker);
            }
            let id = lock(&self.devices).speaker.clone();
            self.out = Out::open(&id).map_err(|e| eprintln!("speaker: {e}")).ok();
        }
        self.out.as_mut()
    }
}

impl Sound for Computer {
    fn listen(&mut self) -> Result<(), &'static str> {
        let id = lock(&self.devices).microphone.clone();
        if self.waiting() == 0 {
            self.out = None; // if it is the same headset it sounds different in a moment, so the tone gets a new one
        }
        if !self.need(Need::Microphone) {
            return Err("microphone");
        }
        let mic = Mic::open(&id).map_err(|e| {
            eprintln!("microphone: {e}");
            "microphone"
        })?;
        self.mic = Some(mic);
        Ok(())
    }

    fn heard(&mut self) -> Result<Clip, &'static str> {
        let mic = self.mic.take().ok_or("microphone")?;
        if self.phone.is_some() {
            self.out = None; // a headset sounds better without its microphone
        }
        let samples = std::mem::take(&mut *lock(&mic.samples));
        let ms = |n: usize| n * 1000 / mic.rate as usize;
        let nothing = samples.iter().take_while(|s| s.abs() < 1e-6).count();
        eprintln!("microphone: {} ms, the first {} ms empty", ms(samples.len()), ms(nothing));
        if samples.is_empty() {
            return Err("microphone");
        }
        Ok(Clip { rate: mic.rate, samples })
    }

    fn level(&self) -> f32 {
        match (&self.mic, &self.out) {
            (Some(mic), _) => mic.level.get(),
            (_, Some(out)) => out.level.get(),
            _ => 0.0,
        }
    }

    fn play(&mut self, clip: Clip) -> Result<(), &'static str> {
        let out = self.out().ok_or("speaker")?;
        let samples = clip.at_rate(out.rate).samples;
        if !samples.is_empty() {
            lock(&out.queue).clips.push_back(samples);
        }
        Ok(())
    }

    fn waiting(&self) -> usize {
        self.out.as_ref().map_or(0, |o| lock(&o.queue).clips.len())
    }

    fn pause(&mut self, on: bool) {
        if let Some(out) = &self.out {
            lock(&out.queue).paused = on;
        }
    }

    fn silence(&mut self) {
        if let Some(out) = &self.out {
            let mut q = lock(&out.queue);
            q.clips.clear();
            (q.at, q.paused) = (0, false);
        }
    }

    fn tone(&mut self, tone: Tone) {
        if let Some(out) = self.out() {
            let mut q = lock(&out.queue);
            (q.tone, q.tone_at) = (tone.clip(out.rate).samples, 0);
            out.used = Instant::now();
        }
    }

    fn tick(&mut self, busy: bool) {
        // A phone sends a program to sleep that cannot be seen and plays nothing. So the speaker stays open until the answer is there
        if self.phone.is_some() && busy && self.mic.is_none() {
            if let Some(out) = self.out() {
                out.used = Instant::now();
            }
        }
        if self.waiting() > 0 {
            self.out(); // another one, if it was unplugged
        }
        if let Some(out) = &mut self.out {
            if !lock(&out.queue).clips.is_empty() {
                out.used = Instant::now();
            } else if out.used.elapsed() > Duration::from_secs(3) {
                self.out = None;
                if self.mic.is_none() {
                    self.need(Need::Nothing);
                }
            }
        }
    }
}

/// The microphone for meetings. One of its own: meanwhile somebody may dictate.
pub struct Table {
    devices: Arc<Mutex<Devices>>,
    mic: Option<Mic>,
    phone: Option<Phone>,
}

impl Table {
    pub fn new(devices: Arc<Mutex<Devices>>) -> Table {
        Table { devices, mic: None, phone: None }
    }

    pub fn of_phone(devices: Arc<Mutex<Devices>>, phone: Phone) -> Table {
        Table { phone: Some(phone), ..Table::new(devices) }
    }
}

impl Microphone for Table {
    fn open(&mut self) -> Result<u32, &'static str> {
        if self.phone.as_ref().is_some_and(|p| !p(Need::Microphone)) {
            return Err("microphone");
        }
        let id = lock(&self.devices).microphone.clone();
        let mic = Mic::open(&id).map_err(|e| {
            eprintln!("microphone: {e}");
            "microphone"
        })?;
        Ok(self.mic.insert(mic).rate)
    }

    fn read(&mut self) -> Option<Vec<f32>> {
        let mic = self.mic.as_ref().filter(|m| !m.health.lost())?;
        Some(std::mem::take(&mut *lock(&mic.samples)))
    }

    fn level(&self) -> f32 {
        self.mic.as_ref().map_or(0.0, |m| m.level.get())
    }

    fn close(&mut self) {
        self.mic = None;
        if let Some(phone) = &self.phone {
            phone(Need::Nothing);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn clips_without_a_gap() {
        let mut q = Queue { clips: [vec![0.1; 3], vec![0.2; 3]].into(), ..Queue::default() };
        let mut out = [0.0; 4];
        q.fill(&mut out);
        assert_eq!((out, q.clips.len()), ([0.1, 0.1, 0.1, 0.2], 1));
        q.paused = true;
        let mut out = [0.0; 4];
        q.fill(&mut out);
        assert_eq!((out, q.clips.len()), ([0.0; 4], 1));
        q.paused = false;
        q.fill(&mut out);
        assert_eq!((out, q.clips.len()), ([0.2, 0.2, 0.0, 0.0], 0));
    }

    /// Otherwise the rest of an answer would wait for ever for a speaker that only fails.
    #[test]
    fn a_device_that_only_fails_is_gone() {
        let (health, busy, gone) = (Health::default(), cpal::ErrorKind::Other.into(), cpal::ErrorKind::DeviceNotAvailable.into());
        for _ in 0..100 {
            health.fails("speaker", &busy);
            health.works(); // now and then is nothing
        }
        assert!(!health.lost());
        (0..Health::MOST).for_each(|_| health.fails("speaker", &busy));
        assert!(health.lost());
        let health = Health::default();
        health.fails("speaker", &gone);
        assert!(health.lost());
    }

    #[test]
    fn tone_over_an_answer() {
        let mut q = Queue { clips: [vec![0.1; 2]].into(), tone: vec![0.5; 3], ..Queue::default() };
        let mut out = [0.0; 4];
        q.fill(&mut out);
        assert_eq!(out, [0.6, 0.6, 0.5, 0.0]);
    }
}
