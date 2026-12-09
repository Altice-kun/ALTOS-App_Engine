import sys
from pathlib import Path
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
from tools.app_engine import init_project, build_project, inspect_package, source_path, identifier

class ProjectTests(unittest.TestCase):
    def test_project_build_and_inspect(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d)/"sample"
            init_project(p,"c","SAMPLE")
            out=build_project(p)
            self.assertEqual(out.relative_to(p).as_posix(),"dist/SAMPLE/APP.ALT")
            self.assertEqual(inspect_package(out)["title"],"SAMPLE")
            with self.assertRaises(FileExistsError):
                init_project(p,"c","SAMPLE")
            with self.assertRaises(ValueError):
                source_path(p,"../outside.c")
            with self.assertRaises(ValueError):
                identifier("../EVIL")
            data=out.read_bytes()
            out.write_bytes(data[:8]+b"\x02"+data[9:])
            with self.assertRaises(ValueError):
                inspect_package(out)
    def test_reject_absolute_and_traversal(self):
        with tempfile.TemporaryDirectory() as d:
            base=Path(d); p=base/"sample"; init_project(p,"c","SAMPLE")
            external=base/"outside.c";external.write_text("int main(){}",encoding="utf-8")
            for path in (str(external),"../outside.c"):
                with self.assertRaises(ValueError):
                    source_path(p,path)

if __name__=="__main__":
    unittest.main()
