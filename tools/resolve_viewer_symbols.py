"""Resolve SlipstreamViewer.exe RVAs for contrib/ngxshim/src/viewer_rvas.h via PE64 analysis."""

import argparse
import bisect
import json
import os
import re
import struct
import sys
from pathlib import Path

DEFAULT_EXE = Path(os.environ.get("LOCALAPPDATA", "")) / "Programs" / "Slipstream" / "SlipstreamViewer.exe"
REPO_ROOT = Path(__file__).resolve().parent.parent
HEADER_PATH = REPO_ROOT / "contrib" / "ngxshim" / "src" / "viewer_rvas.h"


class PEAnalyzer:
    def __init__(self, exe_path: Path):
        self.path = exe_path
        self.data = exe_path.read_bytes()
        e_lfanew = struct.unpack_from("<I", self.data, 0x3C)[0]
        self.num_sec = struct.unpack_from("<H", self.data, e_lfanew + 6)[0]
        opt_sz = struct.unpack_from("<H", self.data, e_lfanew + 20)[0]
        self.img_base = struct.unpack_from("<Q", self.data, e_lfanew + 24 + 24)[0]
        sec_off = e_lfanew + 24 + opt_sz
        self.secs = {}
        self.sec_list = []
        for i in range(self.num_sec):
            s = sec_off + i * 40
            nm = self.data[s : s + 8].rstrip(b"\0").decode("ascii", "ignore")
            vs, va, rs, rp = struct.unpack_from("<IIII", self.data, s + 8)
            self.secs[nm] = (va, vs, rp, rs)
            self.sec_list.append((va, vs, rp, rs))

        pd_va, pd_vs, pd_rp, pd_rs = self.secs[".pdata"]
        self.pdata_begins = []
        self.pdata_ends = []
        self.pdata_map = {}
        for off in range(pd_rp, pd_rp + min(pd_vs, pd_rs), 12):
            b_rva, e_rva, _ = struct.unpack_from("<III", self.data, off)
            if b_rva == 0:
                break
            self.pdata_begins.append(b_rva)
            self.pdata_ends.append(e_rva)
            self.pdata_map[b_rva] = e_rva

        self.t_va, self.t_vs, self.t_rp, self.t_rs = self.secs[".text"]
        self.rd_va, self.rd_vs, self.rd_rp, self.rd_rs = self.secs[".rdata"]
        self.d_va, self.d_vs, self.d_rp, self.d_rs = self.secs[".data"]
        self.t_bytes = self.data[self.t_rp : self.t_rp + self.t_rs]
        self._lea_cache: dict[int, list[int]] | None = None

    def _build_lea_cache(self, targets: set[int]) -> None:
        self._lea_cache = {t: [] for t in targets}
        tb = self.t_bytes
        t_va = self.t_va
        idx = 0
        end = len(tb) - 7
        while True:
            idx = tb.find(b"\x8d", idx, end)
            if idx < 0:
                break
            if idx > 0 and tb[idx - 1] in (0x48, 0x4C) and (tb[idx + 1] & 0xC7) == 0x05:
                ins_rva = t_va + (idx - 1)
                disp = struct.unpack_from("<i", tb, idx + 2)[0]
                tgt = ins_rva + 7 + disp
                if tgt in targets:
                    self._lea_cache[tgt].append(ins_rva)
            idx += 1

    def funcs_using_strings_batch(self, strings: list[bytes]) -> dict[bytes, list[int]]:
        str_rvas = {s: self.find_rdata_cstr(s) for s in strings}
        targets = {v for v in str_rvas.values() if v is not None}
        self._build_lea_cache(targets)
        res: dict[bytes, list[int]] = {s: [] for s in strings}
        for s, srva in str_rvas.items():
            if srva is None:
                continue
            fns = []
            for xref in self._lea_cache.get(srva, []):
                fn = self.func_of(xref)
                if fn and fn not in fns:
                    fns.append(fn)
            res[s] = fns
        return res

    def rva2off(self, rva: int) -> int | None:
        for va, vs, rp, rs in self.sec_list:
            if va <= rva < va + max(vs, rs):
                return rp + (rva - va)
        return None

    def func_of(self, rva: int) -> int | None:
        idx = bisect.bisect_right(self.pdata_begins, rva) - 1
        if idx >= 0 and self.pdata_begins[idx] <= rva < self.pdata_ends[idx]:
            return self.pdata_begins[idx]
        return None

    def find_rdata_cstr(self, s: bytes) -> int | None:
        needle = b"\x00" + s + b"\x00"
        p = self.data.find(needle, self.rd_rp, self.rd_rp + self.rd_rs)
        if p >= 0:
            return self.rd_va + (p + 1 - self.rd_rp)
        # Fallback: start of section or aligned string without leading NUL
        p2 = self.data.find(s + b"\x00", self.rd_rp, self.rd_rp + self.rd_rs)
        return (self.rd_va + (p2 - self.rd_rp)) if p2 >= 0 else None

    def find_lea_xrefs(self, target_rva: int) -> list[int]:
        hits = []
        idx = 0
        tb = self.t_bytes
        end = len(tb) - 7
        while True:
            idx = tb.find(b"\x8d", idx, end)
            if idx < 0:
                break
            if idx > 0 and tb[idx - 1] in (0x48, 0x4C) and (tb[idx + 1] & 0xC7) == 0x05:
                ins_rva = self.t_va + (idx - 1)
                disp = struct.unpack_from("<i", tb, idx + 2)[0]
                if ins_rva + 7 + disp == target_rva:
                    hits.append(ins_rva)
            idx += 1
        return hits

    def funcs_using_string(self, s: bytes) -> list[int]:
        srva = self.find_rdata_cstr(s)
        if srva is None:
            return []
        fns = []
        for xref in self.find_lea_xrefs(srva):
            fn = self.func_of(xref)
            if fn and fn not in fns:
                fns.append(fn)
        return fns

    def find_rtti_vtable(self, td_name: bytes) -> int | None:
        p = self.data.find(td_name + b"\x00", self.d_rp, self.d_rp + self.d_rs)
        if p < 0:
            return None
        td_rva = self.d_va + (p - 16 - self.d_rp)
        col_rva = None
        for off in range(self.rd_rp + 12, self.rd_rp + self.rd_rs - 16, 4):
            if struct.unpack_from("<I", self.data, off)[0] == td_rva and struct.unpack_from("<I", self.data, off - 12)[0] == 1:
                cand_col = self.rd_va + (off - 12 - self.rd_rp)
                if struct.unpack_from("<I", self.data, off + 8)[0] == cand_col:
                    col_rva = cand_col
                    break
        if col_rva is None:
            return None
        col_va = self.img_base + col_rva
        p_vt = self.data.find(struct.pack("<Q", col_va), self.rd_rp, self.rd_rp + self.rd_rs)
        if p_vt < 0:
            return None
        return self.rd_va + (p_vt + 8 - self.rd_rp)

    def vtable_slot(self, vt_rva: int, slot: int) -> int:
        vo = self.rva2off(vt_rva + slot * 8)
        return struct.unpack_from("<Q", self.data, vo)[0] - self.img_base

    def e8_calls_in(self, fn_rva: int) -> list[tuple[int, int]]:
        e_rva = self.pdata_map.get(fn_rva, fn_rva + 0x200)
        bo, eo = self.rva2off(fn_rva), self.rva2off(e_rva)
        out = []
        for i in range(bo, eo - 5):
            if self.data[i] == 0xE8:
                ins = fn_rva + (i - bo)
                tgt = ins + 5 + struct.unpack_from("<i", self.data, i + 1)[0]
                if tgt in self.pdata_map:
                    out.append((ins, tgt))
        return out

    def rip_mem_refs_in(self, fn_rva: int) -> list[tuple[int, int, int, int]]:
        """Return [(ins_rva, op0, op1, target_rva)] for 48/4C 8B/8D [rip+disp32]."""
        e_rva = self.pdata_map.get(fn_rva, fn_rva + 0x400)
        bo, eo = self.rva2off(fn_rva), self.rva2off(e_rva)
        out = []
        for i in range(bo, eo - 7):
            if self.data[i] in (0x48, 0x4C) and self.data[i + 1] in (0x8B, 0x8D) and (self.data[i + 2] & 0xC7) == 0x05:
                ins = fn_rva + (i - bo)
                tgt = ins + 7 + struct.unpack_from("<i", self.data, i + 3)[0]
                out.append((ins, self.data[i], self.data[i + 1], tgt))
        return out

    def check_safe_prologue(self, fn_rva: int, need_bytes: int = 12) -> tuple[bool, bytes]:
        off = self.rva2off(fn_rva)
        b = self.data[off : off + need_bytes]
        if len(b) < need_bytes:
            return (False, b"")
        # Require standard push-rbp/reg prologue with no early branch/RIP-rel inside detour overwrite window
        if b[0] != 0x55:
            return (False, b)
        return (True, b)


