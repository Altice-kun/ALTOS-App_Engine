"""Exercise the public ELF-only App Engine CLI against actual host compilers."""
from pathlib import Path
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from tools.build_alt_app import build as builtin, validate_elf

class EngineTests(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory(prefix="altos-elf-engine-")
        self.addCleanup(scratch.cleanup)
        self.path = Path(scratch.name)

    def cli(self,*args,ok=True):
        cmd=[sys.executable,"-X","utf8","-B",str(ROOT/"tools/app_engine.py"),*map(str,args)]
        result=subprocess.run(cmd,capture_output=True,text=True,encoding="utf-8",errors="replace",cwd=ROOT)
        if ok:
            self.assertEqual(result.returncode,0,result.stdout+"\n"+result.stderr)
        else:
            self.assertNotEqual(result.returncode,0,result.stdout)
        return result

    def check_language(self,lang):
        project=self.path/"test app"
        self.cli("new",project,"--language",lang,"--id","EXAMPLE")
        target=project/"dist/EXAMPLE/APP.ELF"
        self.cli("build",project)
        data=target.read_bytes()
        self.assertEqual(data[:4],b"\x7fELF")
        self.assertFalse(any(project.rglob("*.ALT")))
        meta=json.loads(self.cli("inspect",target).stdout)
        self.assertEqual((meta["format"],meta["architecture"],meta["linkage"]),("ELF","x86_64","static"))
        output=self.path/"dist archive.zip"
        self.cli("export",project,output)
        with zipfile.ZipFile(output) as arc:
            self.assertEqual(arc.namelist(),["EXAMPLE/APP.ELF"])
            self.assertEqual(arc.read("EXAMPLE/APP.ELF"),data)
        return project,target,data

    def test_c_raw_elf_export_and_reject_legacy(self):
        project,target,data=self.check_language("c")
        wrapped=self.path/"legacy.ALT";wrapped.write_bytes(b"ALTOSAPP"+bytes(40)+data)
        result=self.cli("inspect",wrapped,ok=False)
        self.assertIn(".ALT compatibility was removed",result.stderr)
        with self.assertRaisesRegex(ValueError,"little-endian ELF64"):
            validate_elf(wrapped.read_bytes())
        dynamic=bytearray(data)
        ph=struct.unpack_from("<Q",dynamic,32)[0]
        struct.pack_into("<I",dynamic,ph,3)
        with self.assertRaisesRegex(ValueError,"dynamic ELF interpreter"):
            validate_elf(dynamic)
        (project/"main.c").write_text("broken C source!\n",encoding="utf-8")
        self.cli("build",project,ok=False)
        self.assertEqual(target.read_bytes(),data)

    def test_cpp_raw_elf_export(self):
        self.check_language("cpp")

    @unittest.skipUnless(shutil.which("rustc"),"Rust target not installed")
    def test_rust_raw_elf_export(self):
        self.check_language("rust")

    def test_source_folder_without_build(self):
        project = self.path / "original"
        self.cli("new", project, "--language", "c", "--id", "EXAMPLE")
        (project / "main.c").write_text(
            '#include "include/value.h"\n#include <stdio.h>\nint main(void) { puts(WORDS); return 0; }\n',
            encoding="utf-8")
        (project / "include").mkdir()
        (project / "include/value.h").write_text('#define WORDS "Source export smoke"\n', encoding="utf-8")
        (project / "extra.py").write_text("must not be copied", encoding="utf-8")
        (project / "notes.txt").write_text("private notes", encoding="utf-8")
        (project / "dist").mkdir()
        (project / "dist/result.h").write_text("generated", encoding="utf-8")
        exported = self.path / "EXAMPLE"
        self.cli("export-source", project, exported)
        self.assertEqual(sorted(p.relative_to(exported).as_posix() for p in exported.rglob("*") if p.is_file()),
                         ["app.toml", "include/value.h", "main.c"])
        self.cli("export-source", project, exported, ok=False)
        self.cli("build", exported)
        self.assertIn(b"Source export smoke", (exported / "dist/EXAMPLE/APP.ELF").read_bytes())

    def test_source_export_rejects_external_input(self):
        project = self.path / "original"
        self.cli("new", project, "--language", "c", "--id", "EXAMPLE")
        (self.path / "outside.c").write_text("PRIVATE", encoding="utf-8")
        (project / "app.toml").write_text('[app]\nid="EXAMPLE"\nentry="../outside.c"\n', encoding="utf-8")
        exported = self.path / "EXAMPLE"
        self.cli("export-source", project, exported, ok=False)
        self.assertFalse(exported.exists())

    def test_micropython_source_folder(self):
        caps = json.loads(self.cli("capabilities").stdout)
        if "python" not in caps["languages"]:
            self.skipTest("Offline MicroPython source backend not installed")
        project = self.path / "script-project"
        self.cli("new", project, "--language", "python", "--id", "SCRIPT")
        (project / "ignored.py").write_text("must not be included", encoding="utf-8")
        (project / "ignored.h").write_text("must not be included", encoding="utf-8")
        dest = self.path / "SCRIPT"
        self.cli("export-source", project, dest)
        self.assertEqual({p.name for p in dest.iterdir()}, {"app.toml", "main.py"})
        self.assertIn('print("Hello from MicroPython on ALTOS")', (dest / "main.py").read_text("utf-8"))
        (project / "main.py").write_bytes(b"#" * 8193)
        self.cli("export-source", project, self.path / "TOOLONG", ok=False)
        self.assertFalse((self.path / "TOOLONG").exists())
        (project / "app.toml").write_text('[app]\nid="SCRIPT"\nentry="main.py"\nlinks=["ignored.py"]\n',
                                          encoding="utf-8")
        self.cli("export-source", project, self.path / "LINKED", ok=False)
        self.cli("build", project, ok=False)

    def test_builtin_header_contains_raw_elf(self):
        expected=self.path/"HELLO.ELF"
        self.assertEqual(builtin(self.path),expected)
        self.assertEqual(expected.read_bytes()[:4],b"\x7fELF")
        header=(self.path/"hello_elf.generated.h").read_text(encoding="ascii")
        self.assertIn("builtin_elf[]",header)
        self.assertIn("0x7f,0x45,0x4c,0x46",header)
        self.assertFalse((self.path/"HELLO.ALT").exists())

if __name__=="__main__":
    unittest.main()
