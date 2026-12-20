import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from click_assist_patch import SITES, patch_generated_click_assist


FIXTURE_LF = (
    "#include <string.h>\n"
    "\n"
    "void sub_00401000(void) {\n"
    "}\n"
    "L_00410FAF:\n"
    "L_00411050:\n"
    "    PUSH32(esp, 0); /* 0x00411050: push 0 */\n"
    "    RECOMP_CALL(sub_004104F0); /* 0x00411052: call 0x4104f0 */\n"
    "    RECOMP_FLAGS_IN();\n"
)


def site_fixture(site):
    return (
        "#include <string.h>\n"
        "\n"
        "void sub_00401000(void) {\n"
        "}\n"
        f"{site.jump_label}\n"
        f"{site.label}\n"
        "    PUSH32(esp, 0); /* push 0 */\n"
        f"    {site.marker}\n"
        "    RECOMP_FLAGS_IN();\n"
    )


class ClickAssistPatchTests(unittest.TestCase):
    def test_patches_selection_call_and_is_idempotent(self):
        with tempfile.TemporaryDirectory() as temp:
            out = Path(temp)
            source = out / "recomp_0000.c"
            source.write_bytes(FIXTURE_LF.encode("utf-8"))

            changed = patch_generated_click_assist(out)
            self.assertEqual(changed, [source])
            text = source.read_bytes().decode("utf-8")
            self.assertIn("extern int click_assist(void);", text)
            self.assertEqual(text.count("if (click_assist()) goto L_00410FAF;"), 1)
            self.assertIn(
                "L_00411050:\n    if (click_assist()) goto L_00410FAF;\n"
                "    PUSH32(esp, 0);",
                text,
            )

            self.assertEqual(patch_generated_click_assist(out), [])
            self.assertEqual(source.read_bytes().decode("utf-8"), text)

    def test_preserves_crlf_generated_code(self):
        with tempfile.TemporaryDirectory() as temp:
            out = Path(temp)
            source = out / "recomp_0000.c"
            source.write_bytes(FIXTURE_LF.replace("\n", "\r\n").encode("utf-8"))

            self.assertEqual(patch_generated_click_assist(out), [source])
            patched = source.read_bytes()
            self.assertIn(
                b"L_00411050:\r\n    if (click_assist()) goto L_00410FAF;\r\n",
                patched,
            )
            self.assertNotIn(b"L_00411050:\n", patched)

    def test_patches_all_supported_engine_sites(self):
        for site in SITES:
            with self.subTest(site=site.name):
                with tempfile.TemporaryDirectory() as temp:
                    out = Path(temp)
                    source = out / "recomp_0000.c"
                    source.write_bytes(site_fixture(site).encode("utf-8"))

                    self.assertEqual(patch_generated_click_assist(out), [source])
                    text = source.read_bytes().decode("utf-8")
                    self.assertEqual(text.count(site.call), 1)
                    self.assertIn(
                        site.label + "\n" + site.call + "\n" + "    PUSH32(esp, 0);",
                        text,
                    )
                    self.assertEqual(patch_generated_click_assist(out), [])

    def test_leaves_modules_without_the_board_call_alone(self):
        with tempfile.TemporaryDirectory() as temp:
            out = Path(temp)
            source = out / "recomp_0000.c"
            original = b"#include <string.h>\nvoid sub_00401000(void) {\n}\n"
            source.write_bytes(original)

            self.assertEqual(patch_generated_click_assist(out), [])
            self.assertEqual(source.read_bytes(), original)


if __name__ == "__main__":
    unittest.main()
