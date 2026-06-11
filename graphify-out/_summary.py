import json
from pathlib import Path
d = json.loads(Path("graphify-out/.graphify_detect.json").read_text(encoding="utf-8"))
print("total_files", d.get("total_files"))
print("total_words", d.get("total_words"))
print("skipped_sensitive", len(d.get("skipped_sensitive", [])))
files = d.get("files", {})
for k, v in files.items():
    print("CAT", k, len(v))
print("scan_root", d.get("scan_root"))
