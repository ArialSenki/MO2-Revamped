"""Linux NXM route tests. All XDG data and process launches are isolated."""
from pathlib import Path
import hashlib
import json
import shutil
import subprocess
import tempfile
import os
from unittest.mock import patch

header = (Path(__file__).resolve().parents[2] / "wine/linuxnxm.h").read_text()
source = header.split('R"MO2NXM(')[1].split(')MO2NXM"')[0]
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    ns = {"__name__": "test_nxm"}
    (root/"files/bin").mkdir(parents=True)
    (root/"proton").touch()
    exe = root/"MO2 prueba"/"ModOrganizer.exe"
    exe.parent.mkdir()
    exe.touch()
    with patch.dict(os.environ, XDG_DATA_HOME=temp, STEAM_COMPAT_CLIENT_INSTALL_PATH=temp,
                    PATH=str(root/"files/bin")), patch("subprocess.check_output", return_value="other.desktop"), \
            patch("subprocess.run") as change, patch("os.execve") as launch:
        exec(source, ns)
        games = [("newvegas", "22380", "57174", "1000080073"),
                 ("skyrimspecialedition", "489830", "12604", "851754")]
        instances = root/"Instances"
        for domain, appid, mod, file in games:
            data = root/"compatdata"/appid
            (data/"pfx").mkdir(parents=True)
            (data/"pfx/system.reg").touch()
            (data/"version").write_text("11")
            os.environ["STEAM_COMPAT_DATA_PATH"] = str(data)
            for name in ("Prueba ñ "+appid, "otra"):
                (instances/name).mkdir(parents=True, exist_ok=True)
                (instances/name/"ModOrganizer.ini").touch()
                ns["register"](source, False, domain, str(exe), name, "Z:" + str(instances), appid, temp)
        change.assert_not_called()
        for domain, appid, mod, file in games:
            url = f"nxm://{domain}/mods/{mod}/files/{file}?key=FAKE&expires=123&user_id=12"
            ns["dispatch"](url)
            _, args, env = launch.call_args.args
            assert args[-2:] == ["-i", "Prueba ñ "+appid] and url not in args
            assert env["STEAM_COMPAT_DATA_PATH"] == str(root/"compatdata"/appid)
            assert env["MO2R_NXM_URL"] == url and env["MO2R_NXM_ROOT"] == "Z:" + str(instances)
            assert "FAKE" not in ns["ROUTES"].read_text()
            print("PASS", domain)
        for link in ("https://newvegas/mods/1/files/2", "nxm://newvegas/../../x",
                     "nxm://newvegas/mods/1/files/2?x=\" --run", "nxm://skyrim/mods/1/files/2",
                     "nxm://fallout3/mods/1/files/2", "nxm://newvegas/mods/1/files/2147483648",
                     "nxm://newvegas/collections/example/revisions/3?key=%zz",
                     "nxm://newvegas/mods/1/files/1?x="+"z"*8192):
            try:
                ns["dispatch"](link)
            except ValueError:
                continue
            raise AssertionError("Unexpected launch")
        assert launch.call_count == 2
        print("PASS invalid or unregistered links, duplicate instances and prior XDG choice")

        saved = ns["ROUTES"].stat().st_mtime_ns
        ns["register"](source, False, domain, str(exe), "otra", "Z:" + str(instances), appid, temp)
        assert ns["ROUTES"].stat().st_mtime_ns == saved
        (instances/("Prueba ñ "+appid)/"ModOrganizer.ini").unlink()
        ns["register"](source, False, domain, str(exe), "otra", "Z:" + str(instances), appid, temp)
        assert ns["routes"]()[domain]["instance"] == "otra"
        change.assert_not_called()
        print("PASS stable registration and replacement of removed instances")

        # A Steam game runs MO2 in its own prefix, but the launcher lives
        # alongside the private MO2 prefix. RC.6 initially has no launcher.
        for (domain, appid, mod, file), name in zip(games, ("linux", "linux-rc6")):
            base = root/"mo2-revamped"/name
            program = base/"pfx/drive_c/MO2 Revamped/ModOrganizer.exe"
            program.parent.mkdir(parents=True)
            program.touch()
            (base/".mo2-linux-rc6").write_text("ready")
            os.environ["STEAM_COMPAT_DATA_PATH"] = str(root/"compatdata"/appid)
            with patch("subprocess.check_output", return_value=ns["DESKTOP"]):
                ns["register"](source, True, domain, str(program), "otra",
                               "Z:" + str(instances), appid, temp)
            url = f"nxm://{domain}/collections/example/revisions/3?key=FAKE"
            if name == "linux-rc6":
                ns["dispatch"](url)
                _, args, env = launch.call_args.args
                assert args[-3:] == [str(program), "-i", "otra"]
                assert env["STEAM_COMPAT_DATA_PATH"] == str(root/"compatdata"/appid)
            launcher = base/"launcher.py"
            launcher.touch()
            (base/"steam.py").touch()
            (root/"proton").unlink()
            with patch.dict(os.environ, WINEPREFIX="/unrelated", PROTON_LOG="1",
                            MO2R_NXM_ROOT="Z:/wrong", MO2R_INSTANCE="wrong"):
                ns["dispatch"](url)
            _, args, env = launch.call_args.args
            assert args == ["/usr/bin/python3", "-I", str(launcher), "--nxm"]
            assert env["MO2R_NXM_URL"] == url and "FAKE" not in ns["ROUTES"].read_text()
            assert not {"WINEPREFIX", "PROTON_LOG", "MO2R_NXM_ROOT", "MO2R_INSTANCE"} & env.keys()
            assert ns["installed"](ns["routes"]()[domain])
            (root/"proton").touch()
            launcher.unlink()
            launch.reset_mock()
            try:
                ns["dispatch"](url)
            except ValueError:
                pass
            else:
                raise AssertionError("A partial installation bypassed its launcher")
            launch.assert_not_called()
            print("PASS", name, "managed collection, moved Proton and interrupted upgrade")

    # Exercise the actual on-disk open.py -> launcher.py handoff, with a
    # Python probe in place of Proton. The launcher rejects root by design.
    if os.geteuid() != 0:
        apps = root/"Steam/steamapps"
        probe = apps/"common/Proton test"
        (probe/"files/bin").mkdir(parents=True)
        (probe/"version").touch()
        (probe/"files/bin/wine").touch()
        (apps/"libraryfolders.vdf").write_text('"libraryfolders" {}')
        (apps/"appmanifest_1493710.acf").write_text(
            '"appid" "1493710"\n"installdir" "Proton test"\n"StateFlags" "4"')
        (probe/"proton").write_text("""
import os, sys
from pathlib import Path
assert sys.argv[1] == "run" and sys.argv[3:] == ["-i", "otra"]
assert os.environ["STEAM_COMPAT_DATA_PATH"].endswith("/compatdata/489830")
assert os.environ["MO2R_NXM_URL"].endswith("/revisions/3?key=FAKE%2B+")
assert os.environ["MO2R_NXM_ROOT"].endswith("/Instances")
Path(os.environ["HOME"], "received").touch()
""")
        base = root/"mo2-revamped/linux-rc6"
        for script in ("launcher.py", "steam.py"):
            shutil.copyfile(Path(__file__).resolve().parents[2]/"installer/linux"/script, base/script)
        (base/"pfx/system.reg").touch()
        (base/"version").write_text("11")
        state = {"active": {"ModOrganizer.exe": hashlib.sha256(b"").hexdigest()}}
        command = ["/usr/bin/python3", "-I", str(ns["BASE"]/"open.py"),
                   "nxm://skyrimspecialedition/collections/example/revisions/3?key=FAKE%2B+"]
        for pending in (False, True):
            if pending:
                state["pending"] = state["active"]
            (base/"versions.json").write_text(json.dumps(state))
            result = subprocess.run(command, env=dict(HOME=temp, XDG_DATA_HOME=temp, PATH=""),
                                    timeout=10, capture_output=True)
            assert b"FAKE" not in result.stdout + result.stderr
            assert result.returncode == int(pending), result.stderr
            assert (root/"received").exists() == (not pending)
            (root/"received").unlink(missing_ok=True)
        print("PASS on-disk handler and launcher, exact signed URL and maintenance guard")
