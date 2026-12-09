#!/usr/bin/env python3
"""XST rule checks on a Verilog file (the rules from the GPU project's notes):
  R1  a name is declared before its first use in a module
  R9  every input port of an instance is connected
  IX  no signal arithmetic in a bit index, part select or shift amount (a for-loop's own
      variable is allowed: the loop is unrolled, as tex.v's ed[e] <= ed[e-1])
Usage: xst_check.py FILE.v [MORE.v ...]   (extra files: modules instanced but not checked)"""
import re, sys

KEYWORDS = set("""module endmodule input output inout wire reg integer genvar parameter localparam function
endfunction task endtask begin end if else case casez casex endcase default always initial assign posedge
negedge or and not for generate endgenerate signed unsigned while repeat forever""".split())
DECL = re.compile(r"\b(input|output|inout|wire|reg|integer|genvar|parameter|localparam)\b([^;()]*?)"
                  r"(?=;|\)|$)", re.S)

def strip(s):
    s = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), s, flags=re.S)
    s = re.sub(r"//[^\n]*", "", s)
    return re.sub(r'"[^"\n]*"', '""', s)

def modules(text):
    for m in re.finditer(r"\bmodule\s+(\w+)(.*?)\bendmodule\b", text, re.S):
        yield m.group(1), m.group(2), text.count("\n", 0, m.start(2)) + 1

def declared(body, line0):
    """name -> line of its first declaration"""
    out = {}
    for m in DECL.finditer(body):
        ln = line0 + body.count("\n", 0, m.start())
        seg = re.sub(r"\[[^\]]*\]", " ", m.group(2))               # ranges
        seg = re.sub(r"=\s*[^,]*", " ", seg)                        # initial values
        for name in re.findall(r"\b([A-Za-z_]\w*)\b", seg):
            if name not in KEYWORDS and name not in out:
                out[name] = ln
    for m in re.finditer(r"\bfunction\s+(?:signed\s+)?(?:\[[^\]]*\]\s*)?(\w+)", body):
        out.setdefault(m.group(1), line0 + body.count("\n", 0, m.start()))
    return out

def ports(body):
    hdr = body.split(";", 1)[0] if body.lstrip().startswith("(") or body.lstrip().startswith("#") else ""
    ins = set()
    for m in re.finditer(r"\binput\s+(?:wire\s+)?(?:signed\s+)?(?:\[[^\]]*\]\s*)?([^;]*?)(?=\binput\b|\boutput\b|\binout\b|\)\s*;|$)",
                         body.split(");", 1)[0], re.S):
        ins |= set(n for n in re.findall(r"\b([A-Za-z_]\w*)\b", re.sub(r"\[[^\]]*\]", "", m.group(1)))
                   if n not in KEYWORDS)
    return ins

def main(files):
    texts = [strip(open(f).read()) for f in files]
    mods = {}
    for t in texts:
        for name, body, l0 in modules(t):
            mods[name] = ports(body)
    n_bad = 0
    for name, body, l0 in modules(texts[0]):
        decl = declared(body, l0)
        # R1
        seen = set()
        for i, line in enumerate(body.split("\n")):
            ln = l0 + i
            for m in re.finditer(r"(?<![.\w$`'])([A-Za-z_]\w*)\b", line):
                w = m.group(1)
                if w in decl and ln < decl[w] and (name, w) not in seen and w not in mods:
                    seen.add((name, w)); n_bad += 1
                    print(f"R1 {name}: '{w}' used on line {ln}, declared on line {decl[w]}")
        # R9
        for m in re.finditer(r"\b(\w+)\s*(?:#\s*\((?:[^()]|\([^()]*\))*\))?\s*(\w+)\s*\(((?:[^;])*?)\)\s*;", body, re.S):
            mod, inst, conns = m.group(1), m.group(2), m.group(3)
            if mod not in mods or mod in KEYWORDS:
                continue
            got = set(re.findall(r"\.(\w+)\s*\(", conns))
            miss = sorted(mods[mod] - got)
            if miss:
                n_bad += 1
                print(f"R9 {name}.{inst} ({mod}): inputs not connected: {', '.join(miss)}")
        # IX: an index or shift amount with a non-constant name and an operator
        hdr = re.match(r"\s*#\s*\(((?:[^()]|\([^()]*\))*)\)", body)
        consts = set(re.findall(r"(\w+)\s*=", hdr.group(1))) if hdr else set()
        for pm in re.finditer(r"\b(?:parameter|localparam)\b([^;]*);", body):
            consts |= set(re.findall(r"(\w+)\s*=", pm.group(1)))
        for i, line in enumerate(body.split("\n")):
            if re.search(r"\b(reg|wire|input|output|inout|localparam|parameter|integer)\b", line):
                continue
            for m in re.finditer(r"(\w+)\s*\[([^\[\]]+)\]", line):
                idx = m.group(2)
                if re.search(r"[-+*/]", idx) and not re.search(r"\+:|-:", idx):
                    loopv = set(re.findall(r"\bfor\s*\(\s*(\w+)\s*=", line))   # unrolled: a[i] <= a[i - 1] (tex.v)
                    names = [n for n in re.findall(r"\b([A-Za-z_]\w*)\b", idx) if n not in consts | loopv]
                    if names and m.group(1) not in mods:
                        n_bad += 1
                        print(f"IX {name} line {l0 + i}: {m.group(0).strip()}")
            for m in re.finditer(r"(<<<|>>>|<<|>>)\s*(\(?[A-Za-z_][\w\s+\-*]*\)?)", line):
                amt = re.findall(r"\b([A-Za-z_]\w*)\b", m.group(2))
                if [a for a in amt if a not in consts]:
                    n_bad += 1
                    print(f"IX {name} line {l0 + i}: shift by {m.group(2).strip()}")
    print(f"{files[0]}: {n_bad} findings")
    return n_bad

if __name__ == "__main__":
    sys.exit(1 if main(sys.argv[1:]) else 0)
