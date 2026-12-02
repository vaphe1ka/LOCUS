"""Release manifest and Windows archive boundary, without executing binaries."""
import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import warnings
import zipfile

repo = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("verify_candidate", repo/"infra/release/verify_candidate.py")
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
commit = "a"*40
version = "1.2.3"

with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    candidate = root/module.NAME
    manifest = root/"manifest.json"

    def write(extra=(), missing=None):
        with warnings.catch_warnings():
            warnings.simplefilter("ignore", UserWarning)
            with zipfile.ZipFile(candidate, "w", compression=zipfile.ZIP_DEFLATED) as z:
                for path in sorted(module.REQUIRED | {"assets/ui/home.rml"}):
                    if path != missing:
                        z.writestr(path, b"fixture")
                for path in extra:
                    z.writestr(path, b"extra")
        data = candidate.read_bytes()
        m = dict(formatVersion=1, version=version, commit=commit, platform="windows-x64",
                 issuer="", apiOrigin="", file=module.NAME, bytes=len(data),
                 sha256=hashlib.sha256(data).hexdigest())
        manifest.write_text(json.dumps(m), encoding="utf-8")
        return m

    def verify(**overrides):
        args = dict(commit=commit, version=version)
        args.update(overrides)
        return module.verify(manifest, candidate, **args)

    def rejected(**overrides):
        try:
            verify(**overrides)
        except (ValueError, zipfile.BadZipFile):
            return
        raise AssertionError("Invalid candidate accepted")

    m = write()
    assert verify()["sha256"] == m["sha256"]
    rejected(commit="b"*40)
    rejected(version="2.0.0")
    rejected(issuer="https://identity.test/realms/locus", api="https://api.test")
    manifest.write_text(json.dumps(m)[:-1]+',"bytes":1}', encoding="utf-8")
    rejected()
    for change in ({"formatVersion":True},{"bytes":True},{"sha256":"0"*64},{"file":"../x"}):
        manifest.write_text(json.dumps(m | change), encoding="utf-8")
        rejected()
    write()
    with candidate.open("ab") as out:
        out.write(b"tampered")
    rejected()
    for extra in ("../escape", "/absolute", "C:/escape", "assets\\escape", "AUX.txt",
                  "assets/ui/home.rml", "LOCUS.EXE", "locus.exe/child", "foo.", "foo:ads",
                  "Assets/ui/other.rml"):
        write(extra=[extra])
        rejected()
    link = zipfile.ZipInfo("link")
    link.create_system = 3
    link.external_attr = 0o120777 << 16
    write(extra=[link])
    rejected()
    write(missing="locus.exe")
    rejected()
    m = write()
    m.update(issuer="https://identity.test/realms/locus",apiOrigin="https://api.test")
    manifest.write_text(json.dumps(m), encoding="utf-8")
    assert verify(issuer=m["issuer"],api=m["apiOrigin"])["commit"]==commit

print("Release candidate integrity and archive path checks passed.")
