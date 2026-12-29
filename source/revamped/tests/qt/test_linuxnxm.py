"""Linux NXM route tests. All XDG data and process launches are isolated."""
from pathlib import Path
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
            data = root/appid
            (data/"pfx").mkdir(parents=True)
            (data/"pfx/system.reg").touch()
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
            assert env["STEAM_COMPAT_DATA_PATH"] == str(root/appid)
            assert env["MO2R_NXM_URL"] == url and env["MO2R_NXM_ROOT"] == "Z:" + str(instances)
            assert "FAKE" not in ns["ROUTES"].read_text()
            print("PASS", domain)
        for link in ("https://newvegas/mods/1/files/2", "nxm://newvegas/../../x",
                     "nxm://newvegas/mods/1/files/2?x=\" --run", "nxm://skyrim/mods/1/files/2",
                     "nxm://fallout3/mods/1/files/2", "nxm://newvegas/mods/1/files/2147483648",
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