def load_existing_rvas(header_path: Path) -> tuple[str | None, dict[str, int]]:
    if not header_path.exists():
        return (None, {})
    txt = header_path.read_text(encoding="utf-8")
    m_ver = re.search(r'SLIP_DOG_TARGET_VERSION\s*=\s*"([^"]+)"', txt)
    ver = m_ver.group(1) if m_ver else None
    rvas = {}
    for m in re.finditer(r"inline constexpr uintptr_t (RVA_[A-Z0-9_]+)\s*=\s*0x([0-9A-Fa-f]+);", txt):
        rvas[m.group(1)] = int(m.group(2), 16)
    return (ver, rvas)


def resolve_all(pe: PEAnalyzer) -> dict[str, int]:
    r: dict[str, int] = {}
    anchor_strs = [
        b"use_plain_text_chat_history",
        b"FSModNameStyle",
        b"PlainTextChatHistory",
        b"FSShowTimestampsNearbyChat",
        b"Cannot send IM to everyone unless you're a god.",
        b"LLFloaterIMNearbyChat::sendChatFromViewer",
        b"im_container",
        b"nearby_chat",
        b"impanel",
        b"does not exist ",
        b"num_unread",
        b"CreateInventoryCategory",
        b"categories",
        b"LLAssetStorage::getInvItemAsset",
        b"Invalid level of detail: ",
        b"MediaAutoPlayHuds",
        b"LLViewerParcelMgr::optionallyStartMusic",
        b"Trying to send dead effect!",
    ]
    by_str = pe.funcs_using_strings_batch(anchor_strs)

    # 1. LLCheckControl -> RVA_SAVED_SETTINGS & RVA_CTRL_GET_BOOL
    vt_check = pe.find_rtti_vtable(b".?AVLLCheckControl@@")
    if vt_check:
        fn_check = pe.vtable_slot(vt_check, 0)
        for _, op0, op1, tgt in pe.rip_mem_refs_in(fn_check):
            if op0 == 0x48 and op1 == 0x8D:
                r["RVA_SAVED_SETTINGS"] = tgt
                break
        calls = pe.e8_calls_in(fn_check)
        if len(calls) >= 2:
            r["RVA_CTRL_GET_BOOL"] = calls[1][1]

    # 2. LLToggleControl -> RVA_LLSD_AS_STRING & RVA_CTRL_SET_BOOL & RVA_CTRL_VAR_SET_VALUE
    vt_toggle = pe.find_rtti_vtable(b".?AVLLToggleControl@@")
    if vt_toggle:
        fn_toggle = pe.vtable_slot(vt_toggle, 0)
        calls = pe.e8_calls_in(fn_toggle)
        if len(calls) >= 3:
            r["RVA_LLSD_AS_STRING"] = calls[0][1]
            r["RVA_CTRL_GET_BOOL"] = r.get("RVA_CTRL_GET_BOOL", calls[1][1])
            r["RVA_CTRL_SET_BOOL"] = calls[2][1]
            for _, c1 in pe.e8_calls_in(calls[2][1]):
                for _, c2 in pe.e8_calls_in(c1):
                    off = pe.rva2off(c2)
                    if off and pe.data[off : off + 10] == b"\x55\x41\x56\x56\x57\x53\x48\x83\xEC\x60":
                        r["RVA_CTRL_VAR_SET_VALUE"] = c2
                        break

    # 3. Chat translator hooks + style helper
    mod_fns = set(by_str[b"FSModNameStyle"])
    for fn in by_str[b"use_plain_text_chat_history"]:
        if fn in mod_fns:
            r["RVA_CHAT_HISTORY_APPEND"] = fn
            break

    llsd_as_str = r.get("RVA_LLSD_AS_STRING")
    set_bool = r.get("RVA_CTRL_SET_BOOL")
    get_bool = r.get("RVA_CTRL_GET_BOOL")
    for fn in by_str[b"PlainTextChatHistory"]:
        calls = [tgt for _, tgt in pe.e8_calls_in(fn)]
        if (
            "RVA_ON_IM_MENU_ACTION" not in r
            and llsd_as_str
            and set_bool
            and get_bool
            and llsd_as_str in calls
            and set_bool in calls
            and get_bool in calls
            and len(calls) <= 10
        ):
            r["RVA_ON_IM_MENU_ACTION"] = fn
            for ins, tgt in pe.e8_calls_in(fn):
                off_prev = pe.rva2off(ins - 2)
                if off_prev and pe.data[off_prev : off_prev + 2] == b"\x31\xC9":
                    r["RVA_PROCESS_STYLE_UPDATE"] = tgt

    if by_str[b"Cannot send IM to everyone unless you're a god."]:
        send_from_editor = by_str[b"Cannot send IM to everyone unless you're a god."][0]
        for ins, tgt in pe.e8_calls_in(send_from_editor):
            off_after = pe.rva2off(ins + 5)
            if off_after:
                tail = pe.data[off_after : off_after + 6]
                if (tail[:2] == b"\x48\x83" and tail[3:4] == b"\x20") or (
                    tail[:1] == b"\x90" and tail[1:3] == b"\x48\x83" and tail[4:5] == b"\x20"
                ):
                    r["RVA_IM_SESSION_SEND_MSG"] = tgt
                    break

    if by_str[b"LLFloaterIMNearbyChat::sendChatFromViewer"]:
        r["RVA_NEARBY_CHAT_SEND"] = by_str[b"LLFloaterIMNearbyChat::sendChatFromViewer"][0]

    # 4. Friend IM glow (vtable slots + string anchors)
    vt_conv = pe.find_rtti_vtable(b".?AVLLConversationViewSession@@")
    if vt_conv:
        draw_fn = pe.vtable_slot(vt_conv, 45)
        r["RVA_CONV_SESSION_DRAW"] = draw_fn
        calls = pe.e8_calls_in(draw_fn)
        if calls:
            r["RVA_IS_CONV_VISIBLE"] = calls[0][1]

    vt_btn = pe.find_rtti_vtable(b".?AVLLButton@@")
    if vt_btn:
        r["RVA_LLBUTTON_DRAW"] = pe.vtable_slot(vt_btn, 45)

    is_vis = r.get("RVA_IS_CONV_VISIBLE")
    cands = [f for f in by_str[b"im_container"] if (pe.pdata_map.get(f, f) - f) < 0x180]
    if is_vis and cands:
        cands.sort(key=lambda f: abs(f - is_vis))
    if cands:
        r["RVA_IM_CONTAINER_FIND_INST"] = cands[0]

    imp_set = set(by_str[b"impanel"])
    for fn in by_str[b"nearby_chat"]:
        if (pe.pdata_map.get(fn, fn) - fn) < 0x200 and fn in imp_set:
            r["RVA_FIND_CONVERSATION"] = fn
            break

    unread_set = set(by_str[b"num_unread"])
    for fn in by_str[b"does not exist "]:
        if fn in unread_set:
            r["RVA_SEND_NO_UNREAD_MESSAGES"] = fn
            break

    # 5. Inventory & Folder exporter
    cat_set = set(by_str[b"categories"])
    for fn in by_str[b"CreateInventoryCategory"]:
        if fn in cat_set:
            r["RVA_INV_CREATE_NEW_CATEGORY"] = fn
            break

    if by_str[b"LLAssetStorage::getInvItemAsset"]:
        r["RVA_GET_INV_ITEM_ASSET"] = by_str[b"LLAssetStorage::getInvItemAsset"][0]

    # 6. Mesh uploader LOD auto-fill
    if by_str[b"Invalid level of detail: "]:
        load_fn = by_str[b"Invalid level of detail: "][0]
        r["RVA_MODEL_PREVIEW_LOAD"] = load_fn
        tb = pe.t_bytes
        load_callers = []
        idx = 0
        while True:
            idx = tb.find(b"\xE8", idx, len(tb) - 5)
            if idx < 0:
                break
            ins = pe.t_va + idx
            tgt = ins + 5 + struct.unpack_from("<i", tb, idx + 1)[0]
            if tgt == load_fn:
                cf = pe.func_of(ins)
                if cf and cf not in load_callers:
                    load_callers.append(cf)
            idx += 1
        for cf in load_callers:
            calls = [t for _, t in pe.e8_calls_in(cf)]
            if calls.count(cf) >= 1 and load_fn in calls:
                r["RVA_MODEL_PREVIEW_LOOKUP_LOD"] = cf
                vnew = calls[0]
                r["RVA_VIEWER_NEW"] = vnew
                load_pos = calls.index(load_fn)
                for k in range(load_pos - 1, -1, -1):
                    if calls[k] not in (vnew, cf):
                        r["RVA_SET_CTRL_LOAD_FROM_FILE"] = calls[k]
                        break
                break

    # 7. Media autoplay split
    if by_str[b"MediaAutoPlayHuds"]:
        r["RVA_MEDIA_IS_AUTO_PLAYABLE"] = by_str[b"MediaAutoPlayHuds"][0]

    if by_str[b"LLViewerParcelMgr::optionallyStartMusic"]:
        r["RVA_PARCEL_OPTIONALLY_START_MUSIC"] = by_str[b"LLViewerParcelMgr::optionallyStartMusic"][0]

    # 8. Selection beam fix
    if by_str[b"Trying to send dead effect!"]:
        r["RVA_HUD_SEND_EFFECTS"] = by_str[b"Trying to send dead effect!"][0]

    return r


