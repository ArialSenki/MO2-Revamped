"""An archive whose folders repeat a name (Mod/Mod/..., mod/mod/...) lost
every file when the checker laid it out."""

from __future__ import annotations

from test_cov_game_checker_gaps import Base


class NestedSameName(Base):
    def test_files_survive_folders_with_one_name(self):
        for paths, expected in (
            (["w/w/x.dll"], ["DLLs/x.dll"]),
            (["w/w/parts/a.dcx"], ["parts/a.dcx"]),
            (["Mod/Mod/parts/a.dcx"], ["parts/a.dcx"]),
            (["mod/mod/parts/a.dcx"], ["parts/a.dcx"]),
            (["/".join(["w"] * 12) + "/x.dll"], ["DLLs/x.dll"]),
        ):
            with self.subTest(paths=paths):
                self.assertEqual(self.normalize(paths), expected)
