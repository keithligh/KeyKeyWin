#!/usr/bin/env python3
"""
BuildDatabase.py
Reproducible 2026 open-source lexicon builder for KeyKeyWin (Clean-room Windows 11 TSF IME, MIT License).

Default mode fetches and SHA-256 verifies 27 strictly permissive (MIT, CC0-1.0,
Apache-2.0, CC-BY-4.0, Unicode-3.0; zero BSD-3-Clause) plain-text/archive corpus artifacts:
  - MIT OpenVanilla classic `.cin` tables (`cj.cin`, `cj-ext.cin`, `simplex-ext.cin`, `bpmf-ext.cin`, `bpmf.cin`, `punctuations.cin`)
  - MIT McBopomofo 2026 Traditional Chinese corpus (`BPMFBase.txt`, `BPMFMappings.txt`, `phrase.occ`, `exclusion.txt`)
  - CC0-1.0 OpenFormosa Common Voice 25 Traditional Chinese bigrams (`bigrams.tsv`)
  - Apache-2.0 OpenCC TC->SC & HK variant dictionaries (`TWVariantsRevPhrases.txt`, `TSPhrases.txt`, `TSCharacters.txt`, `HKVariants.txt`, `HKVariantsPhrases.txt`)
  - Unicode-3.0 Unicode 16.0.0 Unihan Database (`Unihan.zip`: `Unihan_Readings.txt` + `Unihan_DictionaryLikeData.txt` `kHKGlyph`)
  - CC0-1.0 YuetYam Cantonese frequency & 5-stroke datasets (`jyutping.txt`, `stroke.txt`; excludes `wordshk.txt`)
  - CC-BY-4.0 Rime Cantonese (CanCLID) character & phrase dictionaries (`jyut6ping3.chars.dict.yaml`, `jyut6ping3.words.dict.yaml`; excludes `ODbL` maps and `LGPL`/`GPL` `essay-cantonese.txt`)
  - CC-BY-4.0 Hong Kong Cantonese Corpus (`HKCanCor` `hkcancor-utf8.zip`) spoken conversational token counts
  - CC0-1.0 Cantonese-Traditional Chinese Parallel Corpus (`CTCPC` `sents.json` via `jacksonllee/pycantonese`; excludes `MPL-2.0` `common_voice`)
  - CC0-1.0 CanCLID Cantonese Expressions (`constructions/list3.txt`, `list4.txt`, `negation.txt`)
  - MIT Jackchows Cangjie 5 Hong Kong character table (`Cangjie5_HK.txt`)

License firewall: copyleft (`LGPL-2.1+` libchewing-data, `LGPL-3.0` rime-essay /
rime-cantonese-schemes / rime-stroke / rime-cangjie, `GPL-3.0` Cifu / essay-cantonese /
TypeDuck essay.txt, `MPL-2.0` pycantonese/common_voice), non-commercial
(`words.hk` / `wordshk.txt`, `CC BY-NC`), `CC-BY-SA`, `ODbL-1.0`, and legacy
`BSD-3-Clause` upstream blobs are explicitly excluded from this MIT distribution.

Then invokes the pure-Rust `KeyKeyDbCooker.exe` (linked against Windows 11 inbox
`winsqlite3.dll`) to emit BOTH:
  1. `KeyKey.db` (SQLite lexicon for compatibility & PhraseBridge reading lookup)
  2. `KeyKeyLexicon.klm` (`"KKLM2026"` zero-copy `MapViewOfFile` binary lexicon)

Pass `--from-source-only` to explicitly cook strictly from the built-in
MIT pure-Rust fallback tables in `KeyKeyDbCooker.exe` with zero network access.
Default mode fails fast (non-zero exit) if any pinned corpus artifact cannot be fetched or verified.
"""

import argparse
import hashlib
import json
import os
import pathlib
import re
import shutil
import sqlite3
import struct
import subprocess
import sys
import urllib.error
import urllib.request
import zipfile

OPENVANILLA_COMMIT = "4a5ccb74df46db6872353456acd6dae8de73651b"
CHIAKEY_COMMIT = "53ffead237c292ae75ad3e62efb13351e0ee980a"
MCBOPOMOFO_COMMIT = "34fad8208fade9b6f99fe9961baaeb007c1f1bc4"
OPENCC_COMMIT = "4a864b33bb70ebd3254a05e332e8a8c64d3895b5"
YUETYAM_COMMIT = "d9bcc17fa49ae3398b68cae81e2188d568f7c614"
RIME_CANTONESE_COMMIT = "259f0e48bba840c3a2e0d117539e96937f3d89bc"
CANGJIE5_COMMIT = "c9b64e77951cba48bdfa5de8eaedd1a908666b9b"
HKCANCOR_COMMIT = "39aeadf920e0b5ca93d0ad7792c59e740e7bdd65"
PYCANTONESE_CTCPC_COMMIT = "3d729c01e53f6056cb1c6c527953837e9a106147"
CANCLID_EXPRESSIONS_COMMIT = "16a80e6c14b9f00c767dff4910b04579f8ee136c"
# Vendored from standalone `github.com/keithligh/NewYale` (release `v1.0.0` / commit `1ac9401`, MIT compilation / CC-BY-4.0 Adapted Material).
EXPECTED_NEWYALE_CIN_SHA256 = "96490cf63fdc0b373b754fbd6c2f7742d8b5972221b3bed51484ffe2b99e2b1a"

