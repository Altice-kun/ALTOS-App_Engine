"""Compile real application samples using the standalone SDK."""
import argparse
from pathlib import Path
import tempfile
import sys
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
from tools.app_engine import LANGUAGES, init_project, build_project, inspect_package

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("--skip-rust",action="store_true")
    args=parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        for i,lang in enumerate(LANGUAGES):
            if lang=="rust" and args.skip_rust:
                continue
            path=Path(temp)/lang
            label=f"APP{i}"
            init_project(path,lang,label)
            out=build_project(path)
            info=inspect_package(out)
            assert info["title"]==label and info["elf_bytes"]>=64
            print(f"PASS {lang}: {info['elf_bytes']} bytes",flush=True)

if __name__=="__main__":
    main()
