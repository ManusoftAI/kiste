//! Android's side of phone.rs, called by client/android, Core.kt.
use super::{act, note, seen, wake};
use jni::objects::{GlobalRef, JClass, JObject, JString, JValue};
use jni::{JNIEnv, JavaVM};
use kiste_core::Need;
use std::sync::OnceLock;
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};
use std::time::Instant;

/// The class Core, found once: other threads than that of the window cannot find it by its name.
static CORE: OnceLock<(JavaVM, GlobalRef)> = OnceLock::new();
/// The library for sound needs to know the program, but the window insists on being the one that says so.
static LENT: AtomicBool = AtomicBool::new(false);

fn call<T>(f: impl FnOnce(&mut JNIEnv, &JClass) -> jni::errors::Result<T>) -> Option<T> {
    let (vm, core) = CORE.get()?;
    let mut env = vm.attach_current_thread_as_daemon().ok()?;
    let done = env.with_local_frame(8, |env| f(env, core.as_obj().into()));
    if env.exception_check().unwrap_or(false) {
        let _ = env.exception_describe();
        let _ = env.exception_clear();
    }
    done.ok()
}

#[unsafe(no_mangle)]
pub extern "system" fn Java_io_github_manusoftai_kiste_Core_begin(mut env: JNIEnv, core: JClass, program: JObject, folder: JString) {
    let (Ok(vm), Ok(core), Ok(program), Ok(folder)) = (env.get_java_vm(), env.new_global_ref(core), env.new_global_ref(program), env.get_string(&folder)) else { return };
    unsafe { ndk_context::initialize_android_context(vm.get_java_vm_pointer().cast(), program.as_obj().as_raw().cast()) };
    LENT.store(true, Relaxed);
    std::mem::forget(program); // needed for as long as we run
    let _ = CORE.set((vm, core));
    wake(&String::from(folder), |news| {
        call(|env, core| {
            let news = env.new_string(news)?;
            env.call_static_method(core, "tell", "(Ljava/lang/String;)V", &[JValue::Object(&news)])?.v()
        });
    });
}

/// Right before there is a window for the first time.
#[unsafe(no_mangle)]
pub extern "system" fn Java_io_github_manusoftai_kiste_Core_window(_: JNIEnv, _: JClass) {
    if LENT.swap(false, Relaxed) {
        unsafe { ndk_context::release_android_context() };
    }
}

#[unsafe(no_mangle)]
pub extern "system" fn Java_io_github_manusoftai_kiste_Core_act(mut env: JNIEnv, _: JClass, what: JString) {
    if let Ok(what) = env.get_string(&what) {
        act(&String::from(what));
    }
}

/// Other sound stops meanwhile and goes on afterwards. Without the permission the window asks for it, which takes as long as it takes.
pub fn session(need: Need) -> bool {
    let began = Instant::now();
    let fine = call(|env, core| env.call_static_method(core, "need", "(I)Z", &[JValue::Int(need as i32)])?.z()).unwrap_or(false);
    if need == Need::Microphone {
        note(if fine { format!("{need:?}, {}, {} ms", seen(), began.elapsed().as_millis()) } else { format!("{need:?}, {}, refused", seen()) });
    }
    fine || need != Need::Microphone
}

pub fn copy(text: &str) -> bool {
    call(|env, core| {
        let text = env.new_string(text)?;
        env.call_static_method(core, "copy", "(Ljava/lang/String;)Z", &[JValue::Object(&text)])?.z()
    })
    .unwrap_or(false)
}

pub fn pin() -> bool {
    call(|env, core| env.call_static_method(core, "pin", "()Z", &[])?.z()).unwrap_or(false)
}
