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

fn pick(id: &Option<String>, default: impl Fn(&cpal::Host) -> Option<Device>) -> Option<Device> {
    let host = cpal::default_host();
    let chosen = id.as_ref().and_then(|id| host.device_by_id(&id.parse().ok()?));
    chosen.or_else(|| default(&host)) // unplugged: better another one than none
}

/// Without a choice the microphone of the system, but not the one of a headset with Bluetooth, if the computer has its own: it takes a second
/// or more until that listens, and meanwhile music and voices sound like a telephone.
fn microphone(id: &Option<String>) -> Option<Device> {
    let own = if id.is_none() { system::instead_of_bluetooth() } else { None };
    pick(if own.is_some() { &own } else { id }, |h| h.default_input_device())
}

#[cfg(target_os = "macos")]
mod system {
    use std::ffi::c_void;

    #[repr(C)]
    struct Address {
        selector: u32,
        scope: u32,
        element: u32,
    }

    #[link(name = "CoreAudio", kind = "framework")]
    unsafe extern "C" {
        fn AudioObjectGetPropertyData(object: u32, address: &Address, more: u32, with: *const c_void, size: &mut u32, data: *mut c_void) -> i32;
    }

    const SYSTEM: u32 = 1;

    fn ask(object: u32, what: &[u8; 4]) -> Option<u32> {
        let address = Address { selector: u32::from_be_bytes(*what), scope: u32::from_be_bytes(*b"glob"), element: 0 };
        let (mut size, mut out) = (4, 0u32);
        let status = unsafe { AudioObjectGetPropertyData(object, &address, 0, std::ptr::null(), &mut size, (&raw mut out).cast()) };
        (status == 0 && size == 4).then_some(out)
    }

    pub fn instead_of_bluetooth() -> Option<String> {
        let transport = ask(ask(SYSTEM, b"dIn ")?, b"tran")?.to_be_bytes();
        ([*b"blue", *b"blea"].contains(&transport) && !closed()).then(|| "coreaudio:BuiltInMicrophoneDevice".into())
    }

    /// With the lid closed its microphone is cut off.
    fn closed() -> bool {
        let out = std::process::Command::new("/usr/sbin/ioreg").args(["-r", "-k", "AppleClamshellState", "-d", "1"]).output();
        out.is_ok_and(|o| String::from_utf8_lossy(&o.stdout).contains("\"AppleClamshellState\" = Yes"))
    }
}

