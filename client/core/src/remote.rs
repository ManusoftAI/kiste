//! What was dictated to another device, such as the box, appears where the cursor stands here. This program keeps a call to the
//! server open, so that it also works through a network that lets nothing in. See `GET /api/cursor` in docs/protocol.md.
use crate::scribe::{Outcome, Place, Scribe};
use crate::server::{Client, Failure};
use std::sync::Arc;
use std::thread::{sleep, spawn};
use std::time::{Duration, Instant};

const WAIT_S: u32 = 25;
/// The text comes right after the question where it goes.
const FRESH: Duration = Duration::from_secs(60);

/// `ready`: the server in use and the seconds since somebody has touched this computer. None: nothing can or shall be written now.
pub fn listen(scribe: Arc<Scribe>, ready: impl Fn() -> Option<(Client, u64)> + Send + 'static) {
    spawn(move || {
        let mut place = None;
        loop {
            let Some((client, idle)) = ready() else {
                sleep(Duration::from_secs(1));
                continue;
            };
            match client.wanted(idle, WAIT_S) {
                // Asked again: meanwhile the screen may be locked, or it was switched off
                Ok(Some((id, look))) if ready().is_some_and(|(now, _)| now.same_server(&client)) => {
                    if look {
                        place = look_there(&scribe, &client, &id).map(|p| (p, Instant::now()));
                    } else {
                        write(&scribe, &client, &id, place.take().filter(|(_, at)| at.elapsed() < FRESH).map(|(p, _)| p));
                    }
                }
                Ok(_) => {}
                Err(Failure::Refused(..)) => sleep(client.pause * 20), // an older server, or a wrong token
                Err(Failure::Unreachable(_)) => sleep(client.pause * 3),
            }
        }
    });
}

fn look_there(scribe: &Scribe, client: &Client, id: &str) -> Option<Place> {
    let place = scribe.look(client, scribe.hands().front()?, true)?;
    client.looked(id, &place.said).ok()?;
    Some(place)
}

fn write(scribe: &Scribe, client: &Client, id: &str, place: Option<Place>) {
    let Some(program) = scribe.hands().front() else { return };
    // Refused: this computer was asleep and is too late
    let Ok(said) = client.take(id) else { return };
    let place = place.or_else(|| scribe.look(client, program, false)); // one from before is inserted without a question
    let fine = scribe.write(&said, Some(program), place.as_ref()) == Outcome::Written;
    if let Err(e) = client.written(id, fine) {
        eprintln!("from another device: the server does not know whether it is written: {e:?}");
    }
}