# Strictly permissive (MIT / CC0-1.0 / Apache-2.0 / CC-BY-4.0; zero BSD-3-Clause) pinned artifacts only.
PINNED_ARTIFACTS = {
    "ov_cj_base": {
        "relpath": os.path.join("openvanilla", "cj.cin"),
        "license": "MIT",
        "url": f"https://raw.githubusercontent.com/openvanilla/OpenVanilla/{OPENVANILLA_COMMIT}/DataTables/cj.cin",
        "sha256": "3209aeee3c16f31a26275299e2f1a61e7d3ae0b42037dc571d64755fd4790c60",
    },
    "ov_cj_ext": {
        "relpath": os.path.join("openvanilla", "cj-ext.cin"),
        "license": "MIT",
        "url": f"https://raw.githubusercontent.com/openvanilla/OpenVanilla/{OPENVANILLA_COMMIT}/DataTables/cj-ext.cin",
        "sha256": "9304afe835bdfa530596e1e67a39a04b4bfdfd61b4800b2a11644a5e244f6a23",
    },
    "ov_simplex_ext": {
        "relpath": os.path.join("openvanilla", "simplex-ext.cin"),
        "license": "MIT",
        "url": f"https://raw.githubusercontent.com/openvanilla/OpenVanilla/{OPENVANILLA_COMMIT}/DataTables/simplex-ext.cin",
        "sha256": "8d925bfbd524dbc6042a1ce89912aadc17d8aa34109410a22948fd07c2d006e9",
    },
    "ov_bpmf_ext": {
        "relpath": os.path.join("openvanilla", "bpmf-ext.cin"),
        "license": "MIT",
        "url": f"https://raw.githubusercontent.com/openvanilla/OpenVanilla/{OPENVANILLA_COMMIT}/DataTables/bpmf-ext.cin",
        "sha256": "5242c6e813cf42710c82378376aa59df14047db2f13fd446ffe2e64f636dae1f",
    },
    "ov_bpmf": {
        "relpath": os.path.join("openvanilla", "bpmf.cin"),
        "license": "MIT",
        "url": f"https://raw.githubusercontent.com/openvanilla/OpenVanilla/{OPENVANILLA_COMMIT}/DataTables/bpmf.cin",
        "sha256": "ea999e843d99c96bfd185b49939865849a1d8004dc5725722a2cf5ac042aff94",
    },
    "ov_punctuations": {
        "relpath": os.path.join("openvanilla", "punctuations.cin"),
        "license": "MIT",
        "url": f"https://raw.githubusercontent.com/openvanilla/OpenVanilla/{OPENVANILLA_COMMIT}/DataTables/punctuations.cin",
        "sha256": "3da4de4e15a736533915c403df6da3b857a721fce54605ff0a9d90112003dc8d",
    },
    "mc_base": {
        "relpath": os.path.join("mcbopomofo", "BPMFBase.txt"),
        "license": "MIT",
        "url": f"https://raw.githubusercontent.com/openvanilla/McBopomofo/{MCBOPOMOFO_COMMIT}/Source/Data/BPMFBase.txt",
        "sha256": "0acea11158afb2d4bf6e81729b427c3807c377c9656f6438221ac510ccae29bd",
    },
    "mc_mappings": {
        "relpath": os.path.join("mcbopomofo", "BPMFMappings.txt"),
        "license": "MIT",
        "url": f"https://raw.githubusercontent.com/openvanilla/McBopomofo/{MCBOPOMOFO_COMMIT}/Source/Data/BPMFMappings.txt",
        "sha256": "0972cc95cce2fe50fb933a304305203def87e09361f0f7b9b23195cda7801a78",
    },
    "mc_occ": {
        "relpath": os.path.join("mcbopomofo", "phrase.occ"),
        "license": "MIT",
        "url": f"https://raw.githubusercontent.com/openvanilla/McBopomofo/{MCBOPOMOFO_COMMIT}/Source/Data/phrase.occ",
        "sha256": "a58542861974bb1284988e989c1ef3cf28a358a5461ebf57e1b21db916fd3f47",
    },
    "mc_exclusion": {
        "relpath": os.path.join("mcbopomofo", "exclusion.txt"),
        "license": "MIT",
        "url": f"https://raw.githubusercontent.com/openvanilla/McBopomofo/{MCBOPOMOFO_COMMIT}/Source/Data/exclusion.txt",
        "sha256": "d0d72eb220d31d5800658de8d788a9e2531b504e9f05ffe633fb11d43d217a3d",
    },
    "openformosa_bigrams": {
        "relpath": os.path.join("openformosa", "bigrams.tsv"),
        "license": "CC0-1.0",
        "url": f"https://raw.githubusercontent.com/chiakich/ChiaKey-Lexicon/{CHIAKEY_COMMIT}/sources/openformosa-common-voice-25-zh-tw/bigrams.tsv",
        "sha256": "c08cc0c7d04eca2a0a893cf2586b4977920c655366f5627966fad6c5896475b8",
    },
    "opencc_ts_chars": {
        "relpath": os.path.join("opencc", "TSCharacters.txt"),
        "license": "Apache-2.0",
        "url": f"https://raw.githubusercontent.com/BYVoid/OpenCC/{OPENCC_COMMIT}/data/dictionary/TSCharacters.txt",
        "sha256": "9ff46a7d30e5765375eb13d33f2b03a34d298913caf2b120380679f33ae1642d",
    },
    "opencc_ts_phrases": {
        "relpath": os.path.join("opencc", "TSPhrases.txt"),
        "license": "Apache-2.0",
        "url": f"https://raw.githubusercontent.com/BYVoid/OpenCC/{OPENCC_COMMIT}/data/dictionary/TSPhrases.txt",
        "sha256": "1b1e60a3d50492bc088bcd4372152570b5f0ccbe2ded0b66c90b6b8eeb5f849f",
    },
    "opencc_tw_rev": {
        "relpath": os.path.join("opencc", "TWVariantsRevPhrases.txt"),
        "license": "Apache-2.0",
        "url": f"https://raw.githubusercontent.com/BYVoid/OpenCC/{OPENCC_COMMIT}/data/dictionary/TWVariantsRevPhrases.txt",
        "sha256": "222cb0ad3088bedf95ebafb7e21ac15a8290c0b591731d654499a2db7308e536",
    },
    "opencc_hk_variants": {
        "relpath": os.path.join("opencc", "HKVariants.txt"),
        "license": "Apache-2.0",
        "url": f"https://raw.githubusercontent.com/BYVoid/OpenCC/{OPENCC_COMMIT}/data/dictionary/HKVariants.txt",
        "sha256": "e5cd4345303224587102f2c9e4d2b67d2b7e349c6ce9152e4a118f4656cf7302",
    },
    "opencc_hk_phrases": {
        "relpath": os.path.join("opencc", "HKVariantsPhrases.txt"),
        "license": "Apache-2.0",
        "url": f"https://raw.githubusercontent.com/BYVoid/OpenCC/{OPENCC_COMMIT}/data/dictionary/HKVariantsPhrases.txt",
        "sha256": "d2ff94b01932473237415a3c12d2736968abd36079bad01393371168df8a2306",
    },
    "unihan_zip": {
        "relpath": os.path.join("unihan", "Unihan.zip"),
        "license": "Unicode-3.0",
        "url": "https://www.unicode.org/Public/16.0.0/ucd/Unihan.zip",
        "sha256": "b8f000df69de7828d21326a2ffea462b04bc7560022989f7cc704f10521ef3e0",
    },
    "yuetyam_jyutping": {
        "relpath": os.path.join("cantonese", "yuetyam_jyutping.txt"),
        "license": "CC0-1.0",
        "url": f"https://raw.githubusercontent.com/yuetyam/jyutping/{YUETYAM_COMMIT}/Modules/Preparing/Sources/Preparing/Resources/jyutping.txt",
        "sha256": "30d6722f0c4ba651e3d9cc0ac19bb9f60d7f1b6badc8cbbdfbe5b0449a32915a",
    },
    "yuetyam_stroke": {
        "relpath": os.path.join("cantonese", "stroke.txt"),
        "license": "CC0-1.0",
        "url": f"https://raw.githubusercontent.com/yuetyam/jyutping/{YUETYAM_COMMIT}/Modules/Preparing/Sources/Preparing/Resources/stroke.txt",
        "sha256": "293309af6dd642fb9c26ebe5b1dadc136cd4a52113c83389ce44d0c3cefb542a",
    },
    "rime_cantonese_chars": {
        "relpath": os.path.join("cantonese", "jyut6ping3.chars.dict.yaml"),
        "license": "CC-BY-4.0",
        "url": f"https://raw.githubusercontent.com/rime/rime-cantonese/{RIME_CANTONESE_COMMIT}/jyut6ping3.chars.dict.yaml",
        "sha256": "9b053a594c80eae76545bcdd83239884a49b1ba48b89ca0ab9e8daac79f33013",
    },
    "rime_cantonese_words": {
        "relpath": os.path.join("cantonese", "jyut6ping3.words.dict.yaml"),
        "license": "CC-BY-4.0",
        "url": f"https://raw.githubusercontent.com/rime/rime-cantonese/{RIME_CANTONESE_COMMIT}/jyut6ping3.words.dict.yaml",
        "sha256": "54d174ad2bb997e4a678b7b076b84e4dc5914481b32467cdea3b43e88b7d5474",
    },
    "cangjie5_hk": {
        "relpath": os.path.join("cantonese", "Cangjie5_HK.txt"),
        "license": "MIT",
        "url": f"https://raw.githubusercontent.com/Jackchows/Cangjie5/{CANGJIE5_COMMIT}/Cangjie5_HK.txt",
        "sha256": "2339b7dfc11d6675c6efe5e1d42ace576f4663328d6ef63f6d96a90a6f5f2252",
    },
    "hkcancor_utf8": {
        "relpath": os.path.join("cantonese", "hkcancor-utf8.zip"),
        "license": "CC-BY-4.0",
        "url": f"https://raw.githubusercontent.com/fcbond/hkcancor/{HKCANCOR_COMMIT}/data/hkcancor-utf8.zip",
        "sha256": "09223963b8756254e15353cad843f8a4b0cbc4b9223dc8a8fa27fb1cf846057e",
    },
    "ctcpc_sents": {
        "relpath": os.path.join("cantonese", "ctcpc_sents.json"),
        "license": "CC0-1.0",
        "url": f"https://raw.githubusercontent.com/jacksonllee/pycantonese/{PYCANTONESE_CTCPC_COMMIT}/src/pycantonese/data/ctcpc/sents.json",
        "sha256": "7538e16c0cce9016731f238062c76304a5cb1154850cb7387fbe44c9b14f60cb",
    },
    "canclid_expr_list3": {
        "relpath": os.path.join("cantonese", "canclid_expressions_list3.txt"),
        "license": "CC0-1.0",
        "url": f"https://raw.githubusercontent.com/CanCLID/expressions/{CANCLID_EXPRESSIONS_COMMIT}/constructions/list3.txt",
        "sha256": "b61d9326e2b3c42760f0085c4f97ecf42aa329a37bb977cce4b806abc167fe2f",
    },
    "canclid_expr_list4": {
        "relpath": os.path.join("cantonese", "canclid_expressions_list4.txt"),
        "license": "CC0-1.0",
        "url": f"https://raw.githubusercontent.com/CanCLID/expressions/{CANCLID_EXPRESSIONS_COMMIT}/constructions/list4.txt",
        "sha256": "f10dd20f0e7b64e001c49ebe64d1e2a90ae0bbf1d75baac3e6f06ea961d36d12",
    },
    "canclid_expr_negation": {
        "relpath": os.path.join("cantonese", "canclid_expressions_negation.txt"),
        "license": "CC0-1.0",
        "url": f"https://raw.githubusercontent.com/CanCLID/expressions/{CANCLID_EXPRESSIONS_COMMIT}/constructions/negation.txt",
        "sha256": "a4397637ab2ff31f9df71d2fb7203f1fa3895925252e66e287abf53c2937c95b",
    },
}


