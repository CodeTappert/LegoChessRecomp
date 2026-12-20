"""Known supported game builds and official 2.06B update files.

Only hashes and names live here.  The game data itself is always read from the
user's own ISO/patch at setup time and is never part of this repository.
"""

from __future__ import annotations

import hashlib
from dataclasses import dataclass
from typing import Mapping

GAME_CORE_FILES = ("main.z", "pirates.res", "western.res", "tutorial.res")
# The InstallShield setup library is itself a compressed archive.  It carries
# the UI string table that the game loads as text.txt; alternate installers
# sometimes omit that loose file, so setup must source it from the ISO itself.
SETUP_LIB_NAME = "_SETUP.LIB"
SETUP_TEXT_ENTRY = "Text.txt"
RUNTIME_TEXT_NAME = "text.txt"
# The native OpenGL renderer lives in the host.  No retail renderer plugin is
# installed into the runtime directory: DirectX and Glide are unsupported
# wrappers, and the software plugin is only a development/reference backend.
UNUSED_RENDERER_PLUGIN_NAMES = frozenset({
    "klib_directx_plugin.dll",
    "klib_glide_plugin.dll",
    "klib_software_plugin.dll",
})
BASE_EXE_NAME = "Lego Chess.exe"
BASE_PLUGIN_NAMES = (
    "KLIB_DirectX_PlugIn.dll",
    "KLIB_Glide_PlugIn.dll",
    "KLIB_Software_PlugIn.dll",
)

UPDATE_EXE_NAME = "Lego Chess.exe"
UPDATE_PLUGIN_NAMES = (
    "KLIB_DirectX_Plugin.dll",
    "KLIB_Glide_Plugin.dll",
    "KLIB_Software_Plugin.dll",
)
# The engine loads the native OpenGL renderer from the host's virtual OpenGL
# module, so no retail renderer DLL is installed into the runtime directory.
# The original DirectX/Glide/Software plugin DLLs remain under
# work/<lang>/original for analysis only.
RUNTIME_UPDATE_PLUGIN_NAMES = ()
RUNTIME_BASE_PLUGIN_NAMES = ()
UPDATE_RUNTIME_FILES = (
    "puzzles2.cdf",
    "reg1.bmp",
    "reg2.bmp",
    "reg3.bmp",
    "reg4.bmp",
    "scrap1.bmp",
    "scrap2.bmp",
    "scrap3.bmp",
    "scrap4.bmp",
)
UPDATE_GAME_FILES = (
    UPDATE_EXE_NAME,
    *UPDATE_PLUGIN_NAMES,
    *UPDATE_RUNTIME_FILES,
)


@dataclass(frozen=True)
class GameBuild:
    """A shipped 1.0 ISO release."""

    code: str
    language: str
    title: str
    label: str
    core_hashes: Mapping[str, str]
    base_exe_sha256: str
    base_plugin_hashes: Mapping[str, str]


@dataclass(frozen=True)
class UpdateBuild:
    """A shipped official update build."""

    code: str
    label: str
    file_hashes: Mapping[str, str]


# The English UK/international ISO supplied for the first port.
ENGLISH_1_0 = GameBuild(
    code="en",
    language="English",
    title="LEGO Chess",
    label="English (UK/International) 1.0",
    core_hashes={
        "main.z": "abec290e9d98a8a1f3170e24bf5c6d37103718a413db2bf026b756590e64cedd",
        "pirates.res": "84cd5ad88ce0feac9ab0e235c59329a1cb4b9a205ba175d2913b49a02ca70c30",
        "western.res": "7d98d520b042a9f9746b9d399e4417a46d2428ff48f847d73786175a1f3b9255",
        "tutorial.res": "988e0f2729b49b2c16b9625f753764158b0a943408781cb352cec4ae80d4bec1",
    },
    base_exe_sha256="ecc024efad7bf7e8c6241fa7418945361b5c8e1a69b81a2c16f630a4d5407e32",
    base_plugin_hashes={
        "KLIB_DirectX_PlugIn.dll": "47da89fa8aab307b5b0a170cd5e4124a7c069dae6f50262b14354e813167ee0c",
        "KLIB_Glide_PlugIn.dll": "f31580bcd53f7fe889dc9e62d10583dcf05f8c4fdc97ef1e6a28df067d8e7711",
        "KLIB_Software_PlugIn.dll": "5709d849bebd76b9f47025bc62c137fdc6ecd5253f8313c804ae60a641ae0ae4",
    },
)

# German and Italian retail ISOs supplied for the multilingual target.  Their
# pirates.res/western.res are identical to the English release; main.z and
# tutorial.res carry the localization.  Both use a later 1.0 executable build
# than the English UK/international disc.
GERMAN_1_0 = GameBuild(
    code="de",
    language="German",
    title="LEGO Schach",
    label="German (LEGO Schach) 1.0",
    core_hashes={
        "main.z": "02357e75ac09509b005197e449735aa132010a00c04fd9f8c202e92d4a93c90f",
        "pirates.res": "84cd5ad88ce0feac9ab0e235c59329a1cb4b9a205ba175d2913b49a02ca70c30",
        "western.res": "7d98d520b042a9f9746b9d399e4417a46d2428ff48f847d73786175a1f3b9255",
        "tutorial.res": "c5f5c46d538416e4090041de6399616bd36d155e69f1186061b0a30f3e2b1733",
    },
    base_exe_sha256="6201cf6ffba68545b6f4e1ba87777d56b1b70d3610df6224fe0dfd26503d1d81",
    base_plugin_hashes={
        "KLIB_DirectX_PlugIn.dll": "47da89fa8aab307b5b0a170cd5e4124a7c069dae6f50262b14354e813167ee0c",
        "KLIB_Glide_PlugIn.dll": "34ad9494eee5e5093072be4e86e139bdc1c21e833bfd9f928f495b53333b05af",
        "KLIB_Software_PlugIn.dll": "5709d849bebd76b9f47025bc62c137fdc6ecd5253f8313c804ae60a641ae0ae4",
    },
)

