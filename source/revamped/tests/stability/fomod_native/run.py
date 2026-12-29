"""Run the two prepared FOMOD suites without showing a window on the input desktop."""
import argparse
import ctypes as c
from ctypes import wintypes as w
import os
from pathlib import Path
import re
import subprocess
import sys
import time


if sys.platform != "win32":
    raise SystemExit("This probe requires native Windows")

DESKTOP = "MO2_Pruebas"
user = c.WinDLL("user32", use_last_error=True)
kernel = c.WinDLL("kernel32", use_last_error=True)


class StartupInfo(c.Structure):
    _fields_ = [
        ("cb", w.DWORD), ("reserved", w.LPWSTR), ("desktop", w.LPWSTR),
        ("title", w.LPWSTR), ("geometry", w.DWORD * 7), ("flags", w.DWORD),
        ("show", w.WORD), ("reservedSize", w.WORD), ("reserved2", c.c_void_p),
        ("handles", w.HANDLE * 3),
    ]


class ProcessInfo(c.Structure):
    _fields_ = [
        ("process", w.HANDLE), ("thread", w.HANDLE),
        ("pid", w.DWORD), ("tid", w.DWORD),
    ]


def api(lib, name, result, *args):
    function = getattr(lib, name)
    function.restype = result
    function.argtypes = args
    return function


open_input = api(user, "OpenInputDesktop", w.HANDLE, w.DWORD, w.BOOL, w.DWORD)
create_desktop = api(user, "CreateDesktopW", w.HANDLE, w.LPCWSTR, w.LPCWSTR,
                     c.c_void_p, w.DWORD, w.DWORD, c.c_void_p)
close_desktop = api(user, "CloseDesktop", w.BOOL, w.HANDLE)
get_info = api(user, "GetUserObjectInformationW", w.BOOL, w.HANDLE, c.c_int,
               c.c_void_p, w.DWORD, c.c_void_p)
create_process = api(kernel, "CreateProcessW", w.BOOL, w.LPCWSTR, w.LPWSTR,
                     c.c_void_p, c.c_void_p, w.BOOL, w.DWORD, c.c_void_p,
                     w.LPCWSTR, c.POINTER(StartupInfo), c.POINTER(ProcessInfo))
wait = api(kernel, "WaitForSingleObject", w.DWORD, w.HANDLE, w.DWORD)
exit_code = api(kernel, "GetExitCodeProcess", w.BOOL, w.HANDLE, c.POINTER(w.DWORD))
terminate = api(kernel, "TerminateProcess", w.BOOL, w.HANDLE, w.UINT)
close_handle = api(kernel, "CloseHandle", w.BOOL, w.HANDLE)


def checked(value):
    if not value:
        raise c.WinError(c.get_last_error())
    return value


def name(desktop):
    buffer = c.create_unicode_buffer(256)
    checked(get_info(desktop, 2, buffer, c.sizeof(buffer), None))  # UOI_NAME
    return buffer.value


def visible():
    handle = checked(open_input(0, False, 1))  # DESKTOP_READOBJECTS
    try:
        return name(handle)
    finally:
        close_desktop(handle)


def run_probe(build, runtime, run, suite, original):
    if visible() != original:
        raise RuntimeError("The visible desktop changed")
    exe = build / "probe.exe"
    command = c.create_unicode_buffer(subprocess.list2cmdline([str(exe), run, suite]))
    system = Path(os.environ["SystemRoot"])
    env = {
        "MO2_FOMOD_RUNTIME": runtime, "SYSTEMROOT": system, "WINDIR": system,
        "PATH": f"{runtime};{runtime / 'dlls'};{system / 'System32'};{system}",
        "QT_PLUGIN_PATH": f"{runtime};{runtime / 'dlls'}",
        "QT_QPA_PLATFORM_PLUGIN_PATH": runtime / "platforms",
        "QT_QPA_PLATFORM": "windows", "QT_OPENGL": "software",
        "QT_SCALE_FACTOR": "1.25", "QT_DISABLE_SHADER_DISK_CACHE": "1",
    }
    for key in ("HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "TMP", "TEMP"):
        folder = build / run / "env" / suite / key
        folder.mkdir(parents=True)
        env[key] = folder
    block = c.create_unicode_buffer("\0".join(f"{k}={v}" for k, v in sorted(env.items())) + "\0")
    startup = StartupInfo()
    startup.cb = c.sizeof(startup)
    startup.desktop = DESKTOP
    startup.flags = 1  # STARTF_USESHOWWINDOW with SW_HIDE
    info = ProcessInfo()
    flags = subprocess.CREATE_NO_WINDOW | 0x400  # CREATE_UNICODE_ENVIRONMENT
    checked(create_process(str(exe), command, None, None, False, flags, block, str(build),
                           c.byref(startup), c.byref(info)))
    running = True
    try:
        deadline = time.monotonic() + 90
        while True:
            result = wait(info.process, 200)
            if result == 0:
                running = False
                break
            if result != 258:  # WAIT_TIMEOUT
                raise c.WinError(c.get_last_error())
            if visible() != original:
                raise RuntimeError("The visible desktop changed during the probe")
            if time.monotonic() >= deadline:
                raise TimeoutError(suite)
        code = w.DWORD()
        checked(exit_code(info.process, c.byref(code)))
        if code.value or visible() != original:
            raise RuntimeError(f"{suite} failed or desktop changed (exit {code.value})")
    finally:
        if running:
            terminate(info.process, 1)
            wait(info.process, 5000)
        close_handle(info.thread)
        close_handle(info.process)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--runtime", required=True, type=Path)
    parser.add_argument("--run", default="run1")
    args = parser.parse_args()
    build = args.build.resolve(strict=True)
    runtime = args.runtime.resolve(strict=True)
    if not re.fullmatch("run[0-9]+", args.run) or build.is_relative_to(runtime):
        parser.error("Use a fresh run number and a build outside the runtime")
    for path in (build / "probe.exe", runtime / "uibase.dll", runtime / "platforms/qwindows.dll",
                 runtime / "plugins/installer_fomod.dll", runtime / "revamped-fomod/installer_fomod.dll"):
        if not path.is_file():
            raise FileNotFoundError(path)
    for suite in ("smoke", "navigation"):
        folder = build / args.run
        if not (folder / f"{suite}.initial").is_file() or (folder / "env").exists():
            parser.error("Run Build-FomodProbe.ps1 in a new directory first")
    original = visible()
    if original.casefold() == DESKTOP.casefold():
        raise RuntimeError("The test desktop is already visible")
    # Read/write objects, create windows/menus and enumerate. Never request SWITCHDESKTOP.
    handle = checked(create_desktop(DESKTOP, None, None, 0, 0xC7, None))
    try:
        if name(handle) != DESKTOP:
            raise RuntimeError("Unexpected test desktop")
        for suite, action in (("smoke", "mid"), ("navigation", "check")):
            run_probe(build, runtime, args.run, suite, original)
            verifier = Path(__file__).with_name("prepare.py")
            subprocess.run([sys.executable, "-B", "-I", str(verifier), action, args.run],
                           cwd=build, creationflags=subprocess.CREATE_NO_WINDOW, check=True)
            print(f"{suite} passed on {DESKTOP}")
    finally:
        close_desktop(handle)


if __name__ == "__main__":
    main()
