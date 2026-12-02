//! Unit tests of lib.rs: the log, the decisions DllMain makes at load, the
//! regulation fix's clearing, and the BootBoost switch. DllMain's attach (which
//! hands the process to dearxan and the Reforged setup) only runs in the game
//! and is marked `cov-exclude` in the source.

use super::*;
use std::path::PathBuf;
use std::sync::atomic::{AtomicUsize, Ordering};

/// Tests that change the environment (LOCALAPPDATA, TMP, the ME3 and MO2
/// variables) take this first, across all the modules.
pub(crate) static ENV: Mutex<()> = Mutex::new(());

pub(crate) fn env_lock() -> std::sync::MutexGuard<'static, ()> {
    ENV.lock().unwrap_or_else(|poisoned| poisoned.into_inner())
}

/// A new empty folder of this test run.
pub(crate) fn scratch(name: &str) -> PathBuf {
    static COUNTER: AtomicUsize = AtomicUsize::new(0);
    let folder = std::env::temp_dir().join(format!(
        "me3compat-test-{}-{}-{name}",
        std::process::id(),
        COUNTER.fetch_add(1, Ordering::Relaxed)
    ));
    let _ = std::fs::remove_dir_all(&folder);
    std::fs::create_dir_all(&folder).unwrap();
    folder
}