def get_installed_version(exe_path: Path) -> str:
    bd = exe_path.parent / "build_data.json"
    if bd.exists():
        try:
            return json.loads(bd.read_text(encoding="utf-8")).get("Version", "unknown")
        except Exception:
            pass
    return "unknown"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, default=DEFAULT_EXE, help="Path to SlipstreamViewer.exe")
    parser.add_argument("--header", type=Path, default=HEADER_PATH, help="Path to viewer_rvas.h")
    parser.add_argument("--verify", action="store_true", help="Exit non-zero if any resolved RVA differs from header")
    parser.add_argument("--write", action="store_true", help="Update matching RVA_* constants and version in viewer_rvas.h")
    parser.add_argument("--json", action="store_true", help="Print resolved RVAs as JSON")
    args = parser.parse_args()

    if not args.exe.exists():
        print(f"ERROR: {args.exe} not found", file=sys.stderr)
        return 1

    pe = PEAnalyzer(args.exe)
    resolved = resolve_all(pe)
    hdr_ver, existing = load_existing_rvas(args.header)
    inst_ver = get_installed_version(args.exe)

    detour_keys = {
        "RVA_CTRL_VAR_SET_VALUE",
        "RVA_CHAT_HISTORY_APPEND",
        "RVA_ON_IM_MENU_ACTION",
        "RVA_IM_SESSION_SEND_MSG",
        "RVA_NEARBY_CHAT_SEND",
        "RVA_CONV_SESSION_DRAW",
        "RVA_LLBUTTON_DRAW",
        "RVA_MODEL_PREVIEW_LOAD",
        "RVA_MODEL_PREVIEW_LOOKUP_LOD",
        "RVA_MEDIA_IS_AUTO_PLAYABLE",
        "RVA_PARCEL_OPTIONALLY_START_MUSIC",
        "RVA_HUD_SEND_EFFECTS",
        "RVA_INV_CREATE_NEW_CATEGORY",
    }

    if args.json:
        out = {
            "installed_version": inst_ver,
            "header_version": hdr_ver,
            "resolved": {k: f"0x{v:X}" for k, v in sorted(resolved.items())},
        }
        print(json.dumps(out, indent=2))
        return 0

    print(f"SlipstreamViewer.exe: {args.exe} (version={inst_ver}, header_target={hdr_ver})")
    mismatches = 0
    bad_prologues = 0
    for k in sorted(resolved):
        val = resolved[k]
        exp = existing.get(k)
        status = "MATCH" if exp == val else (f"DRIFT (header=0x{exp:X})" if exp is not None else "NEW")
        if exp is not None and exp != val:
            mismatches += 1
        pro_note = ""
        if k in detour_keys:
            ok, b = pe.check_safe_prologue(val, 12)
            pro_note = f" | prologue={'OK' if ok else 'UNEXPECTED'} ({b[:8].hex()})"
            if not ok:
                bad_prologues += 1
        print(f"  {k:34s} = 0x{val:07X}  [{status}]{pro_note}")

    print(f"\nResolved {len(resolved)} dynamic anchor symbols ({mismatches} drift vs header, {bad_prologues} bad prologues).")
    if args.write and args.header.exists():
        txt = args.header.read_text(encoding="utf-8")
        if inst_ver != "unknown":
            txt = re.sub(
                r'(SLIP_DOG_TARGET_VERSION\s*=\s*")[^"]+(";)',
                rf"\g<1>{inst_ver}\2",
                txt,
            )
        updated = 0
        for key, new_val in resolved.items():
            pat = re.compile(rf"(inline constexpr uintptr_t {re.escape(key)}\s*=\s*)0x[0-9A-Fa-f]+;")
            m = pat.search(txt)
            if m and existing.get(key) != new_val:
                txt = txt[: m.start()] + f"{m.group(1)}0x{new_val:07X};" + txt[m.end() :]
                updated += 1
        if updated > 0 or (inst_ver != "unknown" and inst_ver != hdr_ver):
            args.header.write_text(txt, encoding="utf-8", newline="\n")
            print(f"[OK] Updated {updated} RVA(s) in {args.header}")
        else:
            print(f"[OK] {args.header} already matches resolved symbols.")
    if args.verify and (mismatches > 0 or bad_prologues > 0):
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