class SeedIntegrityError(RuntimeError):
    """Raised when a downloaded corpus artifact fails pinned SHA-256 verification."""


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest().lower()


def sha256_lf_normalized_file(path: str) -> str:
    raw = pathlib.Path(path).read_bytes().replace(b"\r\n", b"\n")
    return hashlib.sha256(raw).hexdigest().lower()


def fetch_verified_artifact(cache_dir: str, spec: dict) -> str:
    dest_path = os.path.join(cache_dir, spec["relpath"])
    os.makedirs(os.path.dirname(dest_path), exist_ok=True)
    expected_sha = spec["sha256"]

    if os.path.isfile(dest_path) and sha256_file(dest_path) == expected_sha:
        print(f"[BuildDatabase] Cached [{spec['license']}]: {spec['relpath']} ({expected_sha[:12]}...)")
        return dest_path

    print(f"[BuildDatabase] Downloading [{spec['license']}]: {spec['relpath']}...")
    req = urllib.request.Request(spec["url"], headers={"User-Agent": "KeyKeyWin-2026-Builder"})
    tmp_path = dest_path + ".download"
    with urllib.request.urlopen(req, timeout=120) as resp, open(tmp_path, "wb") as out:
        shutil.copyfileobj(resp, out)

    actual_sha = sha256_file(tmp_path)
    if actual_sha != expected_sha:
        os.remove(tmp_path)
        raise SeedIntegrityError(
            f"Pinned SHA-256 mismatch for {spec['relpath']}: expected {expected_sha}, got {actual_sha}"
        )

    os.replace(tmp_path, dest_path)
    with open(dest_path + ".sha256", "w", encoding="utf-8") as sf:
        sf.write(f"{expected_sha}  {os.path.basename(dest_path)}\n")
    print(f"[BuildDatabase] Verified SHA-256 ({actual_sha[:12]}...): {spec['relpath']}")
    return dest_path