#[cfg(not(target_os = "macos"))]
mod system {
    pub fn instead_of_bluetooth() -> Option<String> {
        None // cpal does not say how a device is connected
    }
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

struct Mic {
    _stream: Stream,
    rate: u32,
    samples: Arc<Mutex<Vec<f32>>>,
    level: Arc<Level>,
    lost: Arc<AtomicBool>,
}

impl Mic {
    fn open(id: &Option<String>) -> Result<Mic, cpal::Error> {
        let gone = || cpal::Error::from(cpal::ErrorKind::DeviceNotAvailable);
        let began = Instant::now();
        let device = microphone(id).ok_or_else(gone)?;
        let config = device.default_input_config()?;
        let (samples, level, lost) = (Arc::new(Mutex::new(Vec::new())), Arc::new(Level::default()), Arc::<AtomicBool>::default());
        let (format, plain) = (config.sample_format(), config.config());
        let stream = match format {
            SampleFormat::F32 => record::<f32>(&device, plain, &samples, &level, &lost),
            SampleFormat::I16 => record::<i16>(&device, plain, &samples, &level, &lost),
            SampleFormat::U16 => record::<u16>(&device, plain, &samples, &level, &lost),
            SampleFormat::I32 => record::<i32>(&device, plain, &samples, &level, &lost),
            _ => Err(cpal::ErrorKind::UnsupportedConfig.into()),
        }?;
        stream.play()?;
        eprintln!("microphone: {} opened in {} ms", device.description().map_or_else(|_| "?".into(), |d| d.name().to_string()), began.elapsed().as_millis());
        Ok(Mic { _stream: stream, rate: config.sample_rate(), samples, level, lost })
    }
}

fn record<T: SizedSample>(
    device: &Device,
    config: StreamConfig,
    samples: &Arc<Mutex<Vec<f32>>>,
    level: &Arc<Level>,
    lost: &Arc<AtomicBool>,
) -> Result<Stream, cpal::Error>
where
    f32: FromSample<T>,
{
    let channels = config.channels.max(1) as usize;
    let (samples, level, lost) = (samples.clone(), level.clone(), lost.clone());
    device.build_input_stream(
        config,
        move |data: &[T], _: &_| {
            let mut all = lock(&samples);
            let from = all.len();
            all.extend(data.chunks(channels).map(|c| c.iter().map(|&s| s.to_sample::<f32>()).sum::<f32>() / channels as f32));
            level.set(all[from..].iter().copied());
        },
        move |e| {
            eprintln!("microphone: {e}");
            if matches!(e.kind(), cpal::ErrorKind::DeviceNotAvailable | cpal::ErrorKind::StreamInvalidated) {
                lost.store(true, Relaxed);
            }
        },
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
    lost: Arc<AtomicBool>,
    used: Instant,
}

impl Out {
    fn open(id: &Option<String>) -> Result<Out, cpal::Error> {
        let gone = || cpal::Error::from(cpal::ErrorKind::DeviceNotAvailable);
        let device = pick(id, |h| h.default_output_device()).ok_or_else(gone)?;
        let config = device.default_output_config()?;
        let (rate, format, plain) = (config.sample_rate(), config.sample_format(), config.config());
        let (queue, level, lost) = (Arc::<Mutex<Queue>>::default(), Arc::<Level>::default(), Arc::<AtomicBool>::default());
        let stream = match format {
            SampleFormat::F32 => replay::<f32>(&device, plain, &queue, &level, &lost),
            SampleFormat::I16 => replay::<i16>(&device, plain, &queue, &level, &lost),
            SampleFormat::U16 => replay::<u16>(&device, plain, &queue, &level, &lost),
            SampleFormat::I32 => replay::<i32>(&device, plain, &queue, &level, &lost),
            _ => Err(cpal::ErrorKind::UnsupportedConfig.into()),
        }?;
        stream.play()?;
        Ok(Out { _stream: stream, rate, queue, level, lost, used: Instant::now() })
    }
}

fn replay<T: SizedSample + FromSample<f32>>(
    device: &Device,
    config: StreamConfig,
    queue: &Arc<Mutex<Queue>>,
    level: &Arc<Level>,
    lost: &Arc<AtomicBool>,
) -> Result<Stream, cpal::Error> {
    let channels = config.channels.max(1) as usize;
    let (queue, level, lost) = (queue.clone(), level.clone(), lost.clone());
    let mut mixed: Vec<f32> = Vec::new();
    device.build_output_stream(
        config,
        move |data: &mut [T], _: &_| {
            mixed.clear();
            mixed.resize(data.len() / channels, 0.0);
            lock(&queue).fill(&mut mixed);
            level.set(mixed.iter().copied());
            for (frame, s) in data.chunks_mut(channels).zip(&mixed) {
                frame.fill(T::from_sample(s.clamp(-1.0, 1.0)));
            }
        },
        move |e| {
            eprintln!("speaker: {e}");
            if matches!(e.kind(), cpal::ErrorKind::DeviceNotAvailable | cpal::ErrorKind::StreamInvalidated) {
                lost.store(true, Relaxed);
            }
        },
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
}

impl Computer {
    /// Another choice in `devices` counts from the next recording or answer on.
    pub fn new(devices: Arc<Mutex<Devices>>) -> Computer {
        Computer { devices, mic: None, out: None }
    }

    fn out(&mut self) -> Option<&mut Out> {
        if self.out.as_ref().is_some_and(|o| o.lost.load(Relaxed)) {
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
            let id = lock(&self.devices).speaker.clone();
            self.out = Out::open(&id).map_err(|e| eprintln!("speaker: {e}")).ok();
        }
        self.out.as_mut()
    }
}

impl Sound for Computer {
    fn listen(&mut self) -> Result<(), &'static str> {
        let id = lock(&self.devices).microphone.clone();
        let mic = Mic::open(&id).map_err(|e| {
            eprintln!("microphone: {e}");
            "microphone"
        })?;
        self.mic = Some(mic);
        Ok(())
    }

    fn heard(&mut self) -> Result<Clip, &'static str> {
        let mic = self.mic.take().ok_or("microphone")?;
        let samples = std::mem::take(&mut *lock(&mic.samples));
        eprintln!("microphone: {} ms of sound", samples.len() * 1000 / mic.rate as usize);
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

    fn tick(&mut self) {
        if self.waiting() > 0 {
            self.out(); // another one, if it was unplugged
        }
        if let Some(out) = &mut self.out {
            if !lock(&out.queue).clips.is_empty() {
                out.used = Instant::now();
            } else if out.used.elapsed() > Duration::from_secs(3) {
                self.out = None;
            }
        }
    }
}

/// The microphone for meetings. One of its own: meanwhile somebody may dictate.
pub struct Table {
    devices: Arc<Mutex<Devices>>,
    mic: Option<Mic>,
}

impl Table {
    pub fn new(devices: Arc<Mutex<Devices>>) -> Table {
        Table { devices, mic: None }
    }
}

impl Microphone for Table {
    fn open(&mut self) -> Result<u32, &'static str> {
        let id = lock(&self.devices).microphone.clone();
        let mic = Mic::open(&id).map_err(|e| {
            eprintln!("microphone: {e}");
            "microphone"
        })?;
        Ok(self.mic.insert(mic).rate)
    }

    fn read(&mut self) -> Option<Vec<f32>> {
        let mic = self.mic.as_ref().filter(|m| !m.lost.load(Relaxed))?;
        Some(std::mem::take(&mut *lock(&mic.samples)))
    }

    fn level(&self) -> f32 {
        self.mic.as_ref().map_or(0.0, |m| m.level.get())
    }

    fn close(&mut self) {
        self.mic = None;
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

    #[test]
    fn tone_over_an_answer() {
        let mut q = Queue { clips: [vec![0.1; 2]].into(), tone: vec![0.5; 3], ..Queue::default() };
        let mut out = [0.0; 4];
        q.fill(&mut out);
        assert_eq!(out, [0.6, 0.6, 0.5, 0.0]);
    }
}
