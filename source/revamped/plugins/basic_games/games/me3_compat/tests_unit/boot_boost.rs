//! Unit tests of boot_boost.rs: the header cache (its format, writing, reading
//! and pruning), the RSA key reader and the small helpers. What mounts the
//! game's archives through its device manager needs the game and is marked
//! `cov-exclude` in the source.

use super::*;
use crate::tests::{env_lock, scratch};
use std::sync::atomic::{AtomicUsize, Ordering};

const OLD: Duration = Duration::from_secs(61 * 24 * 60 * 60);

fn age(path: &Path, by: Duration) {
    let file = std::fs::File::options().write(true).open(path).unwrap();
    file.set_modified(SystemTime::now() - by).unwrap();
}

fn modified_ago(path: &Path) -> Duration {
    SystemTime::now()
        .duration_since(std::fs::metadata(path).unwrap().modified().unwrap())
        .unwrap_or_default()
}

fn base64_encode(bytes: &[u8]) -> String {
    const TABLE: &[u8] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::new();
    for chunk in bytes.chunks(3) {
        let n = chunk.iter().enumerate().fold(0u32, |n, (i, &b)| n | (b as u32) << (16 - 8 * i));
        for i in 0..4 {
            if i <= chunk.len() {
                out.push(TABLE[(n >> (18 - 6 * i) & 63) as usize] as char);
            } else {
                out.push('=');
            }
        }
    }
    out
}

fn der(tag: u8, contents: &[u8]) -> Vec<u8> {
    let mut out = vec![tag];
    if contents.len() < 0x80 {
        out.push(contents.len() as u8);
    } else if contents.len() < 0x100 {
        out.extend([0x81, contents.len() as u8]);
    } else {
        out.extend([0x82, (contents.len() >> 8) as u8, contents.len() as u8]);
    }
    out.extend(contents);
    out
}

/// A PKCS#1 public key in PEM whose modulus is `size` bytes, with the leading
/// zero a DER integer needs when the top bit is set.
fn pem(size: usize, leading_zero: bool) -> String {
    let mut modulus = Vec::new();
    if leading_zero {
        modulus.push(0);
    }
    modulus.push(if leading_zero { 0x80 } else { 0x40 });
    modulus.extend(std::iter::repeat(0x11).take(size - 1));
    let mut body = der(0x02, &modulus);
    body.extend(der(0x02, &[1, 0, 1]));
    let key = der(0x30, &body);
    let text = base64_encode(&key);
    let lines: Vec<&str> = text.as_bytes().chunks(64).map(|c| std::str::from_utf8(c).unwrap()).collect();
    format!("-----BEGIN RSA PUBLIC KEY-----\n{}\n-----END RSA PUBLIC KEY-----\n", lines.join("\n"))
}

fn block_size(key: &[u8]) -> Result<usize, String> {
    rsa_block_size(key.as_ptr(), key.len())
}

#[test]
fn base64_decodes_with_and_without_padding() {
    assert_eq!(base64_decode("TWFu").unwrap(), b"Man");
    assert_eq!(base64_decode("TWE=").unwrap(), b"Ma");
    assert_eq!(base64_decode("TQ==").unwrap(), b"M");
    assert_eq!(base64_decode("TQ").unwrap(), b"M");
    assert_eq!(base64_decode("+/8=").unwrap(), [0xfb, 0xff]);
    assert_eq!(base64_decode("").unwrap(), b"");
    assert!(base64_decode("TW*u").is_none());
    let data: Vec<u8> = (0..=255).collect();
    assert_eq!(base64_decode(&base64_encode(&data)).unwrap(), data);
}

#[test]
fn der_items_read_short_and_long_lengths() {
    let short = der(0x02, &[1, 2, 3]);
    let followed = [short.clone(), vec![9]].concat();
    let (rest, contents) = der_item(&followed, 0x02).unwrap();
    assert_eq!(contents, [1, 2, 3]);
    assert_eq!(rest, [9]);

    let long = der(0x30, &[7; 200]);
    assert_eq!(long[1], 0x81);
    assert_eq!(der_item(&long, 0x30).unwrap().1.len(), 200);
    let longer = der(0x30, &[7; 300]);
    assert_eq!(longer[1], 0x82);
    assert_eq!(der_item(&longer, 0x30).unwrap().1.len(), 300);

    assert!(der_item(&short, 0x30).is_none(), "another tag");
    assert!(der_item(&[], 0x02).is_none());
    assert!(der_item(&[0x02], 0x02).is_none(), "no length");
    assert!(der_item(&[0x02, 5, 1, 2], 0x02).is_none(), "cut short");
    assert!(der_item(&[0x02, 0x82, 1], 0x02).is_none(), "length cut short");
}