def _is_cjk_char(ch: str) -> bool:
    u = ord(ch)
    return (
        0x4E00 <= u <= 0x9FFF
        or 0x3400 <= u <= 0x4DBF
        or 0xF900 <= u <= 0xFAFF
        or 0x20000 <= u <= 0x323AF
    )


def prepare_hkcancor_tsv(zip_path: str, out_tsv_path: str) -> None:
    """Deterministically extracts HKCanCor spoken multi-char Cantonese token counts to TSV."""
    syl_re = re.compile(r"[a-z]+[1-6]")
    counts: dict[tuple[str, str], int] = {}
    with zipfile.ZipFile(zip_path, "r") as zf:
        utf8_members = sorted(
            n for n in zf.namelist() if n.startswith("utf8/") and not n.endswith("/")
        )
        for name in utf8_members:
            text = zf.read(name).decode("utf-8", errors="replace")
            in_sent_tag = False
            for raw_line in text.splitlines():
                line = raw_line.strip()
                if not line:
                    continue
                if line == "<sent_tag>":
                    in_sent_tag = True
                    continue
                if line == "</sent_tag>":
                    in_sent_tag = False
                    continue
                if not in_sent_tag:
                    continue
                parts = line.split("/")
                if len(parts) < 3:
                    continue
                word = parts[0].strip()
                pron = parts[2].strip().lower()
                if not (2 <= len(word) <= 6) or not all(_is_cjk_char(c) for c in word):
                    continue
                syls = syl_re.findall(pron)
                if len(syls) != len(word):
                    continue
                key = (word, " ".join(syls))
                counts[key] = counts.get(key, 0) + 1
    tmp_path = out_tsv_path + ".tmp"
    with open(tmp_path, "w", encoding="utf-8", newline="\n") as out:
        for (word, spaced_jp), cnt in sorted(counts.items()):
            out.write(f"{word}\t{spaced_jp}\t{cnt}\n")
    os.replace(tmp_path, out_tsv_path)
    print(f"[BuildDatabase] Prepared HKCanCor spoken tokens: {len(counts):,} multi-char entries")


def prepare_unihan_files(zip_path: str, out_dir: str) -> None:
    """Deterministically extracts Unihan_Readings.txt and Unihan_DictionaryLikeData.txt from Unihan.zip."""
    targets = ("Unihan_Readings.txt", "Unihan_DictionaryLikeData.txt")
    os.makedirs(out_dir, exist_ok=True)
    with zipfile.ZipFile(zip_path, "r") as zf:
        names = set(zf.namelist())
        for member in targets:
            if member not in names:
                raise RuntimeError(f"Unihan.zip missing required member {member}")
            dest = os.path.join(out_dir, member)
            tmp = dest + ".tmp"
            with zf.open(member, "r") as src, open(tmp, "wb") as dst:
                shutil.copyfileobj(src, dst)
            os.replace(tmp, dest)
    print(f"[BuildDatabase] Prepared Unicode 16.0.0 Unihan files in {out_dir}")


def prepare_ctcpc_lines(json_path: str, out_txt_path: str) -> None:
    """Deterministically writes CTCPC spoken Cantonese sentences as one UTF-8 line per sentence."""
    with open(json_path, "r", encoding="utf-8") as jf:
        sents = json.load(jf)
    if not isinstance(sents, list) or len(sents) < 10000:
        raise RuntimeError(f"Unexpected CTCPC JSON payload in {json_path}")
    tmp_path = out_txt_path + ".tmp"
    written = 0
    with open(tmp_path, "w", encoding="utf-8", newline="\n") as out:
        for item in sents:
            if not isinstance(item, str):
                continue
            cleaned = item.replace("\r", " ").replace("\n", " ").strip()
            if cleaned:
                out.write(cleaned + "\n")
                written += 1
    os.replace(tmp_path, out_txt_path)
    print(f"[BuildDatabase] Prepared CTCPC spoken sentences: {written:,} lines")


def fnv1a64(data: bytes) -> int:
    h = 0xCBF29CE484222325
    prime = 0x00000100000001B3
    mask = 0xFFFFFFFFFFFFFFFF
    for b in data:
        h = ((h ^ b) * prime) & mask
    return h


