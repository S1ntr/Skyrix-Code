"""Export / import Qt .ts messages for translation.

export <ts> <outdir> <chunks>: writes chunk_N.json = [{"id", "context", "source", "comment", "plural"}]
import <ts> <dir>: reads cs_*.json = {"id": "translation" | ["one", "few", "many"] | null}
"""
import glob
import json
import os
import sys
import xml.etree.ElementTree as ET


def messages(root):
    for ctx in root.iter("context"):
        name = ctx.findtext("name")
        for i, m in enumerate(ctx.iter("message")):
            yield name, i, m


def export(ts, outdir, chunks):
    root = ET.parse(ts).getroot()
    items = []
    for name, i, m in messages(root):
        items.append({
            "id": f"{name}#{i}",
            "context": name,
            "source": m.findtext("source"),
            "comment": (m.findtext("comment") or "") + (m.findtext("extracomment") or ""),
            "plural": m.get("numerus") == "yes",
        })
    n = len(items)
    size = (n + chunks - 1) // chunks
    os.makedirs(outdir, exist_ok=True)
    for c in range(chunks):
        part = items[c * size:(c + 1) * size]
        with open(os.path.join(outdir, f"chunk_{c + 1}.json"), "w", encoding="utf-8") as f:
            json.dump(part, f, ensure_ascii=False, indent=1)
    print(n, "messages,", sum(1 for x in items if x["plural"]), "plural")


def do_import(ts, indir):
    # Translations are keyed by (context, source): the ids of the export may be stale.
    ids = {}
    for p in sorted(glob.glob(os.path.join(indir, "chunk_*.json"))):
        with open(p, encoding="utf-8") as f:
            for x in json.load(f):
                ids[x["id"]] = (x["context"], x["source"], x.get("comment", ""))
    tr = {}
    for p in sorted(glob.glob(os.path.join(indir, "cs_*.json"))):
        with open(p, encoding="utf-8") as f:
            for k, v in json.load(f).items():
                if k in ids:
                    tr[ids[k]] = v
    tree = ET.parse(ts)
    root = tree.getroot()
    done = missing = kept = 0
    for name, i, m in messages(root):
        # The same text with its disambiguation, else without it.
        source = m.findtext("source")
        key = (name, source, m.findtext("comment") or "")
        if key not in tr:
            key = (name, source, "")
        t = m.find("translation")
        if t is None:
            t = ET.SubElement(m, "translation")
        for child in list(t):
            t.remove(child)
        t.text = None
        value = tr.get(key, "MISSING")
        if value == "MISSING":
            missing += 1
            t.set("type", "unfinished")
            continue
        if value is None:  # deliberately English (text for the model)
            kept += 1
            t.set("type", "unfinished")
            continue
        if m.get("numerus") == "yes":
            forms = value if isinstance(value, list) else [value] * 3
            for form in forms:
                ET.SubElement(t, "numerusform").text = form
        else:
            t.text = value if isinstance(value, str) else value[0]
        t.attrib.pop("type", None)
        done += 1
    tree.write(ts, encoding="utf-8", xml_declaration=True)
    with open(ts, encoding="utf-8") as f:
        text = f.read()
    text = text.replace("<?xml version='1.0' encoding='utf-8'?>",
                        '<?xml version="1.0" encoding="utf-8"?>\n<!DOCTYPE TS>')
    with open(ts, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("translated", done, "kept English", kept, "missing", missing)


if __name__ == "__main__":
    if sys.argv[1] == "export":
        export(sys.argv[2], sys.argv[3], int(sys.argv[4]))
    else:
        do_import(sys.argv[2], sys.argv[3])