#[test]
fn the_rsa_block_is_the_modulus_without_its_leading_zero() {
    assert_eq!(block_size(pem(256, true).as_bytes()).unwrap(), 256);
    assert_eq!(block_size(pem(128, true).as_bytes()).unwrap(), 128);
    assert_eq!(block_size(pem(128, false).as_bytes()).unwrap(), 128, "no zero to drop");
    // the game's length may count a terminating zero, and what follows it is ignored
    let mut with_nul = pem(256, true).into_bytes();
    with_nul.push(0);
    with_nul.extend(b"garbage");
    assert_eq!(block_size(&with_nul).unwrap(), 256);
}

#[test]
fn a_bad_rsa_key_is_refused_with_a_reason() {
    assert_eq!(rsa_block_size(std::ptr::null(), 10).unwrap_err(), "no key");
    assert_eq!(block_size(b"").unwrap_err(), "no key");
    assert_eq!(block_size(&[0xff, 0xfe, 0xfd]).unwrap_err(), "the key is not text");
    assert_eq!(block_size(b"hello\nworld").unwrap_err(), "malformed PEM");
    assert_eq!(block_size(b"-----BEGIN RSA PUBLIC KEY-----\n@@@@\n-----END RSA PUBLIC KEY-----\n").unwrap_err().as_str(), "malformed key");
    // a sequence whose first item is not an integer
    let key = der(0x30, &der(0x04, &[1, 2, 3]));
    let wrong = format!("-----BEGIN RSA PUBLIC KEY-----\n{}\n-----END RSA PUBLIC KEY-----\n", base64_encode(&key));
    assert_eq!(block_size(wrong.as_bytes()).unwrap_err(), "malformed modulus");
    // base64 that is valid text but not valid base64 (a stray character is dropped, a
    // lone character is not enough): characters outside the alphabet are filtered out
    // first, so the failure comes from the DER
    let not_der = "-----BEGIN RSA PUBLIC KEY-----\nQUJD\n-----END RSA PUBLIC KEY-----\n";
    assert_eq!(block_size(not_der.as_bytes()).unwrap_err(), "malformed key");
}

#[test]
fn wide_strings_are_null_terminated_and_measured_up_to_the_null() {
    let wide = wide_null(Path::new(r"C:\a\ü"));
    assert_eq!(*wide.last().unwrap(), 0);
    assert_eq!(wide.len(), 7);
    assert_eq!(wide_len(wide.as_ptr()), 6);
    assert_eq!(wide_len([0u16].as_ptr()), 0);
}

#[test]
fn a_cached_copy_round_trips_through_its_format() {
    let contents: Vec<u8> = (0..20_000u32).map(|i| (i % 251) as u8).collect();
    let file = encode_cache(contents.len() as u32, &contents);
    assert!(file.len() < contents.len(), "it is compressed");
    let (length, checksum) = cache_header(&file);
    assert_eq!(length as usize, contents.len());
    assert_eq!(checksum, xxh3::xxh3_64(&contents));
    let mut buffer = vec![0u8; length as usize];
    assert!(inflate_cached(&file, &mut buffer, checksum));
    assert_eq!(buffer, contents);
}

#[test]
fn a_damaged_cached_copy_is_not_handed_to_the_game() {
    let contents: Vec<u8> = (0..5_000u32).map(|i| (i * 7 % 253) as u8).collect();
    let file = encode_cache(contents.len() as u32, &contents);
    let (length, checksum) = cache_header(&file);
    let mut buffer = vec![0u8; length as usize];

    // the checksum of something else
    assert!(!inflate_cached(&file, &mut buffer, checksum ^ 1));
    // bytes of the deflate changed
    let mut damaged = file.clone();
    let middle = CACHE_HEADER + (damaged.len() - CACHE_HEADER) / 2;
    damaged[middle] ^= 0xff;
    assert!(!inflate_cached(&damaged, &mut buffer, checksum));
    // cut short
    let mut buffer = vec![0u8; length as usize];
    assert!(!inflate_cached(&file[..CACHE_HEADER + 10], &mut buffer, checksum));
    // not deflate at all
    let mut junk = file[..CACHE_HEADER].to_vec();
    junk.extend([0xff; 64]);
    assert!(!inflate_cached(&junk, &mut buffer, checksum));
    // longer than the buffer the header promised
    let mut small = vec![0u8; 100];
    assert!(!inflate_cached(&file, &mut small, checksum));
}