def verify_cooked_artifacts(db_path: str, klm_path: str, from_source_only: bool = False) -> None:
    required_tables = [
        "unigrams",
        "bigrams",
        "associated_phrases",
        "Mandarin-bpmf-cin",
        "Generic-Relaxhk-cin",
        "Generic-NewYale-cin",
        "Generic-cj-cin",
        "Generic-simplex-cin",
        "Generic-cj5-hk-cin",
        "Generic-simplex5-hk-cin",
        "Generic-stroke5-cin",
        "Punctuations-cj-halfwidth-cin",
        "Punctuations-cj-mixedwidth-cin",
        "BopomofoCorrection-bopomofo-correction-cin",
        "tc2sc_map",
        "prepopulated_service_data",
        "cooked_information",
    ]
    # Empirical full-corpus minimum row floors (built-in offline stub has <100 rows;
    # full cooked corpus has >100K unigrams/bigrams, >10K CJ5/CJ3 rows, >10K @C: Cantonese rows).
    full_build_table_floors = {
        "unigrams": 100000,
        "bigrams": 10000,
        "Generic-Relaxhk-cin": 11000,
        "Generic-NewYale-cin": 150000,
        "Generic-cj5-hk-cin": 50000,
        "Generic-cj-cin": 25000,
        "Generic-simplex5-hk-cin": 50000,
        "Generic-simplex-cin": 25000,
        "Generic-stroke5-cin": 50000,
    }
    conn = sqlite3.connect(pathlib.Path(db_path).resolve().as_uri() + "?mode=ro", uri=True)
    try:
        cur = conn.cursor()
        integrity = cur.execute("PRAGMA quick_check").fetchone()[0]
        if integrity != "ok":
            raise RuntimeError(f"SQLite quick_check failed: {integrity}")
        for tbl in required_tables:
            count = cur.execute(f'SELECT COUNT(*) FROM "{tbl}"').fetchone()[0]
            min_rows = 1 if from_source_only else full_build_table_floors.get(tbl, 1)
            if count < min_rows:
                raise RuntimeError(
                    f"Required table '{tbl}' has {count} rows (minimum required: {min_rows})"
                )
        retired_abbrev_count = cur.execute(
            "SELECT COUNT(*) FROM unigrams WHERE qstring LIKE '@CA:%'"
        ).fetchone()[0]
        if retired_abbrev_count != 0:
            raise RuntimeError(
                f"Cooked lexicon must contain 0 retired '@CA:%' rows, found {retired_abbrev_count}"
            )
        ci_anchor_count = cur.execute(
            "SELECT COUNT(*) FROM unigrams WHERE qstring LIKE '@CI:%'"
        ).fetchone()[0]
        min_ci_rows = 25 if from_source_only else 90000
        if ci_anchor_count < min_ci_rows:
            raise RuntimeError(
                f"Cooked lexicon missing Cantonese '@CI:%' anchor index: {ci_anchor_count} rows (minimum {min_ci_rows})"
            )
        ci_mgs = cur.execute(
            "SELECT current FROM unigrams WHERE qstring = '@CI:mgs' ORDER BY probability DESC LIMIT 1"
        ).fetchone()
        if not ci_mgs or ci_mgs[0] != "唔該晒\tm-goi-saai":
            raise RuntimeError(
                f"@CI:mgs top entry must be '唔該晒\\tm-goi-saai', got {ci_mgs}"
            )
        ci_gdw = cur.execute(
            "SELECT current FROM unigrams WHERE qstring = '@CI:Gdw' ORDER BY probability DESC LIMIT 1"
        ).fetchone()
        if not ci_gdw or ci_gdw[0] != "廣東話\tgwong-dung-waa":
            raise RuntimeError(
                f"@CI:Gdw top entry must be '廣東話\\tgwong-dung-waa', got {ci_gdw}"
            )
        ci_zhj = cur.execute(
            "SELECT COUNT(*) FROM unigrams WHERE qstring = '@CI:zhj' AND current = '張學友\tzoeng-hok-jau'"
        ).fetchone()[0]
        if ci_zhj != 1:
            raise RuntimeError(
                f"@CI:zhj must contain '張學友\\tzoeng-hok-jau', found {ci_zhj}"
            )
        for ci_q, ci_val in (
            ("@CI:sg", "收工\tsau-gung"),
            ("@CI:cs", "吹水\tceoi-seoi"),
            ("@CI:md", "埋單\tmaai-daan"),
            ("@CI:dnc", "凍檸茶\tdung-ning-caa"),
            ("@CI:sds", "西多士\tsai-do-si"),
            ("@CI:Nm", "外賣\tngoi-maai"),
            ("@CI:hh", "紅磡\thung-ham"),
            ("@CI:zd", "佐敦\tzo-deon"),
            ("@CI:zsz", "尖沙咀\tzim-saa-zeoi"),
            ("@CI:ssb", "深水埗\tsam-seoi-bou"),
            ("@CI:zGo", "將軍澳\tzoeng-gwan-ou"),
        ):
            found = cur.execute(
                "SELECT COUNT(*) FROM unigrams WHERE qstring = ? AND current = ?",
                (ci_q, ci_val),
            ).fetchone()[0]
            if found != 1:
                raise RuntimeError(
                    f"{ci_q} must contain {ci_val!r}, found {found}"
                )
        if not from_source_only:
            sg_top10 = [
                r[0]
                for r in cur.execute(
                    "SELECT current FROM unigrams WHERE qstring = '@CI:sg' ORDER BY probability DESC LIMIT 10"
                ).fetchall()
            ]
            if "收工\tsau-gung" not in sg_top10:
                raise RuntimeError(
                    f"@CI:sg must include '收工\\tsau-gung' in top 10, got {sg_top10}"
                )
        assoc_m = cur.execute(
            "SELECT data FROM associated_phrases WHERE headchar = '唔'"
        ).fetchone()
        if not assoc_m or not assoc_m[0].startswith("該,"):
            raise RuntimeError(
                f"associated_phrases['唔'] must start with Cantonese '該,', got {assoc_m}"
            )
        assoc_king = cur.execute(
            "SELECT data FROM associated_phrases WHERE headchar = '傾'"
        ).fetchone()
        if not assoc_king or not assoc_king[0].startswith("偈,"):
            raise RuntimeError(
                f"associated_phrases['傾'] must start with Cantonese '偈,', got {assoc_king}"
            )
        assoc_canto_rows = cur.execute(
            "SELECT COUNT(*) FROM associated_phrases WHERE headchar NOT LIKE '@%'"
        ).fetchone()[0]
        assoc_written_rows = cur.execute(
            "SELECT COUNT(*) FROM associated_phrases WHERE headchar LIKE '@W:%'"
        ).fetchone()[0]
        min_canto_assoc = 1 if from_source_only else 4000
        min_written_assoc = 1 if from_source_only else 3500
        if assoc_canto_rows < min_canto_assoc or assoc_written_rows < min_written_assoc:
            raise RuntimeError(
                f"associated_phrases dual-mode floor failed: canto={assoc_canto_rows} (min {min_canto_assoc}), "
                f"written={assoc_written_rows} (min {min_written_assoc})"
            )
        if not from_source_only:
            assoc_wo = cur.execute(
                "SELECT data FROM associated_phrases WHERE headchar = '我'"
            ).fetchone()
            wo_tails = assoc_wo[0].split(",") if assoc_wo else []
            if not wo_tails or wo_tails[0] != "哋" or "們" not in wo_tails[:9]:
                raise RuntimeError(
                    f"associated_phrases['我'] (Cantonese) must start with '哋' and include '們' on page 1, got {wo_tails[:9]}"
                )
            assoc_w_wo = cur.execute(
                "SELECT data FROM associated_phrases WHERE headchar = '@W:我'"
            ).fetchone()
            w_wo_tails = assoc_w_wo[0].split(",") if assoc_w_wo else []
            if (
                not w_wo_tails
                or w_wo_tails[0] != "們"
                or "國" not in w_wo_tails[:9]
                or any(c in w_wo_tails for c in ("哋", "係", "嘅"))
            ):
                raise RuntimeError(
                    f"associated_phrases['@W:我'] (Written) must lead with '們', include '國', and exclude Cantonese particles, got {w_wo_tails[:12]}"
                )
            assoc_w_dui = cur.execute(
                "SELECT data FROM associated_phrases WHERE headchar = '@W:對'"
            ).fetchone()
            w_dui_tails = assoc_w_dui[0].split(",") if assoc_w_dui else []
            if not w_dui_tails or w_dui_tails[0] != "於" or "唔住" in w_dui_tails:
                raise RuntimeError(
                    f"associated_phrases['@W:對'] (Written) must lead with '於' without '唔住', got {w_dui_tails[:12]}"
                )
            assoc_w_dim = cur.execute(
                "SELECT data FROM associated_phrases WHERE headchar = '@W:點'"
            ).fetchone()
            w_dim_tails = assoc_w_dim[0].split(",") if assoc_w_dim else []
            if not w_dim_tails or any(c in w_dim_tails for c in ("解", "樣", "算")):
                raise RuntimeError(
                    f"associated_phrases['@W:點'] (Written) must exclude Cantonese '解/樣/算', got {w_dim_tails[:12]}"
                )
        if not from_source_only:
            canto_count = cur.execute(
                "SELECT COUNT(*) FROM unigrams WHERE qstring LIKE '@C:%'"
            ).fetchone()[0]
            if canto_count < 50000:
                raise RuntimeError(
                    f"Full lexicon build missing Cantonese corpus: only {canto_count} '@C:%' rows (minimum 50000)"
                )
            for cj3_k, cj3_v in (
                ("dlwv", "樓"),
                ("mwyl", "面"),
                ("rhhe", "嚟"),
                ("jjyt", "𨋢"),
            ):
                found = cur.execute(
                    'SELECT COUNT(*) FROM "Generic-cj-cin" WHERE key = ? AND value = ?',
                    (cj3_k, cj3_v),
                ).fetchone()[0]
                if found < 1:
                    raise RuntimeError(
                        f'Generic-cj-cin must contain ({cj3_k!r}, {cj3_v!r}), found {found}'
                    )
            for q3_k, q3_v in (
                ("dv", "樓"),
                ("ml", "面"),
                ("re", "嚟"),
                ("jt", "𨋢"),
                ("rv", "𠵱"),
                ("ru", "𡃁"),
                ("be", "𥄫"),
                ("rl", "𠮶"),
            ):
                found = cur.execute(
                    'SELECT COUNT(*) FROM "Generic-simplex-cin" WHERE key = ? AND value = ?',
                    (q3_k, q3_v),
                ).fetchone()[0]
                if found < 1:
                    raise RuntimeError(
                        f'Generic-simplex-cin must contain ({q3_k!r}, {q3_v!r}), found {found}'
                    )
            q3_hi_first = cur.execute(
                'SELECT value FROM "Generic-simplex-cin" WHERE key = ? ORDER BY rowid ASC LIMIT 1',
                ("hi",),
            ).fetchone()
            if not q3_hi_first or q3_hi_first[0] != "凡":
                raise RuntimeError(
                    f"Generic-simplex-cin 'hi' #1 must remain '凡', got {q3_hi_first}"
                )
        py_base_count = cur.execute(
            "SELECT COUNT(*) FROM unigrams WHERE qstring LIKE '@P:%'"
        ).fetchone()[0]
        py_toned_count = cur.execute(
            "SELECT COUNT(*) FROM unigrams WHERE qstring LIKE '@PT:%'"
        ).fetchone()[0]
        py_rev_count = cur.execute(
            "SELECT COUNT(*) FROM unigrams WHERE qstring LIKE '@PR:%'"
        ).fetchone()[0]
        min_py_rows = 1 if from_source_only else 20000
        if py_base_count < min_py_rows or py_toned_count < min_py_rows or py_rev_count < (1 if from_source_only else 10000):
            raise RuntimeError(
                f"Cooked lexicon missing EDB HanyuPinyin index: @P={py_base_count}, @PT={py_toned_count}, @PR={py_rev_count}"
            )
        for py_q, expected_top in (
            ("@P:la-ji", "垃圾"),
            ("@P:wei-sheng", "衞生"),
            ("@P:mian-bao", "麪包"),
            ("@P:li-mian", "裏面"),
            ("@P:xing-qi", "星期"),
            ("@PT:xing1-qi1", "星期"),
            ("@P:zhao-ji", "着急"),
            ("@P:zhu-ming", "著名"),
        ):
            top = cur.execute(
                "SELECT current FROM unigrams WHERE qstring = ? ORDER BY probability DESC LIMIT 1",
                (py_q,),
            ).fetchone()
            if not top or top[0] != expected_top:
                raise RuntimeError(
                    f"EDB HanyuPinyin {py_q} #1 must be {expected_top!r}, got {top}"
                )
        for py_q, required_char in (
            ("@P:lv", "綠"),
            ("@PT:lv4", "綠"),
            ("@P:cun", "邨"),
            ("@P:bu", "埗"),
            ("@P:zei", "鰂"),
        ):
            top9 = [
                r[0]
                for r in cur.execute(
                    "SELECT current FROM unigrams WHERE qstring = ? ORDER BY probability DESC LIMIT 9",
                    (py_q,),
                ).fetchall()
            ]
            if required_char not in top9:
                raise RuntimeError(
                    f"EDB HanyuPinyin {py_q} Page 1 must include {required_char!r}, got {top9}"
                )
        lu_has_green = cur.execute(
            "SELECT COUNT(*) FROM unigrams WHERE qstring = '@P:lu' AND current = '綠'"
        ).fetchone()[0]
        if lu_has_green != 0:
            raise RuntimeError("EDB HanyuPinyin @P:lu must NOT contain '綠' (strict ü=v rule)")
        en_count = cur.execute(
            "SELECT COUNT(DISTINCT qstring) FROM unigrams WHERE qstring LIKE '@E:%'"
        ).fetchone()[0]
        min_en_keys = 350 if from_source_only else 2000
        if en_count < min_en_keys:
            raise RuntimeError(
                f"Cooked lexicon missing @E: English->HK index: got {en_count} keys (expected >= {min_en_keys})"
            )
        for en_q, expected_top in (
            ("@E:but", "但係"),
            ("@E:sometimes", "有時"),
            ("@E:forget", "唔記得"),
            ("@E:remember", "記得"),
            ("@E:english", "英文"),
            ("@E:help", "幫"),
            ("@E:bread", "麪包"),
            ("@E:estate", "屋邨"),
            ("@E:lift", "𨋢"),
        ):
            top = cur.execute(
                "SELECT current FROM unigrams WHERE qstring = ? ORDER BY probability DESC LIMIT 1",
                (en_q,),
            ).fetchone()
            if not top or top[0] != expected_top:
                raise RuntimeError(
                    f"English->HK {en_q} #1 must be {expected_top!r}, got {top}"
                )
        ver = cur.execute("SELECT value FROM cooked_information WHERE key = 'version'").fetchone()
        if not ver or not ver[0]:
            raise RuntimeError("Missing version in cooked_information")
        print(f"[BuildDatabase] SQLite integrity verified: {db_path} (version={ver[0]})")
    finally:
        conn.close()

    if not os.path.isfile(klm_path):
        raise RuntimeError(f"Missing KLM artifact: {klm_path}")
    actual_size = os.path.getsize(klm_path)
    with open(klm_path, "rb") as kf:
        klm_bytes = kf.read()
    if len(klm_bytes) < 48 or klm_bytes[:8] != b"KKLM2026":
        raise RuntimeError(f"Invalid KLM header magic in {klm_path}")
    fmt_ver, sec_cnt, total_bytes, expected_sum = struct.unpack_from("<IIQQ", klm_bytes, 8)
    uni_cnt, bi_cnt = struct.unpack_from("<II", klm_bytes, 40)
    if fmt_ver != 2 or sec_cnt != 11 or total_bytes != actual_size:
        raise RuntimeError(
            f"Corrupt KLM header: ver={fmt_ver} secs={sec_cnt} total={total_bytes} actual={actual_size}"
        )
    actual_sum = fnv1a64(memoryview(klm_bytes)[32:])
    if actual_sum != expected_sum:
        raise RuntimeError(
            f"KLM FNV-1a checksum mismatch: header=0x{expected_sum:016x} actual=0x{actual_sum:016x}"
        )
    if not from_source_only and (uni_cnt < 100000 or bi_cnt < 10000):
        raise RuntimeError(
            f"Full KLM lexicon failed minimum corpus threshold: unigrams={uni_cnt:,}, bigrams={bi_cnt:,} (minimum 100,000 / 10,000)"
        )
    print(
        f"[BuildDatabase] KLM mmap lexicon verified: {klm_path} "
        f"({actual_size:,} bytes, unigrams={uni_cnt:,}, bigrams={bi_cnt:,}, fnv1a=0x{actual_sum:016x})"
    )


