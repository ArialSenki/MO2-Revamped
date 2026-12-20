//! Unit tests of mem_patch.rs: everything that does not need the game (the
//! allocator it puts in the game's place, the pattern search over code bytes,
//! the address arithmetic). What patches the running game is marked
//! `cov-exclude` in the source.
//!
//! The patterns are built from pieces at run time, so that no complete copy
//! of one sits in this test program's own image, where the searches over
//! `game().image()` would find it.

use super::*;

fn vtable() -> (NonNull<DlAllocator>, &'static DlAllocatorVtable) {
    let this = NonNull::from_ref(&MIMALLOC_DLALLOC);
    (this, unsafe { this.as_ref().vtable.as_ref() })
}

fn pieces(parts: &[&[u8]]) -> Vec<u8> {
    parts.iter().flat_map(|part| part.iter().copied()).collect()
}

/// `image` with a rip-relative displacement at `at` that points at `target`.
fn point(image: &mut [u8], at: usize, target: usize) {
    let displacement = target as i64 - (at as i64 + 4);
    image[at..at + 4].copy_from_slice(&(displacement as i32).to_le_bytes());
}

#[test]
fn rip_target_follows_the_displacement_from_the_end_of_the_field() {
    let mut buffer = [0u8; 64];
    buffer[4..8].copy_from_slice(&16i32.to_le_bytes());
    let base = buffer.as_ptr();
    assert_eq!(rip_target(&buffer[4..8]), unsafe { base.add(8 + 16) });
    buffer[4..8].copy_from_slice(&(-8i32).to_le_bytes());
    assert_eq!(rip_target(&buffer[4..8]), base);
}

#[test]
fn unique_capture_wants_exactly_one_match() {
    let re = Regex::new(r"(?s-u)A(.)Z").unwrap();
    assert_eq!(unique_capture(&re, b"..A1Z..", "thing").unwrap(), b"1");
    let none = unique_capture(&re, b"nothing", "thing").unwrap_err();
    assert_eq!(none, "thing pattern returned no matches");
    let twice = unique_capture(&re, b"A1ZA2Z", "thing").unwrap_err();
    assert!(twice.starts_with("thing pattern matched more than once"));
    let no_group = Regex::new(r"(?s-u)AZ").unwrap();
    let error = unique_capture(&no_group, b"AZ", "thing").unwrap_err();
    assert_eq!(error, "thing pattern has no address");
}

fn system_allocator_code(disp: [u8; 4]) -> Vec<u8> {
    pieces(&[
        &[0xe8, 1, 2, 3, 4],
        &[0x48, 0x8b, 0x74, 0x24, 0x30],
        &[0x48, 0x8b, 0x5c, 0x24, 0x38],
        &[0x48, 0x83, 0xc4, 0x20, 0x5f, 0xe9],
        &disp,
    ])
}

#[test]
fn the_system_allocator_is_found_by_its_call_site() {
    let mut text = vec![0x90u8; 256];
    let code = system_allocator_code([0; 4]);
    let at = 40;
    text[at..at + code.len()].copy_from_slice(&code);
    let field = at + code.len() - 4;
    point(&mut text, field, 200);
    let found = find_system_allocator(&text).unwrap();
    assert_eq!(found, unsafe { text.as_ptr().add(200) });

    // not there, and twice (an unknown game version)
    assert!(find_system_allocator(&[0x90; 64]).unwrap_err().contains("no matches"));
    text[120..120 + code.len()].copy_from_slice(&code);
    assert!(find_system_allocator(&text).unwrap_err().contains("more than once"));
}

#[test]
fn the_memory_vtable_is_found_by_the_code_that_sets_it() {
    let code_of = |disp: [u8; 4]| {
        pieces(&[
            &[0xe8, 9, 9, 9, 9, 0x90],
            &[0x48, 0x8d, 0x05],
            &disp,
            &[0x48, 0x89, 0x03, 0xc6, 0x83, 0x77, 0x02, 0, 0, 0],
            &[0x48, 0x8b, 0xc3, 0x48, 0x83, 0xc4, 0x28, 0x5b, 0xc3],
        ])
    };
    let mut image = vec![0u8; 512];
    let code = code_of([0; 4]);
    image[16..16 + code.len()].copy_from_slice(&code);
    let field = 16 + 9;
    point(&mut image, field, 300);
    let found = find_memory_vtable(&image).unwrap();
    assert_eq!(found as *const u8, unsafe { image.as_ptr().add(300) });
    assert!(find_memory_vtable(&[0u8; 64]).is_err());
}