ITALIAN_1_0 = GameBuild(
    code="it",
    language="Italian",
    title="LEGO Scacchi",
    label="Italian (LEGO Scacchi) 1.0",
    core_hashes={
        "main.z": "c9fa6b2df7e0c2e7c500c3eea6aba4fdea9993f8001364a1488cf06ee5ebd01f",
        "pirates.res": "84cd5ad88ce0feac9ab0e235c59329a1cb4b9a205ba175d2913b49a02ca70c30",
        "western.res": "7d98d520b042a9f9746b9d399e4417a46d2428ff48f847d73786175a1f3b9255",
        "tutorial.res": "3951986fde9cefdc0a152b122b17f4d1c51e99d3442fa94737fe707f6cc72cb8",
    },
    base_exe_sha256="9db6f280d024fc944e13d106eeb2cc7b894ebfb266eb6a9e8a31fdd86e1585dd",
    base_plugin_hashes={
        "KLIB_DirectX_PlugIn.dll": "47da89fa8aab307b5b0a170cd5e4124a7c069dae6f50262b14354e813167ee0c",
        "KLIB_Glide_PlugIn.dll": "34ad9494eee5e5093072be4e86e139bdc1c21e833bfd9f928f495b53333b05af",
        "KLIB_Software_PlugIn.dll": "5709d849bebd76b9f47025bc62c137fdc6ecd5253f8313c804ae60a641ae0ae4",
    },
)

KNOWN_GAME_BUILDS = (ENGLISH_1_0, GERMAN_1_0, ITALIAN_1_0)

# Official 2.06B international update (Upgrade206b_int.exe).  The update helper
# also ships logo.bmp/PatchReadme.txt/run_me.exe, which are not game runtime
# files and are intentionally not listed here.
UPDATE_2_06B = UpdateBuild(
    code="2.06b",
    label="Official 2.06B international update",
    file_hashes={
        "Lego Chess.exe": "b7b3225258f56fd2f1488e2e9452c94c48d838601a8ccf4e37c94c5baeebaf14",
        "KLIB_DirectX_Plugin.dll": "024ed107a2fb4dd94e4dd7ed0167b0ea21a36bf293927c6a72aabd28758eaedd",
        "KLIB_Glide_Plugin.dll": "c3b9f8856a7a3eb4527fff2a17b8bc3c068a03dfe640c7845f21f8cfa76a8cad",
        "KLIB_Software_Plugin.dll": "47fb9672ffdd5c4cbec2b6fb64028eae5aa68fcd746749f9c0648211eb84c7a2",
        "puzzles2.cdf": "8d2e35729235d82d39067c781da3abac56b1ac61c97987c915963929ea63eb9d",
        "reg1.bmp": "26277146f37ad92a683056cf929429a7e2f24b02dbf691ad4749e2032fdedaf6",
        "reg2.bmp": "f6370916d6c1165c2dcb3cfc6850ab6b988acbd23272e2b1a204311d9d014683",
        "reg3.bmp": "2b5b1c5854ffd9756b99608a91983ed3260e1d64663ebbc02fe3a5bc51f3dc43",
        "reg4.bmp": "6482e4a4a5eb9efcec959bef5fad1778837d8d4ffba6ba0dbcab3638bc7ff480",
        "scrap1.bmp": "641c58728763f5614d12026d2ecb56088daf039137634cccedb382915ef34f0f",
        "scrap2.bmp": "92d3bb1135e211b70c7f7d6059acc427af70d117dd429c988d1b88c1e2e02f87",
        "scrap3.bmp": "8ba214adae8c79e9dd58c2498dbcb0b0a307720112efd4b33f4797d22ebb6c31",
        "scrap4.bmp": "c72c0a304048e8b817df836484ba65f5e647d92a632fa3159478e5b5938f7db1",
    },
)

KNOWN_UPDATE_BUILDS = (UPDATE_2_06B,)


def _norm_hashes(hashes: Mapping[str, str]) -> dict[str, str]:
    return {name.replace("\\", "/").casefold(): value for name, value in hashes.items()}


def identify_game_build(core_hashes: Mapping[str, str]) -> GameBuild | None:
    """Return the game build matching all four core-data hashes, if known."""
    actual = _norm_hashes(core_hashes)
    for build in KNOWN_GAME_BUILDS:
        if actual == _norm_hashes(build.core_hashes):
            return build
    return None


def identify_update(files: Mapping[str, bytes] | Mapping[str, str]) -> UpdateBuild | None:
    """Return the official update matching every known game-file hash.

    ``files`` may map names to either bytes or already-computed SHA-256 hex
    strings.  Unknown extra files are ignored.
    """
    values: dict[str, str] = {}
    for name, value in files.items():
        key = name.replace("\\", "/").casefold()
        if isinstance(value, bytes):
            values[key] = hashlib.sha256(value).hexdigest()
        else:
            values[key] = value
    for build in KNOWN_UPDATE_BUILDS:
        expected = _norm_hashes(build.file_hashes)
        if all(values.get(name) == digest for name, digest in expected.items()):
            return build
    return None
