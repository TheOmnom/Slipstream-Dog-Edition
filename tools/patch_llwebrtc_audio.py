import os
import re
import shutil
import sys

DEFAULT_DLL_PATH = r"C:\Users\irule\AppData\Local\Programs\Slipstream\llwebrtc.dll"

# Matches:
#   mov dword ptr [rsp + disp], 0x10       (cbSize = 16)
#   mov dword ptr [rsp + disp + 8], 0x03   (eCategory = AudioCategory_Communications)
#   mov rax, [rcx]
#   mov rax, [rax + 0x80]                  (IAudioClient2::SetClientProperties)
PATTERN = re.compile(
    rb"\xc7\x44\x24(.)\x10\x00\x00\x00"
    rb"\xc7\x44\x24(.)\x03\x00\x00\x00"
    rb"\x48\x8b\x01\x48\x8b\x80\x80\x00\x00\x00",
    re.DOTALL,
)

ALREADY_PATCHED = re.compile(
    rb"\xc7\x44\x24(.)\x10\x00\x00\x00"
    rb"\xc7\x44\x24(.)\x0b\x00\x00\x00"
    rb"\x48\x8b\x01\x48\x8b\x80\x80\x00\x00\x00",
    re.DOTALL,
)


def patch_dll(dll_path: str) -> int:
    if not os.path.exists(dll_path):
        print(f"ERROR: {dll_path} not found.")
        return 1

    with open(dll_path, "rb") as f:
        data = bytearray(f.read())

    matches = list(PATTERN.finditer(data))
    if not matches:
        patched = list(ALREADY_PATCHED.finditer(data))
        if patched:
            offsets = [hex(m.start() + 12) for m in patched]
            print(f"{dll_path} is ALREADY patched ({len(patched)} sites @ {offsets}).")
            return 0
        print(f"WARNING: No matching AudioClientProperties pattern found in {dll_path}.")
        return 2

    bak_path = dll_path + ".bak_orig"
    shutil.copy2(dll_path, bak_path)
    print(f"Backed up unpatched DLL to {bak_path}")

    for m in matches:
        cat_offset = m.start() + 12  # offset of 0x03 immediate byte
        disp_cbsize = m.group(1)[0]
        disp_ecat = m.group(2)[0]
        print(
            f"Patching eCategory @ 0x{cat_offset:X} (disp 0x{disp_cbsize:02X}/0x{disp_ecat:02X}): "
            f"0x03 (AudioCategory_Communications) -> 0x0B (AudioCategory_Media)"
        )
        data[cat_offset] = 0x0B

    with open(dll_path, "wb") as f:
        f.write(data)

    print(f"Successfully patched {len(matches)} site(s) in {dll_path}.")
    return 0


if __name__ == "__main__":
    target = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_DLL_PATH
    sys.exit(patch_dll(target))