#[test]
fn a_copy_too_short_for_its_header_counts_as_missing() {
    let folder = scratch("cachefile");
    assert!(read_cache_file(&folder.join("none.bhd.zz2")).is_none());
    let short = folder.join("short.bhd.zz2");
    std::fs::write(&short, [0u8; CACHE_HEADER]).unwrap();
    assert!(read_cache_file(&short).is_none());
    std::fs::write(&short, [0u8; CACHE_HEADER + 1]).unwrap();
    assert_eq!(read_cache_file(&short).unwrap().len(), CACHE_HEADER + 1);
    let _ = std::fs::remove_dir_all(folder);
}

#[test]
fn a_copy_is_written_aside_and_renamed_into_place() {
    let folder = scratch("store");
    let hash = 0x1234_5678_9abc_def0_u128;
    let target = folder.join(format!("{hash:032x}.{CACHE_EXTENSION}"));
    store_cache(&folder, hash, &target, b"first").unwrap();
    assert_eq!(std::fs::read(&target).unwrap(), b"first");
    // it replaces the copy that was there
    store_cache(&folder, hash, &target, b"second").unwrap();
    assert_eq!(std::fs::read(&target).unwrap(), b"second");
    assert!(std::fs::read_dir(&folder).unwrap().all(|e| !e.unwrap().file_name().to_string_lossy().ends_with(".tmp")));
    // a folder that is not there: an error, and nothing left behind
    let missing = folder.join("missing");
    assert!(store_cache(&missing, hash, &missing.join("x"), b"x").is_err());
    // the target is a folder: the rename fails and the temporary file is removed
    let blocked = folder.join("blocked.bhd.zz2");
    std::fs::create_dir(&blocked).unwrap();
    std::fs::write(blocked.join("inside"), b"x").unwrap();
    assert!(store_cache(&folder, hash, &blocked, b"x").is_err());
    assert!(std::fs::read_dir(&folder).unwrap().all(|e| !e.unwrap().file_name().to_string_lossy().ends_with(".tmp")));
    let _ = std::fs::remove_dir_all(folder);
}

#[test]
fn reading_a_copy_again_makes_it_new() {
    let folder = scratch("touch");
    let path = folder.join("a.bhd.zz2");
    std::fs::write(&path, b"x").unwrap();
    age(&path, OLD);
    assert!(modified_ago(&path) > Duration::from_secs(60 * 24 * 60 * 60));
    touch(&path);
    assert!(modified_ago(&path) < Duration::from_secs(60));
    // a file that is not there: nothing happens
    touch(&folder.join("none"));
    let _ = std::fs::remove_dir_all(folder);
}

#[test]
fn old_copies_are_pruned_unless_this_run_used_them() {
    let folder = scratch("prune");
    let make = |name: &str, old: bool| {
        let path = folder.join(name);
        std::fs::write(&path, b"x").unwrap();
        if old {
            age(&path, OLD);
        }
        path
    };
    let stale = make("stale.bhd.zz2", true);
    let upper = make("UPPER.BHD.ZZ2", true);
    let used = make("used.bhd.zz2", true);
    let recent = make("recent.bhd.zz2", false);
    let other = make("notes.txt", true);
    let first_format = make("first.bhd.zz", true);
    mark_used(&used);
    prune_cache(&folder);
    assert!(!stale.exists());
    assert!(!upper.exists(), "the extension is compared without case");
    assert!(used.exists());
    assert!(recent.exists());
    assert!(other.exists());
    assert!(first_format.exists());
    // nothing to remove the second time; a folder that is not there is not an error
    prune_cache(&folder);
    prune_cache(&folder.join("missing"));
    let _ = std::fs::remove_dir_all(folder);
}