def resolve_default_version(repo_root: str) -> str:
    cmake_path = os.path.join(repo_root, "CMakeLists.txt")
    if os.path.isfile(cmake_path):
        with open(cmake_path, "r", encoding="utf-8") as fh:
            m = re.search(r"project\(KeyKeyWin VERSION (\d+\.\d+\.\d+)\s", fh.read())
            if m:
                return f"{m.group(1)}-win11-2026"
    cargo_path = os.path.join(repo_root, "EngineRust", "Cargo.toml")
    if os.path.isfile(cargo_path):
        with open(cargo_path, "r", encoding="utf-8") as fh:
            m = re.search(r'(?m)^version\s*=\s*"(\d+\.\d+\.\d+)"', fh.read())
            if m:
                return f"{m.group(1)}-win11-2026"
    return "2026-win11"


def main() -> int:
    parser = argparse.ArgumentParser(description="Build 2026 KeyKey.db + KeyKeyLexicon.klm for KeyKeyWin")
    parser.add_argument("--cooker", required=True, help="Path to pure-Rust KeyKeyDbCooker.exe")
    parser.add_argument("--repo-root", required=True, help="Repository root directory")
    parser.add_argument("--output", required=True, help="Output path for KeyKey.db")
    parser.add_argument("--klm-output", default=None, help="Output path for KeyKeyLexicon.klm")
    parser.add_argument("--cache-dir", default=None, help="Cache directory for pinned corpus artifacts")
    parser.add_argument("--version", default=None, help="Cooked lexicon version string (default: derived from CMakeLists.txt / Cargo.toml)")
    parser.add_argument("--from-source-only", action="store_true", help="Skip network corpus; cook strictly from built-in MIT fallback tables")
    args = parser.parse_args()
    version_str = args.version or resolve_default_version(args.repo_root)

    cache_dir = args.cache_dir or os.path.join(args.repo_root, ".cache", "lexicon")

    out_db = os.path.abspath(args.output)
    out_klm = os.path.abspath(
        args.klm_output or os.path.join(os.path.dirname(out_db), "KeyKeyLexicon.klm")
    )
    os.makedirs(os.path.dirname(out_db), exist_ok=True)
    os.makedirs(os.path.dirname(out_klm), exist_ok=True)

    tmp_db = out_db + ".tmp"
    tmp_klm = out_klm + ".tmp"
    for p in (tmp_db, tmp_klm):
        if os.path.exists(p):
            os.remove(p)

    newyale_cin_path = os.path.join(args.repo_root, "DataTables", "NewYale.cin")
    if not os.path.isfile(newyale_cin_path):
        print(
            f"[BuildDatabase] ERROR: Missing vendored NewYale.cin at {newyale_cin_path}",
            file=sys.stderr,
        )
        return 2
    actual_newyale_sha = sha256_lf_normalized_file(newyale_cin_path)
    if actual_newyale_sha != EXPECTED_NEWYALE_CIN_SHA256:
        print(
            f"[BuildDatabase] ERROR: Vendored DataTables/NewYale.cin SHA-256 mismatch: "
            f"expected {EXPECTED_NEWYALE_CIN_SHA256}, got {actual_newyale_sha}",
            file=sys.stderr,
        )
        return 2
    print(f"[BuildDatabase] Verified vendored DataTables/NewYale.cin ({actual_newyale_sha[:12]}...)")

    extra_flags = []
    if not args.from_source_only:
        fetched = {}
        try:
            for key, spec in PINNED_ARTIFACTS.items():
                fetched[key] = fetch_verified_artifact(cache_dir, spec)
        except SeedIntegrityError as exc:
            print(f"[BuildDatabase] ERROR: {exc}", file=sys.stderr)
            return 2
        except (urllib.error.URLError, TimeoutError, OSError) as exc:
            print(
                f"[BuildDatabase] ERROR: Remote/cached corpus failure ({exc}). "
                "Refusing silent degradation to offline stub; pass --from-source-only explicitly for a minimal fallback build.",
                file=sys.stderr,
            )
            return 3

        if len(fetched) != len(PINNED_ARTIFACTS):
            print(
                f"[BuildDatabase] ERROR: Incomplete pinned corpus set ({len(fetched)}/{len(PINNED_ARTIFACTS)}).",
                file=sys.stderr,
            )
            return 3

        if all(
            k in fetched
            for k in (
                "ov_cj_base",
                "ov_cj_ext",
                "ov_simplex_ext",
                "ov_bpmf_ext",
                "ov_bpmf",
                "ov_punctuations",
            )
        ):
            extra_flags.extend(["--openvanilla-dir", os.path.join(cache_dir, "openvanilla")])
        if all(k in fetched for k in ("mc_base", "mc_mappings", "mc_occ", "mc_exclusion")):
            extra_flags.extend(["--mcbopomofo-dir", os.path.join(cache_dir, "mcbopomofo")])
        if "openformosa_bigrams" in fetched:
            extra_flags.extend(["--openformosa-bigrams", fetched["openformosa_bigrams"]])
        if all(
            k in fetched
            for k in (
                "opencc_ts_chars",
                "opencc_ts_phrases",
                "opencc_tw_rev",
                "opencc_hk_variants",
                "opencc_hk_phrases",
            )
        ):
            extra_flags.extend(["--opencc-dir", os.path.join(cache_dir, "opencc")])
        if "unihan_zip" in fetched:
            unihan_cache_dir = os.path.join(cache_dir, "unihan")
            prepare_unihan_files(fetched["unihan_zip"], unihan_cache_dir)
            extra_flags.extend(["--unihan-dir", unihan_cache_dir])
        if all(
            k in fetched
            for k in (
                "yuetyam_jyutping",
                "yuetyam_stroke",
                "rime_cantonese_chars",
                "rime_cantonese_words",
                "cangjie5_hk",
                "hkcancor_utf8",
                "ctcpc_sents",
                "canclid_expr_list3",
                "canclid_expr_list4",
                "canclid_expr_negation",
            )
        ):
            cantonese_cache_dir = os.path.join(cache_dir, "cantonese")
            prepare_hkcancor_tsv(
                fetched["hkcancor_utf8"],
                os.path.join(cantonese_cache_dir, "hkcancor_tokens.tsv"),
            )
            prepare_ctcpc_lines(
                fetched["ctcpc_sents"],
                os.path.join(cantonese_cache_dir, "ctcpc_sents.txt"),
            )
            extra_flags.extend(["--cantonese-dir", cantonese_cache_dir])

        if len(extra_flags) != 12:
            print(
                f"[BuildDatabase] ERROR: Missing corpus directory flags ({extra_flags}).",
                file=sys.stderr,
            )
            return 3

    cmd = [
        args.cooker,
        tmp_db,
        version_str,
        "--klm-out",
        tmp_klm,
    ] + extra_flags
    print(f"[BuildDatabase] Running: {' '.join(cmd)}")
    proc = subprocess.run(cmd, check=False)
    if proc.returncode != 0:
        for p in (tmp_db, tmp_klm):
            if os.path.exists(p):
                os.remove(p)
        return proc.returncode

    # Verify cooked artifacts and publish atomically as a consistent pair; always clean temp files.
    bak_db = out_db + ".prev_bak"
    had_prev_db = os.path.isfile(out_db)
    if os.path.exists(bak_db):
        os.remove(bak_db)
    try:
        verify_cooked_artifacts(tmp_db, tmp_klm, from_source_only=args.from_source_only)
        if had_prev_db:
            shutil.copy2(out_db, bak_db)
        os.replace(tmp_db, out_db)
        try:
            os.replace(tmp_klm, out_klm)
        except OSError:
            if had_prev_db and os.path.isfile(bak_db):
                os.replace(bak_db, out_db)
            elif os.path.isfile(out_db):
                os.remove(out_db)
            raise
    finally:
        if os.path.exists(bak_db):
            os.remove(bak_db)
        for p in (tmp_db, tmp_klm):
            if os.path.exists(p):
                os.remove(p)

    print(f"[BuildDatabase] Wrote {out_db} ({os.path.getsize(out_db):,} bytes)")
    print(f"[BuildDatabase] Wrote {out_klm} ({os.path.getsize(out_klm):,} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
