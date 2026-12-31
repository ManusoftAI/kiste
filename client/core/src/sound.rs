//! What the engine needs from microphone and speaker. A computer does it with sound_cpal.rs, a phone may bring its own.
use std::f32::consts::PI;
use std::io::Cursor;

/// Sound with one channel.
#[derive(Clone, Debug, PartialEq)]
pub struct Clip {
    pub rate: u32,
    pub samples: Vec<f32>,
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Tone {
    /// The microphone listens.
    Listening,
    /// The recording is over.
    Over,
    /// That did not work.
    Dull,
    /// The answer has been read out.
    Finished,
    /// Something is ready that took its time.
    Gong,
}

/// Errors are short names, the window has the sentences for them: "microphone", "speaker".
pub trait Sound: Send {
    fn listen(&mut self) -> Result<(), &'static str>;
    /// Ends the recording and returns it.
    fn heard(&mut self) -> Result<Clip, &'static str>;
    /// How loud it is right now, 0 to 1: the microphone while it is on, otherwise the speaker.
    fn level(&self) -> f32;
    /// Plays after what is already waiting.
    fn play(&mut self, clip: Clip) -> Result<(), &'static str>;
    /// How many clips have not been played to their end.
    fn waiting(&self) -> usize;
    fn pause(&mut self, on: bool);
    /// Forgets everything that is waiting, at once.
    fn silence(&mut self);
    /// Not counted in `waiting`.
    fn tone(&mut self, tone: Tone);
    /// Called about every 50 ms, to let go of devices nobody needs. `busy`: an answer or a text is still awaited.
    fn tick(&mut self, _busy: bool) {}
}

impl Clip {
    pub fn seconds(&self) -> f32 {
        self.samples.len() as f32 / self.rate as f32
    }

    pub fn from_wav(data: &[u8]) -> Option<Clip> {
        let mut wav = hound::WavReader::new(Cursor::new(data)).ok()?;
        let spec = wav.spec();
        let flat: Vec<f32> = match spec.sample_format {
            hound::SampleFormat::Float => wav.samples::<f32>().collect::<Result<_, _>>().ok()?,
            hound::SampleFormat::Int => {
                let full = (1i64 << (spec.bits_per_sample - 1)) as f32;
                wav.samples::<i32>().map(|s| s.map(|s| s as f32 / full)).collect::<Result<_, _>>().ok()?
            }
        };
        let channels = spec.channels.max(1) as usize;
        let samples = flat.chunks(channels).map(|c| c.iter().sum::<f32>() / c.len() as f32).collect();
        Some(Clip { rate: spec.sample_rate, samples })
    }

    /// 16 bit.
    pub fn to_wav(&self) -> Vec<u8> {
        let spec = hound::WavSpec { channels: 1, sample_rate: self.rate, bits_per_sample: 16, sample_format: hound::SampleFormat::Int };
        let mut out = Cursor::new(Vec::new());
        let mut wav = hound::WavWriter::new(&mut out, spec).expect("a header in memory");
        for s in &self.samples {
            wav.write_sample((s.clamp(-1.0, 1.0) * 32767.0) as i16).expect("memory");
        }
        wav.finalize().expect("memory");
        out.into_inner()
    }

