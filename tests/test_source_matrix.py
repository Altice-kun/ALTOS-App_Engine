"""Build exported source projects through the ALTOS System Apps importer."""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.source_system_apps import describe, build_folder
from tools.build_alt_app import validate_elf


def cli(*parts):
    subprocess.run([sys.executable, "-X", "utf8", "-B",
                    str(ROOT / "tools/app_engine.py"), *map(str, parts)],
                   check=True, cwd=ROOT, stdout=subprocess.DEVNULL)


def main():
    samples = (("c", "CCASE"), ("cpp", "CPPCASE"), ("rust", "RSCASE"),
               ("go", "GOCASE"), ("python", "PYCASE"), ("c", "PADDLE"), ("c", "CUBE"))
    with tempfile.TemporaryDirectory(prefix="aae-clean-matrix-") as scratch:
        scratch = Path(scratch)
        for language, ident in samples:
            project = scratch / (ident + "-project")
            deliver = scratch / ident
            cli("new", project, "--language", language, "--id", ident)
            if ident in {"PADDLE", "CUBE"}:
                example = "game.c" if ident == "PADDLE" else "game3d.c"
                (project / "main.c").write_bytes((ROOT / "programs/alang/examples" / example).read_bytes())
            cli("export-source", project, deliver)
            entry, links = describe(deliver, ident)
            elf = build_folder(deliver, entry, links)
            validate_elf(elf)
            print(f"{ident}: {language} source folder -> importer -> validated static ELF ({len(elf)} B)",
                  flush=True)


if __name__ == "__main__":
    main()