#[test]
fn the_prune_runs_on_a_thread_after_its_delay() {
    let folder = scratch("schedule");
    let stale = folder.join("stale.bhd.zz2");
    std::fs::write(&stale, b"x").unwrap();
    age(&stale, OLD);
    schedule_prune_after(folder.clone(), Duration::ZERO).unwrap().join().unwrap();
    assert!(!stale.exists());
    // the real delay is minutes: nothing is waited for here
    schedule_cache_prune(folder.clone());
    let _ = std::fs::remove_dir_all(folder);
}

#[test]
fn the_cache_folder_is_made_under_local_app_data_and_cleaned_of_leftovers() {
    let _env = env_lock();
    let base = scratch("cachefolder");
    let saved = std::env::var_os("LOCALAPPDATA");

    std::env::remove_var("LOCALAPPDATA");
    assert!(cache_folder().is_none());

    std::env::set_var("LOCALAPPDATA", &base);
    let folder = cache_folder().unwrap();
    assert_eq!(folder, base.join("MO2 Revamped").join("BootBoost"));
    assert!(folder.is_dir());
    // copies in the first format and leftovers of an interrupted write go; the current format stays
    for name in ["a.bhd.zz", "B.BHD.ZZ", "c.tmp", "d.bhd.zz2", "e.txt"] {
        std::fs::write(folder.join(name), b"x").unwrap();
    }
    assert_eq!(cache_folder().unwrap(), folder);
    let mut left: Vec<String> = std::fs::read_dir(&folder)
        .unwrap()
        .map(|e| e.unwrap().file_name().to_string_lossy().into_owned())
        .collect();
    left.sort();
    assert_eq!(left, ["d.bhd.zz2", "e.txt"]);

    // a base that is a file: the folder cannot be made
    let file = base.join("a-file");
    std::fs::write(&file, b"x").unwrap();
    std::env::set_var("LOCALAPPDATA", &file);
    assert!(cache_folder().is_none());

    match saved {
        Some(value) => std::env::set_var("LOCALAPPDATA", value),
        None => std::env::remove_var("LOCALAPPDATA"),
    }
    let _ = std::fs::remove_dir_all(base);
}

static MOUNTS: AtomicUsize = AtomicUsize::new(0);

unsafe extern "C" fn fake_mount(_: *const u16, _: *const u16, _: *const u16, _: DlStdAllocator, _: *const u8, _: usize) -> bool {
    MOUNTS.fetch_add(1, Ordering::SeqCst);
    true
}

#[test]
fn without_the_game_the_hook_lets_the_game_mount_the_archive_itself() {
    let _env = env_lock();
    let base = scratch("hook");
    let saved = std::env::var_os("LOCALAPPDATA");

    // no cache folder: installing fails before anything is hooked
    std::env::remove_var("LOCALAPPDATA");
    assert_eq!(install(None).unwrap_err(), "no cache folder");
    // with one, the game's MountEbl is not in this program
    std::env::set_var("LOCALAPPDATA", &base);
    let allocator = crate::mem_patch::main_allocator();
    assert_eq!(install(Some(allocator)).unwrap_err(), "MountEbl not found");
    assert_eq!(MAIN_ALLOCATOR.get().copied(), Some(allocator as usize));

    // the game's device manager is not found either (once, then remembered); me3's
    // asset code reads which game this is, as DllMain sets it for the real one
    std::env::set_var("ME3_GAME_LAUNCHED", crate::launched_game(false));
    assert!(device_manager().is_none());
    assert!(device_manager().is_none());

    // the hook then mounts the archive the way the game would have
    let allocator: DlStdAllocator = unsafe { mem::transmute(NonNull::<u8>::dangling()) };
    let _ = TRAMPOLINE.set(fake_mount);
    let before = MOUNTS.load(Ordering::SeqCst);
    let mounted = unsafe {
        mount_ebl_hook(std::ptr::null(), std::ptr::null(), std::ptr::null(), allocator, std::ptr::null(), 0)
    };
    assert!(mounted);
    assert_eq!(MOUNTS.load(Ordering::SeqCst), before + 1);
    let result = load_cached(std::ptr::null(), allocator, std::ptr::null(), 0, &|_| true);
    assert_eq!(result.unwrap_err(), "no device manager");

    match saved {
        Some(value) => std::env::set_var("LOCALAPPDATA", value),
        None => std::env::remove_var("LOCALAPPDATA"),
    }
    let _ = std::fs::remove_dir_all(base);
}