/// An image with the two instructions that name the first and the last of the
/// allocator table's entries, the table at `first`..=`last` (in entries of 8).
fn table_image(first: usize, last: usize) -> Vec<u8> {
    let mut image = vec![0u8; 0x4000];
    let first_code = pieces(&[
        &[0x48, 0x89, 0x05],
        &[0; 4],
        &[0x4c, 0x8b, 0xc0, 0xba, 0x08, 0, 0, 0, 0x8d, 0x4a, 0x08],
    ]);
    image[0x100..0x100 + first_code.len()].copy_from_slice(&first_code);
    point(&mut image, 0x103, 0x2000 + first * 8);
    let last_code = pieces(&[
        &[0x48, 0x89, 0x3d],
        &[0; 4],
        &[0xc7, 0x44, 0x24, 0x20, 0xff, 0xff, 0xff, 0xff, 0x45, 0x33, 0xc9, 0x4c, 0x8b, 0xc7, 0x48, 0x8d, 0x15],
        &[5, 6, 7, 8],
    ]);
    image[0x200..0x200 + last_code.len()].copy_from_slice(&last_code);
    point(&mut image, 0x203, 0x2000 + last * 8);
    image
}

#[test]
fn the_allocator_table_is_the_range_the_two_instructions_name() {
    let image = table_image(0, 20);
    let (first, count) = allocator_range(&image).unwrap();
    assert_eq!(count, 21);
    assert_eq!(first as *const u8, unsafe { image.as_ptr().add(0x2000) });

    // a single entry
    assert_eq!(allocator_range(&table_image(3, 3)).unwrap().1, 1);
    // the first after the last
    assert_eq!(allocator_range(&table_image(5, 2)).unwrap_err(), "malformed allocator range");
    // a stray match far away is not the game's table
    assert!(allocator_range(&table_image(0, 300)).unwrap_err().contains("is not the game's table"));
    // the last of several matches counts
    let mut image = table_image(0, 10);
    let second = image[0x200..0x200 + 30].to_vec();
    image[0x300..0x300 + second.len()].copy_from_slice(&second);
    point(&mut image, 0x303, 0x2000 + 15 * 8);
    assert_eq!(allocator_range(&image).unwrap().1, 16);
    // missing pieces
    assert!(allocator_range(&[0u8; 64]).unwrap_err().contains("first allocator"));
    let mut no_last = table_image(0, 4);
    no_last[0x200..0x240].fill(0);
    assert_eq!(
        allocator_range(&no_last).unwrap_err(),
        "last allocator pattern returned no matches"
    );
}

#[test]
fn nothing_is_patched_in_a_program_that_is_not_the_game() {
    // this test program has none of the game's code: every search fails
    // before anything is changed
    assert!(hook_system_allocator().is_err());
    assert!(allocator_table().is_err());
    assert!(hook_heap_allocators().is_err());
    // no Steam either (an error here; where a steam_api64.dll can be loaded, it is hooked)
    let _ = after_steam_init(|| ());
}

#[test]
fn the_game_is_this_programs_image() {
    let exe = game();
    assert!(exe.image().len() > 4096);
    assert!(pe::section(exe, ".text").is_ok());
}

#[test]
fn a_heap_that_cannot_be_made_is_null() {
    // more than the address space: nothing to commit
    assert!(new_heap(usize::MAX / 2).0.is_null());
    // too small for mimalloc to take as an arena
    assert!(new_heap(4096).0.is_null());
    // a real one
    assert!(!new_heap(HEAP_SIZE).0.is_null());
}

#[test]
fn the_global_heap_serves_when_there_is_no_arena() {
    unsafe {
        let ptr = alloc_in(std::ptr::null_mut(), 100, 32);
        assert!(!ptr.is_null());
        assert_eq!(ptr as usize % 32, 0);
        ptr.write_bytes(7, 100);
        let grown = realloc_in(std::ptr::null_mut(), ptr, 5000, 32);
        assert!(!grown.is_null());
        assert_eq!(*grown.add(99), 7);
        mi_free(grown as _);
    }
}

