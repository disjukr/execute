# SPDX-License-Identifier: MIT
"""Compile the selected methods in a separate local Unity Mono domain without invoking them."""
import ctypes as c
from hashlib import sha256
import json
from pathlib import Path
import sys

root = Path(sys.argv[1]).resolve()
out = Path(sys.argv[2])
managed = root / "Helltaker_Data/Managed"
runtime = root / "MonoBleedingEdge"
dll = runtime / "EmbedRuntime/mono-2.0-bdwgc.dll"
game = managed / "Assembly-CSharp.dll"
for path, expected in [(dll, "19a159c66eb0c922be252bb5ad533ad9fe86bd558a127bff8f0f4f2c735dc474"),
                       (game, "6dfc16d231672f461c86df3c5861c1bff7e1e3580293510ce8220fb07b88d439")]:
    if sha256(path.read_bytes()).hexdigest() != expected:
        raise ValueError(f"Review method tokens and runtime for {path}")

mono = c.CDLL(str(dll))
P, S, I = c.c_void_p, c.c_char_p, c.c_int

def api(name, result, *args):
    fn = getattr(mono, "mono_" + name)
    fn.restype, fn.argtypes = result, args
    return fn

def checked(value):
    if not value:
        raise RuntimeError("Mono metadata or JIT code unavailable")
    return value

api("set_dirs", None, S, S)(bytes(managed), bytes(runtime / "etc"))
api("set_assemblies_path", None, S)(bytes(managed))
domain = checked(api("jit_init_version", P, S, S)(b"comparison", b"v4.0.30319"))
assembly = checked(api("domain_assembly_open", P, P, S)(domain, bytes(game)))
image = checked(api("assembly_get_image", P, P)(assembly))
rows = []
for index in [0x70, 0x72, 0x73, 0x75, 0x76, 0x7e, 0xa8, 0x149, 0x50, 0x42, 0x43, 0x7d, 0x6e, 0x13d, 0x143, 0x113]:
    token = 0x06000000 + index
    method = checked(api("get_method", P, P, I, P)(image, token, None))
    name = {0x50:"MenuAwake", 0x42:"GoalStart", 0x43:"GoalUpdate", 0x7d:"DialogueRestart",
            0x6e:"PlayerStart", 0x13d:"Starter", 0x143:"GameOver", 0x113:"Dialogue"}.get(
                index, api("method_get_name", S, P)(method).decode())
    code = checked(api("compile_method", P, P)(method))
    info = checked(api("jit_info_table_find", P, P, P)(domain, code))
    base = checked(api("jit_info_get_code_start", P, P)(info))
    size = checked(api("jit_info_get_code_size", I, P)(info))
    if base != code or not 0 < size < 65536:
        raise ValueError(name)
    rows.append(dict(token=f"{token:08x}", name=name, base=str(base), code=c.string_at(base, size).hex()))
    print(name, size, flush=True)

# Print instruction boundaries for the local comparison, including the return
# continuation of every call. No native code from the application is invoked.
sys.path.insert(0, str(Path("build/tm-inspect-env").resolve()))
import capstone as cs
pe = Path(sys.argv[3]).read_bytes()
if sha256(pe).hexdigest() != "0e29eee35d4bdd63402949dd34402f67d160b60aadc36dc8cd969a75020b08bc":
    raise ValueError("Unexpected TrackMania build")
for name, start, end in [("afterContactsHeader", 0x84c269, 0x84c27c),
                         ("afterContactsEntry", 0x84c2a4, 0x84c2b7),
                         ("takeVectors", 0x852980, 0x8529e9)]:
    rows.append(dict(name=name, base=str(start), code=pe[start-0x400000:end-0x400000].hex()))
for row in rows:
    base = int(row["base"])
    code = bytes.fromhex(row["code"])
    decoder = cs.Cs(cs.CS_ARCH_X86, cs.CS_MODE_64 if "token" in row else cs.CS_MODE_32)
    decoder.detail = True
    entries, listing, todo = {base}, {}, [base]
    if row["name"] in ("MoveNext", "GameOver", "Dialogue"):
        count = 7 if row["name"] == "Dialogue" else 3
        switch = code.index(bytes([0x83, 0xf8, count, 0x73, 0x1c]), 0, 80)
        marker = code.index(bytes.fromhex("48 b8"), switch, switch+24)
        if row["name"] == "MoveNext":
            if code[0x2e8:0x2eb] != bytes.fromhex("41 ff d3"):
                raise ValueError("Review exception helper and trailing constant pool")
            code = code[:0x2eb]
            row["code"] = code.hex()
        table = int.from_bytes(code[marker+2:marker+10], "little")
        if not base <= table < base+len(code)+4096:
            raise ValueError("Unexpected table location")
        for target in (c.c_uint64 * count).from_address(table):
            if not base <= target < base+len(code):
                raise ValueError("Unexpected continuation")
            todo.append(target)
            entries.add(target)
    while todo:
        pc = todo.pop()
        while base <= pc < base+len(code) and pc not in listing:
            ins = next(decoder.disasm(code[pc-base:], pc, count=1), None)
            if ins is None:
                raise ValueError((row["name"], pc-base, code[pc-base:pc-base+16].hex(), list(listing.values())[-4:]))
            listing[pc] = f"{pc:x}  {ins.mnemonic} {ins.op_str}"
            pc += ins.size
            if ins.group(cs.CS_GRP_JUMP):
                if ins.operands[0].type == cs.CS_OP_IMM:
                    target = ins.operands[0].imm
                    entries.add(target)
                    todo.append(target)
                if ins.mnemonic == "jmp":
                    break
            if ins.group(cs.CS_GRP_CALL) or ins.group(cs.CS_GRP_JUMP):
                entries.add(pc)
            if ins.group(cs.CS_GRP_RET) or ins.mnemonic in ("ud2", "int3"):
                break
    row["entries"] = list(map(str, sorted(entries & listing.keys())))
    row["listing"] = [listing[p] for p in sorted(listing)]
out.write_text(json.dumps(rows), encoding="utf8")
api("jit_cleanup", None, P)(domain)
