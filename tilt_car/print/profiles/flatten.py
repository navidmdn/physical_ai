"""Resolve Bambu Studio profile inheritance into one flat JSON (the CLI doesn't follow `inherits`)."""
import json, os, sys
SYS = os.path.expanduser("~/Library/Application Support/BambuStudio/system/BBL")

def load_chain(kind, data):
    chain = [data]
    name = data.get("inherits")
    while name:
        d = json.load(open(os.path.join(SYS, kind, name + ".json")))
        chain.append(d)
        name = d.get("inherits")
    merged = {}
    for d in reversed(chain):
        merged.update(d)
    merged.pop("inherits", None)
    merged["name"] = data["name"]
    merged["from"] = data.get("from", "system")
    return merged

if __name__ == "__main__":
    kind, src, dst = sys.argv[1:4]           # kind = machine | process | filament
    data = json.load(open(src)) if os.path.exists(src) else json.load(open(os.path.join(SYS, kind, src + ".json")))
    json.dump(load_chain(kind, data), open(dst, "w"), indent=2)
    print("wrote", dst)