    pub fn at_rate(self, rate: u32) -> Clip {
        use rubato::{Fft, FixedSync, Resampler, audioadapter_buffers::direct::SequentialSliceOfVecs};
        if rate == self.rate || self.samples.is_empty() {
            return Clip { rate, ..self };
        }
        let frames = self.samples.len();
        let input = [self.samples];
        let samples = Fft::<f32>::new(self.rate as usize, rate as usize, 1024, 1, FixedSync::Both)
            .ok()
            .and_then(|mut fft| {
                let input = SequentialSliceOfVecs::new(&input, 1, frames).ok()?;
                Some(fft.process_all(&input, frames, None).ok()?.take_data())
            })
            .unwrap_or_default();
        Clip { rate, samples }
    }
}

impl Tone {
    /// The same sounds as the box makes, see play_tone() in voice_engine.c.
    pub fn clip(self, rate: u32) -> Clip {
        if self == Tone::Gong {
            return gong(rate);
        }
        if self == Tone::Finished {
            return finished(rate);
        }
        let (f1, f2, seconds, decay, loud) = match self {
            Tone::Listening => (1318.5, 1760.0, 0.18, 18.0, 0.28),
            Tone::Over => (784.0, 523.3, 0.26, 12.0, 0.28),
            Tone::Dull | Tone::Gong | Tone::Finished => (196.0, 196.0, 0.09, 40.0, 0.39),
        };
        let half = seconds * 0.4;
        let samples = (0..(rate as f32 * seconds) as usize)
            .map(|i| {
                let t = i as f32 / rate as f32;
                let (f, u) = if t < half { (f1, t) } else { (f2, t - half) };
                loud * (2.0 * PI * f * u).sin() * (-u * decay).exp() * (u / 0.002).min(1.0) // no click
            })
            .collect();
        Clip { rate, samples }
    }
}

/// Three notes downwards, see tell_finished() in voice_engine.c.
fn finished(rate: u32) -> Clip {
    let each = rate as usize * 12 / 100;
    let sample = |i: usize| {
        let (f, u) = ([784.0, 659.3, 523.3][i / each], (i % each) as f32 / rate as f32);
        0.24 * (2.0 * PI * f * u).sin() * (-u * 14.0).exp() * (u / 0.002).min(1.0)
    };
    Clip { rate, samples: (0..each * 3).map(sample).collect() }
}

/// See play_gong() in voice_engine.c.
fn gong(rate: u32) -> Clip {
    let ring = |f: f32, t: f32, decay: f32| if t < 0.0 { 0.0 } else { 0.3 * (2.0 * PI * f * t).sin() * (-t * decay).exp() };
    let sample = |i| {
        let t = i as f32 / rate as f32;
        (ring(880.0, t, 6.0) + ring(659.3, t - 0.22, 5.0)) * (t / 0.002).min(1.0)
    };
    Clip { rate, samples: (0..rate as usize * 7 / 10).map(sample).collect() }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sine(rate: u32, seconds: f32) -> Clip {
        let n = (rate as f32 * seconds) as usize;
        Clip { rate, samples: (0..n).map(|i| 0.5 * (2.0 * PI * 440.0 * i as f32 / rate as f32).sin()).collect() }
    }

    #[test]
    fn wav_there_and_back() {
        let clip = sine(16000, 0.1);
        let back = Clip::from_wav(&clip.to_wav()).unwrap();
        assert_eq!((back.rate, back.samples.len()), (16000, 1600));
        assert!(clip.samples.iter().zip(&back.samples).all(|(a, b)| (a - b).abs() < 0.001));
        assert_eq!(Clip::from_wav(b"nothing"), None);
    }

    #[test]
    fn stereo_becomes_mono() {
        let spec = hound::WavSpec { channels: 2, sample_rate: 8000, bits_per_sample: 16, sample_format: hound::SampleFormat::Int };
        let mut out = Cursor::new(Vec::new());
        let mut wav = hound::WavWriter::new(&mut out, spec).unwrap();
        for s in [16384i16, 0, 16384, 0] {
            wav.write_sample(s).unwrap();
        }
        wav.finalize().unwrap();
        assert_eq!(Clip::from_wav(&out.into_inner()).unwrap().samples, [0.25, 0.25]);
    }

    #[test]
    fn other_rate_same_sound() {
        for (from, to) in [(48000, 16000), (44100, 16000), (24000, 48000), (24000, 44100)] {
            let got = sine(from, 1.0).at_rate(to);
            assert!((got.seconds() - 1.0).abs() < 0.001, "{from} {to}: {}", got.seconds());
            let want = sine(to, 1.0);
            let middle = to as usize / 4..to as usize * 3 / 4;
            let off = got.samples[middle.clone()].iter().zip(&want.samples[middle]).map(|(a, b)| (a - b).abs()).fold(0.0, f32::max);
            let one_sample = 0.5 * 2.0 * PI * 440.0 / to as f32; // it may be shifted by half of one
            assert!(off < one_sample, "{from} {to}: off by {off}");
        }
    }

    #[test]
    fn tones_are_short_and_not_too_loud() {
        for tone in [Tone::Listening, Tone::Over, Tone::Dull, Tone::Gong, Tone::Finished] {
            let clip = tone.clip(48000);
            assert!(clip.seconds() < 0.71 && clip.samples.iter().all(|s| s.abs() < 0.6) && clip.samples[0] == 0.0);
        }
    }
}