/// Restores an environment variable when dropped.
struct Var(&'static str, Option<std::ffi::OsString>);

impl Var {
    fn set(name: &'static str, value: &str) -> Var {
        let old = std::env::var_os(name);
        std::env::set_var(name, value);
        Var(name, old)
    }
    fn unset(name: &'static str) -> Var {
        let old = std::env::var_os(name);
        std::env::remove_var(name);
        Var(name, old)
    }
}

impl Drop for Var {
    fn drop(&mut self) {
        match &self.1 {
            Some(value) => std::env::set_var(self.0, value),
            None => std::env::remove_var(self.0),
        }
    }
}

#[test]
fn the_log_writes_lines_with_the_time_and_the_level() {
    let folder = scratch("log");
    let path = folder.join("test.log");
    let log = FileLog(Mutex::new(Some(File::create(&path).unwrap())));
    let info = log::Metadata::builder().level(log::Level::Info).build();
    let debug = log::Metadata::builder().level(log::Level::Debug).build();
    assert!(log::Log::enabled(&log, &info));
    assert!(!log::Log::enabled(&log, &debug));
    log::Log::log(&log, &log::Record::builder().args(format_args!("hello {}", 7)).level(log::Level::Warn).build());
    log::Log::log(&log, &log::Record::builder().args(format_args!("hidden")).level(log::Level::Trace).build());
    log::Log::flush(&log);
    let text = std::fs::read_to_string(&path).unwrap();
    assert!(text.contains(" s] [WARN] hello 7\n"), "{text}");
    assert!(text.starts_with('['));
    assert!(!text.contains("hidden"));

    // without a file the line goes nowhere, and does not fail
    let none = FileLog(Mutex::new(None));
    log::Log::log(&none, &log::Record::builder().args(format_args!("x")).level(log::Level::Info).build());
    let _ = std::fs::remove_dir_all(folder);
}

#[test]
fn the_log_file_is_named_for_the_game_and_made_in_the_temp_folder() {
    let _env = env_lock();
    let folder = scratch("openlog");
    let _tmp = Var::set("TMP", folder.to_str().unwrap());
    let _temp = Var::set("TEMP", folder.to_str().unwrap());
    open_log(false);
    assert!(folder.join("EldenRingMO2Me3Compat.log").exists());
    open_log(true);
    assert!(folder.join("NightreignMO2Me3Compat.log").exists());
    log::info!("a line for the log");
    // a temp folder that is not there: no log, and no failure
    let _gone = Var::set("TMP", folder.join("missing").to_str().unwrap());
    let _gone2 = Var::set("TEMP", folder.join("missing").to_str().unwrap());
    open_log(false);
    assert!(!folder.join("missing").exists());
}

#[test]
fn a_panic_in_a_callback_is_kept_inside_it() {
    let ran = std::cell::Cell::new(false);
    without_panics("test", || ran.set(true));
    assert!(ran.get());
    without_panics("test", || panic!("on purpose"));
}

#[test]
fn nightreign_is_told_by_the_executable_name() {
    assert!(is_nightreign(Some(PathBuf::from(r"C:\Games\Nightreign\NIGHTREIGN.exe"))));
    assert!(!is_nightreign(Some(PathBuf::from(r"C:\Games\ELDEN RING\Game\eldenring.exe"))));
    assert!(!is_nightreign(Some(PathBuf::from(r"C:\"))));
    assert!(!is_nightreign(None));
    assert_eq!(launched_game(true), "\"nightreign\"");
    assert_eq!(launched_game(false), "\"eldenring\"");
}

#[test]
fn the_reforged_setup_runs_only_for_elden_ring_with_an_attach_config() {
    // not Reforged: BootBoost only, plus the regulation fix when MO2 asks (Elden Ring)
    assert_eq!(boot_boost_only(false, false, None), Some(false));
    assert_eq!(boot_boost_only(false, false, Some("1")), Some(true));
    assert_eq!(boot_boost_only(false, false, Some("0")), Some(false));
    assert_eq!(boot_boost_only(false, false, Some("yes")), Some(false));
    // Reforged
    assert_eq!(boot_boost_only(false, true, None), None);
    assert_eq!(boot_boost_only(false, true, Some("1")), None);
    // Nightreign never follows a left-over attach config, and never gets the regulation fix
    assert_eq!(boot_boost_only(true, true, None), Some(false));
    assert_eq!(boot_boost_only(true, false, Some("1")), Some(false));
}

#[test]
fn the_attach_prelude_sets_up_the_log_and_the_environment() {
    let _env = env_lock();
    let folder = scratch("attach");
    let _tmp = Var::set("TMP", folder.to_str().unwrap());
    let _temp = Var::set("TEMP", folder.to_str().unwrap());

    // nothing set: me3 gets the game from the executable's name, and no Reforged
    let launched = Var::unset("ME3_GAME_LAUNCHED");
    let attach = Var::unset("ME3_ATTACH_CONFIG");
    let regulation = Var::unset("ELDENRING_MO2_REGULATION_FIX");
    assert_eq!(prepare_attach(), Some(false));
    assert_eq!(std::env::var("ME3_GAME_LAUNCHED").unwrap(), "\"eldenring\"");
    assert!(folder.join("EldenRingMO2Me3Compat.log").exists());

    // MO2 asked for the regulation fix
    std::env::set_var("ELDENRING_MO2_REGULATION_FIX", "1");
    assert_eq!(prepare_attach(), Some(true));

    // a launcher's own value stays; Reforged's config means the Reforged setup
    std::env::set_var("ME3_GAME_LAUNCHED", "\"other\"");
    std::env::set_var("ME3_ATTACH_CONFIG", "C:\\config.toml");
    assert_eq!(prepare_attach(), None);
    assert_eq!(std::env::var("ME3_GAME_LAUNCHED").unwrap(), "\"other\"");
    drop((launched, attach, regulation));
}

#[test]
fn only_the_attach_reason_starts_anything() {
    // thread attach, thread detach, process detach
    for reason in [0, 2, 3] {
        assert_eq!(DllMain(std::ptr::null_mut(), reason, std::ptr::null_mut()), 1);
    }
}

#[test]
fn the_raw_regulation_is_cleared_length_first_and_only_when_there_is() {
    let mut data = [1u8; 8];
    let mut manager = CSRegulationManager {
        _vtable: 0,
        _regulation_step: std::ptr::null_mut(),
        _param_res_caps: [0; 4],
        raw_regulation: NonNull::new(data.as_mut_ptr()),
        raw_regulation_len: 8,
    };
    assert_eq!(unsafe { clear_regulation(&mut manager) }, Some(8));
    assert!(manager.raw_regulation.is_none());
    assert_eq!(manager.raw_regulation_len, 0);
    // nothing left to clear
    assert_eq!(unsafe { clear_regulation(&mut manager) }, None);
    // a length without a buffer, and a buffer with no length, are left as they are
    manager.raw_regulation_len = 5;
    assert_eq!(unsafe { clear_regulation(&mut manager) }, None);
    assert_eq!(manager.raw_regulation_len, 5);
    manager.raw_regulation_len = 0;
    manager.raw_regulation = NonNull::new(data.as_mut_ptr());
    assert_eq!(unsafe { clear_regulation(&mut manager) }, None);
    assert!(manager.raw_regulation.is_some());
}

#[test]
fn bootboost_stays_off_when_the_profile_says_so() {
    let _env = env_lock();
    let _off = Var::set("ELDENRING_MO2_BOOT_BOOST", "0");
    install_boot_boost(None);
}

#[test]
fn bootboost_is_not_installed_in_a_program_without_the_game() {
    let _env = env_lock();
    let folder = scratch("bootboost");
    let _local = Var::set("LOCALAPPDATA", folder.to_str().unwrap());
    let _on = Var::set("ELDENRING_MO2_BOOT_BOOST", "1");
    // the game's MountEbl is not here: the message is logged and nothing is hooked
    install_boot_boost(None);
    assert!(folder.join("MO2 Revamped").join("BootBoost").is_dir());
}
