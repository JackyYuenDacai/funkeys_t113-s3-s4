"""Select only the native ports and extraction recipes from Miyoo64."""
from pathlib import Path
import re
import sys
import zipfile

here = Path(__file__).resolve().parent
dest = Path(sys.argv[2])
ports = re.findall(r'\{"([a-f0-9]{40})", "(\w+)", "(\w+)", "(\w+)"\}', (here / "ports.inc").read_text())
if len(ports) != 16:
    raise ValueError("unexpected port list")
guide = ["Miyoo64 1.6.1 for T113Boy", "",
         "Put extracted US .z64, .n64 or .v64 files here. ZIP files are ignored.",
         "Each port needs a matching ROM. SHA-1 below uses big-endian .z64 order.",
         "Saves and generated assets live in FunKey/.miyoo64 per game.",
         "Use System Menu to return to Startup. Save in-game before leaving.", ""]
with zipfile.ZipFile(sys.argv[1]) as bundle:
    for digest, folder, exe, prefix in ports:
        src = "App/" + folder + "/"
        target = dest / "lib/miyoo64" / folder
        target.mkdir(parents=True, exist_ok=True)
        files = [exe] + [name[len(src):] for name in bundle.namelist()
                         if name.startswith(src) and re.fullmatch(r'\w+\.bin', name[len(src):])]
        for name in files:
            path = target / name
            path.write_bytes(bundle.read(src + name))
            path.chmod(0o755 if name == exe else 0o644)
        guide.append(folder + "  " + digest)
docs = dest / "share/miyoo64"
docs.mkdir(parents=True, exist_ok=True)
(docs / "README.txt").write_text("\n".join(guide) + "\n")
