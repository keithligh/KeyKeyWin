#!/usr/bin/env python3
"""
BuildDatabase.py
Reproducible open-source KeyKey.db builder for KeyKeyWin (Windows 11 port).

Default mode fetches and SHA-256 verifies the BSD-3-Clause KeyKey Boneyard
bootstrap SQLite seed (`KeyKeySource.db`), then runs native `KeyKeyDbCooker.exe`
to layer all upstream CIN tables, Bopomofo punctuations, associated phrases,
and canned messages.

Pass `--from-source-only` (or operate offline) to cook purely from upstream
`YahooKeyKey-Source-1.1.2528/DataTables` and `Distributions/Takao/DataSource`.
"""

import argparse
import hashlib
import os
import pathlib
import shutil
import sqlite3
import subprocess
import sys
import urllib.error
import urllib.request

# Immutable pinned BSD-3-Clause KeyKey Boneyard bootstrap seed commit and SHA-256 digest.
SEED_COMMIT = "53ffead237c292ae75ad3e62efb13351e0ee980a"
SEED_DB_URL = (
    f"https://raw.githubusercontent.com/chiakich/ChiaKey-Lexicon/{SEED_COMMIT}"
    "/sources/keykey-boneyard-bootstrap/vendor/KeyKeySource.db"
)
PINNED_SEED_SHA256 = "81eeff64aa378707633229bfefb994984e1b64cd1c36d6798ba5978c173f94d2"


class SeedIntegrityError(RuntimeError):
    """Raised when a downloaded bootstrap seed fails pinned SHA-256 verification."""


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest().lower()


def download_verified_seed(cache_dir: str) -> str:
    os.makedirs(cache_dir, exist_ok=True)
    seed_path = os.path.join(cache_dir, "KeyKeySource.db")
    sha_path = os.path.join(cache_dir, "KeyKeySource.db.sha256")
    expected_sha = PINNED_SEED_SHA256

    if os.path.isfile(seed_path) and sha256_file(seed_path) == expected_sha:
        print(f"[BuildDatabase] Using cached pinned BSD seed: {seed_path} ({expected_sha[:12]}...)")
        return seed_path

    print(f"[BuildDatabase] Downloading pinned BSD-3-Clause KeyKey bootstrap seed ({SEED_COMMIT[:10]})...")
    req_db = urllib.request.Request(SEED_DB_URL, headers={"User-Agent": "KeyKeyWin-Builder"})
    tmp_path = seed_path + ".download"
    with urllib.request.urlopen(req_db, timeout=120) as resp, open(tmp_path, "wb") as out:
        shutil.copyfileobj(resp, out)

    actual_sha = sha256_file(tmp_path)
    if actual_sha != expected_sha:
        os.remove(tmp_path)
        raise SeedIntegrityError(f"Pinned SHA-256 mismatch for KeyKeySource.db: expected {expected_sha}, got {actual_sha}")

    os.replace(tmp_path, seed_path)
    with open(sha_path, "w", encoding="utf-8") as sf:
        sf.write(f"{expected_sha}  KeyKeySource.db\n")
    print(f"[BuildDatabase] Verified pinned seed SHA-256: {actual_sha}")
    return seed_path


def verify_cooked_db(db_path: str) -> None:
    required_tables = [
        "unigrams",
        "bigrams",
        "associated_phrases",
        "Mandarin-bpmf-cin",
        "Generic-cj-cin",
        "Generic-simplex-cin",
        "Punctuations-cj-halfwidth-cin",
        "Punctuations-cj-mixedwidth-cin",
        "BopomofoCorrection-bopomofo-correction-cin",
        "prepopulated_service_data",
        "cooked_information",
    ]
    # as_uri() percent-encodes '#', '?' and '%' so legal directory names cannot truncate the SQLite URI.
    conn = sqlite3.connect(pathlib.Path(db_path).resolve().as_uri() + "?mode=ro", uri=True)
    try:
        cur = conn.cursor()
        integrity = cur.execute("PRAGMA quick_check").fetchone()[0]
        if integrity != "ok":
            raise RuntimeError(f"SQLite quick_check failed: {integrity}")
        for tbl in required_tables:
            count = cur.execute(f'SELECT COUNT(*) FROM "{tbl}"').fetchone()[0]
            if count <= 0:
                raise RuntimeError(f"Required table '{tbl}' is empty")
        ver = cur.execute("SELECT value FROM cooked_information WHERE key = 'version'").fetchone()
        if not ver or not ver[0]:
            raise RuntimeError("Missing version in cooked_information")
        print(f"[BuildDatabase] Integrity verified: {db_path} (version={ver[0]})")
    finally:
        conn.close()


def main() -> int:
    parser = argparse.ArgumentParser(description="Build KeyKey.db for KeyKeyWin")
    parser.add_argument("--cooker", required=True, help="Path to KeyKeyDbCooker.exe")
    parser.add_argument("--repo-root", required=True, help="Repository root directory")
    parser.add_argument("--output", required=True, help="Output path for KeyKey.db")
    parser.add_argument("--cache-dir", default=None, help="Cache directory for bootstrap seed")
    parser.add_argument("--version", default="2.0.0-win11", help="Cooked database version string")
    parser.add_argument("--from-source-only", action="store_true", help="Skip network seed; cook strictly from local source")
    args = parser.parse_args()

    src_root = os.path.join(args.repo_root, "YahooKeyKey-Source-1.1.2528")
    data_tables_dir = os.path.join(src_root, "DataTables")
    takao_dir = os.path.join(src_root, "Distributions", "Takao")
    cache_dir = args.cache_dir or os.path.join(args.repo_root, ".cache", "lexicon")

    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    tmp_out = args.output + ".tmp"
    if os.path.exists(tmp_out):
        os.remove(tmp_out)

    if not args.from_source_only:
        try:
            seed_path = download_verified_seed(cache_dir)
            shutil.copy2(seed_path, tmp_out)
        except SeedIntegrityError as exc:
            print(f"[BuildDatabase] ERROR: {exc}", file=sys.stderr)
            if os.path.exists(tmp_out):
                os.remove(tmp_out)
            return 2
        except (urllib.error.URLError, TimeoutError, OSError) as exc:
            print(f"[BuildDatabase] Notice: Bootstrap seed unreachable ({exc}); falling back transparently to local source cooker.", file=sys.stderr)
            if os.path.exists(tmp_out):
                os.remove(tmp_out)

    cmd = [args.cooker, tmp_out, data_tables_dir, takao_dir, args.version]
    print(f"[BuildDatabase] Running: {' '.join(cmd)}")
    proc = subprocess.run(cmd, check=False)
    if proc.returncode != 0:
        if os.path.exists(tmp_out):
            os.remove(tmp_out)
        return proc.returncode

    verify_cooked_db(tmp_out)
    os.replace(tmp_out, args.output)
    print(f"[BuildDatabase] Wrote {args.output} ({os.path.getsize(args.output):,} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
