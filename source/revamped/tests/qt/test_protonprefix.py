"""Run on Linux. No Steam account, Wine prefix or game files are used."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

header = (Path(__file__).resolve().parents[2] / "wine/protonprefix.h").read_text()
bridge = header.split('R"MO2PY(')[1].split(')MO2PY"')[0]
fake = r'''
from pathlib import Path
import os, sys
e = os.environ
t = Path(e["MO2R_TICKET"][2:])
mode = t.name
assert sys.argv[1] == "run" and sys.argv[3:] == ["-i", "Juego ñ"]
assert e["SteamAppId"] == e["SteamGameId"] == "22380"
assert e["STEAM_COMPAT_DATA_PATH"].endswith("/compatdata/22380")
assert "WINEPREFIX" not in e
line = "0024:err:steam:run_process Failed to create process ModOrganizer.exe: 731"
with (t / "calls").open("a") as out:
    out.write("x")
if mode == "started" or ((t / "retry").exists() and mode != "persistent"):
    (t / "started").touch()
if mode == "log":
    (t / "steam-22380.log").write_text(line)
else:
    print(line.replace("731", "5") if mode == "other" else line, file=sys.stderr)
sys.exit(1)
'''
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    prefix = root / "compatdata/22380/pfx"
    prefix.mkdir(parents=True)
    (root / "version").write_text("11")
    (root / "proton").write_text(fake)
    exe = root / "ModOrganizer.exe"
    exe.touch()
    for mode, calls, failed in [("retry-once", 2, False), ("log", 2, False),
                                ("persistent", 2, True), ("other", 1, True),
                                ("started", 1, False), ("mismatch", 0, True)]:
        ticket = root / mode
        ticket.mkdir()
        (prefix.parent / "version").write_text("10" if mode == "mismatch" else "11")
        env = dict(os.environ, PATH=str(root / "files/bin"), WINEPREFIX="/test",
                   STEAM_COMPAT_DATA_PATH=temp, PROTON_LOG_DIR=str(ticket), PROTON_LOG="1")
        result = subprocess.run([sys.executable, "-I", "-c", bridge, str(ticket),
                                 "22380", temp, str(prefix), str(exe), "Juego ñ", "",
                                 "-i", "Juego ñ"], env=env, timeout=12)
        count = ticket / "calls"
        assert (count.stat().st_size if count.exists() else 0) == calls, mode
        assert (ticket / "failed").exists() == failed and bool(result.returncode) == failed, mode
        print("PASS", mode)
