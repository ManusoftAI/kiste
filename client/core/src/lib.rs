//! The Kiste without a box: talks to the server, knows what the key means and in which order answers are read out.
//! Nothing in here knows a window or a system, so the same code runs on a computer and on a phone.
mod cursor;
mod engine;
mod key;
mod link;
mod meeting;
mod remote;
mod server;
mod sound;
#[cfg(feature = "sound")]
mod sound_cpal;

pub use cursor::Cursor;
pub use engine::{Command, Engine, State, View};
pub use link::Link;
pub use meeting::{Listing, MeetingView, Meetings, Microphone, Phase};
pub use remote::listen;
pub use server::{Ask, Client, Dictated, Failure, Meeting, Question};
pub use sound::{Clip, Sound, Tone};
#[cfg(feature = "sound")]
pub use sound_cpal::{Computer, Devices, Table};
