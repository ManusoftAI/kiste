//! What was dictated to another device, such as the box, appears where the cursor stands here. This program keeps a call to the
//! server open, so that it also works through a network that lets nothing in. See `GET /api/cursor` in docs/protocol.md.
use crate::cursor::Cursor;
use crate::server::{Client, Failure};
use std::sync::Arc;
use std::thread::{sleep, spawn};
use std::time::Duration;

const WAIT_S: u32 = 25;

/// `ready`: the server in use and the seconds since somebody has touched this computer. None: nothing can or shall be written now.
pub fn listen(cursor: Arc<dyn Cursor>, ready: impl Fn() -> Option<(Client, u64)> + Send + 'static) {
    spawn(move || {
        loop {
            let Some((client, idle)) = ready() else {
                sleep(Duration::from_secs(1));
                continue;
            };
            match client.wanted(idle, WAIT_S) {
                // Asked again: meanwhile the screen may be locked, or it was switched off
                Ok(Some(id)) if ready().is_some_and(|(now, _)| now.same_server(&client)) => write(&*cursor, &client, &id),
                Ok(_) => {}
                Err(Failure::Refused(..)) => sleep(client.pause * 20), // an older server, or a wrong token
                Err(Failure::Unreachable(_)) => sleep(client.pause * 3),
            }
        }
    });
}

fn write(cursor: &dyn Cursor, client: &Client, id: &str) {
    let Some(program) = cursor.front() else { return };
    // Refused: this computer was asleep and is too late
    let Ok(said) = client.take(id) else { return };
    let fine = cursor.write(&said.text, said.enter, Some(program));
    if let Err(e) = client.written(id, fine) {
        eprintln!("from another device: the server does not know whether it is written: {e:?}");
    }
}
