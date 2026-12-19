"""Bridge the two audio-register reads and yield in both audio wait loops."""
from pathlib import Path
import re

hooks = {address: 0 for address in ("80020140", "80020808", "800A74C0", "800A7510")}
for path in Path("funcs").glob("*.c"):
    original = text = path.read_text()
    for address in hooks:
        if address.startswith("8002"):
            pattern = rf"(// 0x{address}:[^\n]*\n\s*ctx->r\d+ = )MEM_W\(ctx->r\d+, 0X4\);"
            text, count = re.subn(pattern, r"\1osAiGetLength();", text)
        else:
            pattern = f"// 0x{address}:"
            count = text.count(pattern)
            text = text.replace(pattern, f"hhSpinWait(); // tick {address}:")
        hooks[address] += count
    if text != original:
        path.write_text("extern void hhSpinWait(void); extern unsigned osAiGetLength(void);\n" + text)
if set(hooks.values()) != {1}:
    raise ValueError(f"Unexpected audio hook counts {hooks}")
