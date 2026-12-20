import json
import tempfile
import unittest
from pathlib import Path

from legochess_setup.builds import (
    ENGLISH_1_0,
    GERMAN_1_0,
    ITALIAN_1_0,
    UPDATE_2_06B,
    identify_game_build,
    identify_update,
)
from legochess_setup.cli import SetupError, _safe_join, _write_extraction_manifest


class SafeJoinTests(unittest.TestCase):
    def test_accepts_relative_subpaths(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            self.assertEqual(_safe_join(base, "intro/intro.avi"), base / "intro" / "intro.avi")

    def test_rejects_traversal_and_absolute_paths(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            for bad in ("../escape", "/absolute", "C:/absolute", "a/../../b"):
                with self.subTest(bad=bad):
                    with self.assertRaises(SetupError):
                        _safe_join(base, bad)


class ManifestTests(unittest.TestCase):
    def test_manifest_is_written_to_work_and_game_dirs(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            game = root / "game"
            work = root / "work"
            game.mkdir()
            work.mkdir()
            manifest = {"game_build": {"code": "de", "language": "German"}}
            work_path, game_path = _write_extraction_manifest(game, work, manifest)
            self.assertEqual(json.loads(work_path.read_text(encoding="utf-8")), manifest)
            self.assertEqual(json.loads(game_path.read_text(encoding="utf-8")), manifest)
            self.assertEqual(work_path.parent, work)
            self.assertEqual(game_path.parent, game)


class BuildIdentificationTests(unittest.TestCase):
    def test_english_build_is_recognized(self):
        self.assertIs(identify_game_build(ENGLISH_1_0.core_hashes), ENGLISH_1_0)

    def test_localized_builds_are_recognized(self):
        for build in (GERMAN_1_0, ITALIAN_1_0):
            with self.subTest(build=build.code):
                self.assertIs(identify_game_build(build.core_hashes), build)
                self.assertEqual(build.title, {"de": "LEGO Schach", "it": "LEGO Scacchi"}[build.code])

    def test_update_is_recognized(self):
        self.assertIs(identify_update(UPDATE_2_06B.file_hashes), UPDATE_2_06B)

    def test_unknown_game_build(self):
        self.assertIsNone(identify_game_build({"main.z": "not-a-real-hash"}))


if __name__ == "__main__":
    unittest.main()
