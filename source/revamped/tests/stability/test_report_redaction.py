"""Bug report redaction, including signed downloads and account data (not shipped).

    py -3.12 -I source/revamped/tests/stability/test_report_redaction.py

MO2_RUNTIME points to an MO2 Revamped folder (default D:\\mo2build\\complete-dev)
whose plugin_python has mobase.
"""

from __future__ import annotations

import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[3]
RUNTIME = Path(os.environ.get("MO2_RUNTIME", r"D:\mo2build\complete-dev"))
for folder in (RUNTIME, RUNTIME / "dlls", RUNTIME / "plugins/plugin_python/dlls"):
    if folder.is_dir():
        os.add_dll_directory(str(folder))
sys.path.insert(0, str(RUNTIME / "plugins/plugin_python/libs"))
sys.path.insert(0, str(REPO / "source/revamped/plugins"))

import mo2_revamped_info  # noqa: E402


class CoopPassword(unittest.TestCase):
    def setUp(self) -> None:
        self.redact = mo2_revamped_info._Redactor()

    def check(self, text: str) -> str:
        out = self.redact(text)
        self.assertNotIn("two", out)
        self.assertNotIn("words", out)
        self.assertIn("<removed>", out)
        return out

    def test_at_the_start_of_a_line(self) -> None:
        self.check("cooppassword = two words\n")

    def test_in_the_middle_of_a_log_line(self) -> None:
        self.check("[W] note: cooppassword = two words\n")

    def test_in_json(self) -> None:
        out = self.check('{"cooppassword": "two words", "x": 1}')
        self.assertIn('"x": 1', out)

    def test_after_a_byte_order_mark(self) -> None:
        self.check("\ufeffcooppassword = two words\n")

    def test_other_lines_stay(self) -> None:
        self.assertEqual(self.redact("save_file_extension = co2\n"), "save_file_extension = co2\n")


class NexusSignIn(unittest.TestCase):
    """The tokens and the code of "Sign in with Nexus Mods" (OAuth)."""

    def setUp(self) -> None:
        self.redact = mo2_revamped_info._Redactor()

    def test_tokens_in_json(self) -> None:
        out = self.redact('{"access_token":"AT-SECRET-1","refresh_token":"RT-SECRET-2",'
                          '"expires_in":3600}')
        self.assertNotIn("AT-SECRET-1", out)
        self.assertNotIn("RT-SECRET-2", out)
        self.assertIn('"expires_in":3600', out)

    def test_code_in_redirect(self) -> None:
        out = self.redact("GET /?code=CODE-SECRET-3&state=abc HTTP/1.1\n")
        self.assertNotIn("CODE-SECRET-3", out)
        self.assertIn("state=abc", out)

    def test_code_and_verifier_in_form(self) -> None:
        out = self.redact("grant_type=authorization_code&code=CODE-4&code_verifier=VER-5\n")
        self.assertNotIn("CODE-4", out)
        self.assertNotIn("VER-5", out)
        self.assertIn("grant_type=authorization_code", out)

    def test_bearer_header(self) -> None:
        jwt = "eyJhbGciOiJSUzI1NiJ9.eyJzdWIiOiIxMjM0In0.c2lnbmF0dXJlLXZhbHVl"
        out = self.redact("Authorization: Bearer " + jwt + "\n")
        self.assertNotIn(jwt, out)
        out = self.redact("sent with bearer " + jwt)
        self.assertNotIn("c2lnbmF0dXJl", out)

    def test_ordinary_codes_stay(self) -> None:
        text = "exit code 0, error code: 5\n"
        self.assertEqual(self.redact(text), text)