#[test]
fn the_dl_allocator_hands_out_aligned_blocks_and_takes_them_back() {
    let (this, vt) = vtable();
    unsafe {
        let small = (vt.allocate)(this, 10);
        assert!(!small.is_null());
        assert_eq!(small as usize % 16, 0);
        assert!((vt.block_size)(this, small) >= 16, "sizes round up to the alignment");
        let wide = (vt.allocate_aligned)(this, 1000, 256);
        assert_eq!(wide as usize % 256, 0);
        let back = (vt.back_allocate)(this, 64);
        let back_aligned = (vt.back_allocate_aligned)(this, 64, 64);
        assert!(!back.is_null());
        assert_eq!(back_aligned as usize % 64, 0);

        small.write_bytes(0xab, 10);
        let grown = (vt.reallocate)(this, small, 4000);
        assert!(!grown.is_null());
        assert_eq!(*grown.add(9), 0xab, "the contents come along");
        let regrown = (vt.reallocate_aligned)(this, grown, 9000, 128);
        assert_eq!(regrown as usize % 128, 0);
        assert_eq!(*regrown.add(9), 0xab);
        let back_grown = (vt.back_reallocate)(this, back, 500);
        let back_grown = (vt.back_reallocate_aligned)(this, back_grown, 900, 64);
        assert_eq!(back_grown as usize % 64, 0);

        (vt.free)(this, regrown);
        (vt.free)(this, wide);
        (vt.back_free)(this, back_grown);
        (vt.back_free)(this, back_aligned);
        (vt.free)(this, std::ptr::null_mut());
    }
}

#[test]
fn a_block_mimalloc_never_made_is_left_alone() {
    let (this, vt) = vtable();
    let mut foreign = [0u8; 64];
    unsafe {
        (vt.free)(this, foreign.as_mut_ptr());
        // the warning is logged once; the second time is silent
        (vt.free)(this, foreign.as_mut_ptr());
    }
    assert_eq!(foreign, [0u8; 64]);
}

#[test]
fn the_dl_allocator_answers_the_questions_the_game_asks() {
    let (this, vt) = vtable();
    unsafe {
        assert_eq!((vt.heap_id)(this), 0x401);
        assert_eq!((vt.allocator_id)(this), 0xffff_ffff);
        let mut out = 0u32;
        let returned = (vt.capability)(this, NonNull::from_mut(&mut out), DlHeapDirection::Back);
        assert_eq!(out, 0x7b);
        assert_eq!(returned.as_ptr(), &raw mut out);
        let _ = DlHeapDirection::Front;
        assert_eq!((vt.total_size)(this), usize::MAX);
        assert_eq!((vt.free_size)(this), usize::MAX);
        assert_eq!((vt.max_size)(this), usize::MAX);
        assert_eq!((vt.num_blocks)(this), 0);
        assert_eq!((vt.block_size)(this, std::ptr::null_mut()), 0);
        assert!(!(vt.self_diagnose)(this));
        assert!((vt.is_valid_block)(this, std::ptr::null_mut()));
        (vt.lock)(this);
        (vt.unlock)(this);
        (vt.free_all)(this);
        assert!((vt.block_of)(this, std::ptr::null_mut()).is_null());
        let mut instance = ManuallyDrop::new(DlAllocator { vtable: NonNull::from_ref(vt) });
        (vt.dtor)(NonNull::from_mut(&mut instance));
    }
    assert_eq!(main_allocator(), (&raw const MIMALLOC_DLALLOC).cast::<()>());
}

#[inline(never)]
extern "C" fn detour_target(x: i32) -> i32 {
    let mut total = std::hint::black_box(x);
    for step in 0..3 {
        total += std::hint::black_box(step) - step;
    }
    total + 1
}

extern "C" fn detour_replacement(x: i32) -> i32 {
    x + 100
}

#[test]
fn a_detour_replaces_a_function_and_is_kept_for_the_whole_process() {
    let call = std::hint::black_box(detour_target as extern "C" fn(i32) -> i32);
    assert_eq!(call(1), 2);
    // made but not enabled: the target is unchanged
    let pending = unsafe { new_detour(detour_target as *const (), detour_replacement as *const ()) }.unwrap();
    assert_eq!(call(1), 2);
    drop(pending);
    unsafe { detour(detour_target as *const (), detour_replacement as *const ()) }.unwrap();
    assert_eq!(call(1), 101);
    assert!(!DETOURS.lock().unwrap().is_empty());
    // nothing to detour at address zero
    assert!(unsafe { new_detour(std::ptr::null(), detour_replacement as *const ()) }.is_err());
    assert!(unsafe { detour(std::ptr::null(), detour_replacement as *const ()) }.is_err());
}
