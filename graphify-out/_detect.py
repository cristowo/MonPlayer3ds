import json
from graphify.detect import detect
from pathlib import Path
result = detect(Path('.'))
Path("graphify-out/.graphify_detect.json").write_text(json.dumps(result, ensure_ascii=False), encoding="utf-8")

d = result
print("total_files", d.get("total_files"))
print("total_words", d.get("total_words"))
print("skipped_sensitive", len(d.get("skipped_sensitive", [])))
files = d.get("files", {})
for k, v in files.items():
    print("CAT", k, len(v))
print("scan_root", d.get("scan_root"))
