#!/usr/bin/env python3
"""Verify a Windows distribution against independently trusted build identity."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import stat
import zipfile

NAME = "LOCUS-windows-x64.zip"
MAX_ZIP = 4 * 1024**3
MAX_EXPANDED = 8 * 1024**3
MAX_ENTRIES = 20000
REQUIRED = {
    "locus.exe", "Start LOCUS.bat", "LICENSE",
    "COMMUNITY_CONTENT_PERMISSION.md", "THIRD_PARTY_NOTICES.md",
    "locus_soundtouch.dll", "soundtouch-source/upstream/COPYING.TXT",
    "soundtouch-source/soundtouch_target.cmake",
    "examples/default.locus-skin.json",
    "licenses/nlohmann-json-MIT.txt", "licenses/utf8proc.txt",
    "licenses/PicoSHA2.txt", "licenses/raylib.txt", "licenses/miniz.txt",
    "licenses/RmlUi.txt", "licenses/FreeType/docs/FTL.TXT", "licenses/SoundTouch.txt",
}
FIELDS = {"formatVersion", "version", "commit", "platform", "issuer",
          "apiOrigin", "file", "bytes", "sha256"}
DEVICE = re.compile(r"(?i)^(con|prn|aux|nul|com[1-9¹²³]|lpt[1-9¹²³])$")


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError("Duplicate manifest key")
        result[key] = value
    return result


def zip_layout(archive):
    # This is a metadata check, not an extractor or a malware scanner.
    # Reject ambiguous Windows paths, file/directory conflicts and links.
    entries = archive.infolist()
    if not 1 <= len(entries) <= MAX_ENTRIES:
        raise ValueError("ZIP entry count outside budget")
    explicit = set()
    nodes = {}
    files = set()
    total = 0
    for entry in entries:
        name = entry.orig_filename
        directory = entry.is_dir()
        path = name[:-1] if directory else name
        parts = path.split("/")
        if (len(path) > 1024 or any(
                not p or p in (".", "..") or p[-1] in ". "
                or len(p) > 255 or any(ord(c) < 32 or c in '\\:*?"<>|' for c in p)
                or DEVICE.fullmatch(p.split(".")[0].rstrip(" "))
                for p in parts)):
            raise ValueError("Unsafe Windows ZIP path")
        mode = stat.S_IFMT(entry.external_attr >> 16)
        if mode not in (0, stat.S_IFDIR if directory else stat.S_IFREG):
            raise ValueError("Unsupported ZIP entry type")
        if entry.flag_bits & 1 or entry.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
            raise ValueError("Unsupported ZIP compression or encryption")
        key = path.casefold()
        if key in explicit:
            raise ValueError("Duplicate ZIP path")
        explicit.add(key)
        for i in range(1, len(parts) + 1):
            prefix = "/".join(parts[:i])
            kind = "directory" if i < len(parts) or directory else "file"
            folded = prefix.casefold()
            prior = nodes.setdefault(folded, (prefix, kind))
            if prior != (prefix, kind):
                raise ValueError("Conflicting Windows ZIP path")
        total += entry.file_size
        if total > MAX_EXPANDED or (directory and entry.file_size):
            raise ValueError("ZIP expanded size outside budget")
        if not directory:
            files.add(path)
    if not REQUIRED.issubset(files) or not any(p.startswith("assets/ui/") for p in files):
        raise ValueError("Required distribution files missing")
    return len(entries), total


def verify(manifest_path, zip_path, *, commit, version, issuer="", api=""):
    if not re.fullmatch(r"[a-f0-9]{40}", commit) or not re.fullmatch(r"\d+\.\d+\.\d+", version, re.ASCII):
        raise ValueError("Expected full commit and numeric release version")
    if bool(issuer) != bool(api) or any(v and not v.startswith("https://") for v in (issuer, api)):
        raise ValueError("Expected both trusted HTTPS origins or neither")
    with manifest_path.open("rb") as source:
        raw = source.read(65537)
    if len(raw) > 65536:
        raise ValueError("Manifest exceeds budget")
    m = json.loads(raw.decode("utf-8-sig"), object_pairs_hook=unique_object)
    if not isinstance(m, dict) or set(m) != FIELDS:
        raise ValueError("Unknown manifest structure")
    if (type(m["formatVersion"]) is not int or m["formatVersion"] != 1
            or m["version"] != version or m["commit"] != commit
            or m["issuer"] != issuer or m["apiOrigin"] != api
            or m["platform"] != "windows-x64" or m["file"] != NAME
            or zip_path.name != NAME or type(m["bytes"]) is not int
            or not 1 <= m["bytes"] <= MAX_ZIP
            or not isinstance(m["sha256"], str)
            or not re.fullmatch(r"[a-f0-9]{64}", m["sha256"])):
        raise ValueError("Unexpected release identity")
    # Hash and inspect the same opened file. The operator must keep the
    # candidate directory private and immutable throughout verification.
    with zip_path.open("rb") as source:
        digest = hashlib.sha256()
        total = 0
        while chunk := source.read(1024 * 1024):
            total += len(chunk)
            if total > m["bytes"]:
                raise ValueError("ZIP length mismatch")
            digest.update(chunk)
        if total != m["bytes"] or digest.hexdigest() != m["sha256"]:
            raise ValueError("ZIP digest or length mismatch")
        with zipfile.ZipFile(source) as archive:
            count, expanded = zip_layout(archive)
    return {"version": version, "commit": commit, "sha256": m["sha256"],
            "bytes": total, "entries": count, "expandedBytes": expanded}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("zip", type=Path)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--version", required=True)
    origins = parser.add_mutually_exclusive_group(required=True)
    origins.add_argument("--offline", action="store_true")
    origins.add_argument("--issuer")
    parser.add_argument("--api", default="")
    args = parser.parse_args()
    if args.offline and args.api or not args.offline and not args.api:
        parser.error("Choose --offline or both --issuer and --api")
    try:
        result = verify(args.manifest, args.zip, commit=args.commit,
                        version=args.version, issuer=args.issuer or "", api=args.api)
    except (OSError, ValueError, zipfile.BadZipFile) as exc:
        parser.exit(1, f"Candidate rejected: {exc}\n")
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
