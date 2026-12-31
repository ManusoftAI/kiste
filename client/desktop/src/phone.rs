//! What only a phone needs.

/// Without this an iPhone records nothing: a program has to say first that it wants to listen and to speak. The answer comes out of the
/// loudspeaker, not out of the small one at the ear, and out of a headset if there is one.
#[cfg(target_os = "ios")]
pub fn sound() {
    use objc2_avf_audio::{AVAudioSession, AVAudioSessionCategoryOptions, AVAudioSessionCategoryPlayAndRecord};
    let set = || unsafe {
        let session = AVAudioSession::sharedInstance();
        let options = AVAudioSessionCategoryOptions::DefaultToSpeaker | AVAudioSessionCategoryOptions::AllowBluetoothA2DP;
        session.setCategory_withOptions_error(AVAudioSessionCategoryPlayAndRecord?, options).ok()?;
        session.setActive_error(true).ok()
    };
    if set().is_none() {
        eprintln!("sound: the phone refused");
    }
}

#[cfg(not(target_os = "ios"))]
pub fn sound() {}