class SignedDownloads(unittest.TestCase):
    """Only synthetic messages. Never read a user's log or contact a service."""

    def setUp(self) -> None:
        self.redact = mo2_revamped_info._Redactor()

    def test_links_removed_in_full(self) -> None:
        for link in (
            "https://cdn.example.invalid/fixture-path/archive.zip?md5=fixture-md5&expires=1234",
            "nxm://example/mods/10/files/20?key=fixture-key&user_id=1234",
            r"https:\/\/cdn.example.invalid\/fixture-path\/archive.zip",
            "https%3A%2F%2Fcdn.example.invalid%2Ffixture-path",
        ):
            with self.subTest(link=link):
                self.assertEqual(self.redact("GET " + link + " 200"), "GET <removed> 200")

    def test_individual_signature_fields(self) -> None:
        for field in ("sig", "Signature", "X-Amz-Signature", "X-Amz-Credential",
                      "X-Amz-Security-Token", "Key-Pair-Id", "Policy", "md5",
                      "expires", "download_key"):
            with self.subTest(field=field):
                self.assertEqual(self.redact(f"{field}=fixture-value&count=7"),
                                 "<removed>&count=7")

    def test_headers_are_filtered_without_changing_other_lines(self) -> None:
        for header in ("Authorization", "Cookie", "Set-Cookie", "apikey"):
            with self.subTest(header=header):
                message = f"{header}: fixture-value\nContent-Length: 42\n"
                self.assertEqual(self.redact(message),
                                 f"{header}: <removed>\nContent-Length: 42\n")

    def test_report_filters_summary_log_and_read_errors(self) -> None:
        cls = mo2_revamped_info.Mo2RevampedInfo
        tool = mock.Mock(LogLines={}, DefaultLogLines=10)
        tool._report_summary.return_value = "Status X-Amz-Signature=fixture-summary"
        with tempfile.TemporaryDirectory() as directory:
            sample = Path(directory) / "sample.txt"
            sample.write_text("GET https://cdn.example.invalid/fixture-path 200\n",
                              encoding="utf-8")
            tool._diagnostic_log_files.return_value = [
                ("logs/mo_interface.log", sample),
                ("logs/memory_diagnostics.log", Path(directory) / "unavailable.txt"),
            ]
            tool._log_tail.side_effect = [
                cls._log_tail(sample, 10),
                OSError("Policy=fixture-error"),
            ]
            files = dict(cls._build_report(tool))
        self.assertEqual(files["report.txt"], "Status <removed>")
        self.assertEqual(files["logs/mo_interface.log"], "GET <removed> 200\n")
        self.assertIn("Could not read logs/memory_diagnostics.log: <removed>",
                      files["included-files.txt"])
        self.assertNotIn("fixture-", "".join(files.values()))


class TesterReport(unittest.TestCase):
    """What Tester mode's report added: any account's folder (another Windows
    account, Wine's prefix, Linux's home and drives) and user name keys."""

    def setUp(self) -> None:
        self.redact = mo2_revamped_info._Redactor()

    def test_another_windows_account(self) -> None:
        out = self.redact(r"loading C:\Users\SomeoneElse\Documents\My Games\x.ini")
        self.assertNotIn("SomeoneElse", out)
        self.assertIn(r"C:\Users\<user>\Documents", out)

    def test_public_and_default_stay(self) -> None:
        for text in (r"C:\Users\Public\Desktop", r"C:\Users\Default\AppData",
                     "C:/Users/All Users/x"):
            self.assertEqual(self.redact(text), text)

    def test_wine_prefix(self) -> None:
        out = self.redact("/home/tux/.wine/drive_c/users/tux/AppData/Local/x")
        self.assertNotIn("tux", out)
        self.assertIn("drive_c/users/<user>/AppData", out)
        self.assertTrue(out.startswith("/home/<user>/"))

    def test_linux_paths_through_wine(self) -> None:
        for text in (r"game at Z:\home\penguin\Games\skyrim", "path=/home/penguin/x",
                     "'/run/media/penguin/Games/SteamLibrary'", "(/media/penguin/disk)"):
            out = self.redact(text)
            self.assertNotIn("penguin", out, text)
            self.assertIn("<user>", out, text)

    def test_home_inside_a_mod_path_stays(self) -> None:
        text = r"meshes\home\door.nif"
        self.assertEqual(self.redact(text), text)

    def test_user_name_keys(self) -> None:
        for text in ("steam_username=player123", "username: player123",
                     '{"nexus_username": "player123"}', "login=player123"):
            self.assertNotIn("player123", self.redact(text), text)

    def test_exit_codes_and_feature_ids_stay(self) -> None:
        text = ('{"feature":"launch.game","detail":"SkyrimSE.exe: crashed, exit code '
                '0xC0000005","ms":81234}')
        self.assertEqual(self.redact(text), text)


class ProgramArguments(unittest.TestCase):
    """A secret given to a program as "-password value" (a space, not "=") in
    ModOrganizer.ini's customExecutables, as QSettings writes them."""

    def setUp(self) -> None:
        self.redact = mo2_revamped_info._Redactor()

    def test_flags_with_a_value(self) -> None:
        ini = ('[customExecutables]\n'
               '1\\arguments="-password hunter2 --token \\"a b\\" -windowed"\n'
               '2\\arguments=--api-key k3y-v4lue -pwd s3cr3t\n'
               '3\\arguments=--secret "x y"\n')
        out = self.redact(ini)
        for secret in ("hunter2", "a b", "k3y-v4lue", "s3cr3t", "x y"):
            self.assertNotIn(secret, out, secret)
        self.assertIn("-password <removed>", out)
        self.assertIn("-windowed", out)
        self.assertIn("2\\arguments=--api-key <removed> -pwd <removed>", out)

    def test_other_arguments_stay(self) -> None:
        for text in ("1\\arguments=-windowed -skipintro --keyboard us",
                     "1\\arguments=--passive mode -keyfile x.txt",
                     "1\\arguments=-password"):
            self.assertEqual(self.redact(text), text)


if __name__ == "__main__":
    unittest.main(verbosity=2)
