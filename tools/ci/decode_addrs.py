"""Crash dump addresses to functions and lines, in the game's own ELF (CI: a dispatched run's decode input).

  decode_addrs.py <ELF> <addr2line> <objdump> <offset> [<offset>...]

Each offset is into segment 1 (the code) of the game's module, as a Vita crash dump gives it (vitawind seg1 +0x...).
A return address (odd: Thumb) is also looked up 2 bytes back, at the call that would return there. Each is given its
function and line (inlined callers too), then the instructions around it."""
import struct
import subprocess
import sys


def code_vaddr(elf):
    phoff, = struct.unpack_from("<I", elf, 28)
    phentsize, phnum = struct.unpack_from("<HH", elf, 42)
    for i in range(phnum):
        p_type, _, p_vaddr, _, _, _, p_flags, _ = struct.unpack_from("<8I", elf, phoff + i * phentsize)
        if p_type == 1 and p_flags & 1:
            return p_vaddr
    raise ValueError("no code segment")


def main():
    elf_path, addr2line, objdump = sys.argv[1:4]
    base = code_vaddr(open(elf_path, "rb").read())
    print(f"code segment at 0x{base:x}")
    for text in sys.argv[4:]:
        off = int(text, 16)
        at = base + (off & ~1)
        asked = [at] + ([at - 2] if off & 1 else [])
        got = subprocess.run([addr2line, "-e", elf_path, "-f", "-C", "-i", "-p"] + [hex(a) for a in asked],
                             capture_output=True, text=True).stdout.strip().splitlines()
        print(f"+0x{off:x} (0x{at:x}):")
        for line in got:
            print("    " + line)
        # (the instructions around it: 32 bytes before, 16 after; the one at the address marked)
        dis = subprocess.run([objdump, "-d", "-C", "--no-show-raw-insn", f"--start-address=0x{at - 32:x}",
                              f"--stop-address=0x{at + 16:x}", elf_path], capture_output=True, text=True).stdout
        for line in dis.splitlines():
            line = line.rstrip()
            if not line or ":" not in line or line.startswith(("Disassembly", elf_path)):
                continue
            mark = ">>" if line.strip().lower().startswith(f"{at:x}:") else "  "
            print(f"  {mark} {line.strip()}")


if __name__ == "__main__":
    main()
