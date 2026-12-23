"""Writes recomplauncher.json with start.program narrowed to what one package holds.

    python3 packaging/set-program.py SOURCE.json OUT.json PROGRAM [PROGRAM ...]
"""
import json
import sys

data = json.load(open(sys.argv[1], encoding="utf-8"))
data["start"]["program"] = sys.argv[3:]
with open(sys.argv[2], "w", encoding="utf-8", newline="\n") as f:
    f.write(json.dumps(data, indent=2, ensure_ascii=False) + "\n")
