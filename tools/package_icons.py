"""Attach the UI's content-addressed PNGs to the official ELF build directory."""
import argparse
import hashlib
import json
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("package", type=Path)
package = parser.parse_args().package
app = Path(__file__).resolve().parents[1] / "app"
manifest_file = package / "manifest.json"
manifest = json.loads(manifest_file.read_text())
if manifest["app_id"] != "bigwm_smart_home":
    raise SystemExit("Expected the BigWM Smart Home build directory")
assets = package / "assets"
assets.mkdir(exist_ok=True)
header = (app / "icons.h").read_text()
entries = []
for source in sorted((app / "icons").glob("*.png")):
    data = source.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    if f'#define ICON_{source.stem.upper()} "app.{digest}"' not in header.splitlines():
        raise SystemExit(f"Icon ID mismatch for {source.name}")
    (assets / f"{digest}.png").write_bytes(data)
    entries.append({"sha256": digest})
if len(entries) != header.count("#define ICON_"):
    raise SystemExit("Missing icon file")
manifest["assets"] = entries
manifest_file.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
