//! What a press of the key means, the same as on the box (key_logic.c): hold = talk, releasing sends it; press shortly =
//! the recording goes on, the next press sends it.
pub const HOLD_MS: u64 = 400;

#[derive(Clone, Copy, Debug, PartialEq, Default)]
pub enum Key {
    #[default]
    Idle,
    Pressed(u64),
    Latched,
}

#[derive(Debug, PartialEq)]
pub enum Act {
    Nothing,
    Start,
    Send,
}

impl Key {
    pub fn down(&mut self, now: u64, recording: bool) -> Act {
        match self {
            Key::Pressed(_) if recording => Act::Nothing, // a held key repeats on some systems
            Key::Latched if recording => {
                *self = Key::Idle;
                Act::Send
            }
            _ => {
                *self = Key::Pressed(now);
                Act::Start
            }
        }
    }

    pub fn up(&mut self, now: u64) -> Act {
        match *self {
            Key::Pressed(at) if now.saturating_sub(at) < HOLD_MS => {
                *self = Key::Latched;
                Act::Nothing
            }
            Key::Pressed(_) => {
                *self = Key::Idle;
                Act::Send
            }
            _ => Act::Nothing,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn hold_to_talk() {
        let mut k = Key::default();
        assert_eq!(k.down(1000, false), Act::Start);
        assert_eq!(k.down(1300, true), Act::Nothing);
        assert_eq!(k.up(2000), Act::Send);
        assert_eq!(k, Key::Idle);
    }

    #[test]
    fn press_twice() {
        let mut k = Key::default();
        assert_eq!(k.down(1000, false), Act::Start);
        assert_eq!(k.up(1100), Act::Nothing);
        assert_eq!(k.down(5000, true), Act::Send);
        assert_eq!(k.up(5100), Act::Nothing);
        assert_eq!(k, Key::Idle);
    }

    #[test]
    fn recording_ended_by_itself() {
        let mut k = Key::default();
        k.down(0, false);
        k.up(100);
        assert_eq!(k.down(9000, false), Act::Start);
    }
}
