"""Install a copied app folder at runtime and launch through Start."""
import ctypes as C
from types import SimpleNamespace
import shutil
import time
import sys

class Rect(C.Structure):
    _fields_=[(name,C.c_int) for name in ("x","y","w","h")]

def volume(destination,root):
    private=destination.with_name("system-apps-fs.dll")
    shutil.copy2(root/"build/tests/fs_tests.dll",private)
    lib=C.CDLL(str(private))
    lib.test_explorer_heap()
    lib.test_write.argtypes=[C.c_char_p,C.c_void_p,C.c_uint32]
    lib.test_mkdir.argtypes=[C.c_char_p]
    lib.test_disk.restype=C.POINTER(C.c_ubyte)
    lib.test_gui_rect.argtypes=[C.c_int,C.POINTER(Rect)]
    assert lib.test_format()==0
    assert lib.test_mkdir(b"/DROP")==0
    package=bytearray((root/("build/programs/GAME3D.ALT" if "--game3d" in sys.argv else "build/programs/GAME.ALT" if "--game" in sys.argv else "iso/PROGRAMS/HELLO.ALT")).read_bytes())
    title=b"Folder Test"
    package[16:48]=title.ljust(32,b"\0")
    package=bytes(package)
    assert lib.test_write(b"/DROP/HELLO.ALT",package,len(package))==0
    destination.write_bytes(bytes(lib.test_disk()[:2048*512]))
    return lib

def run(environment):
    h=SimpleNamespace(**environment)
    h.until(b"[ALTOS Desktop] Session ready; terminal is windowed / not bash.\r\n",timeout=45)
    h.mouse_home()
    lib=h.system_apps_fixture
    lib.test_shell_init(1280,800)
    def launch(query,app):
        h.press("tab")
        h.until(b"[ALTOS GUI] Start: 1\r\n")
        h.send(query)
        report=h.until(f"[ALTOS GUI] App: {app}\r\n".encode())
        lib.test_gui_launch(app)
        time.sleep(.35)
        return report
    def shortcut(letter):
        h.qmp_command("send-key",{"keys":[{"type":"qcode","data":k} for k in ("ctrl",letter)],"hold-time":20})
        time.sleep(.15)
    launch("explorer",6)
    shortcut("f");h.send("drop");h.press("down")
    shortcut("c")
    shortcut("l");h.send("/sysapps")
    h.until(b"[ALTOS Explorer] Path: /System Apps\r\n")
    shortcut("v")
    h.until(b"[ALTOS Explorer] Paste completed.\r\n")
    # Registration alone did not grant execution permission.
    rejected=launch("folder test",20)
    assert "Execution blocked: approve this file hash in ALTOSecurity" in rejected,rejected
    assert "Application started" not in rejected
    launch("altosecurity",1)
    baseline=Rect()
    lib.test_gui_rect(1202,C.byref(baseline))
    assert baseline.w and baseline.h
    h.pointer_to(baseline.x+baseline.w//2,baseline.y+baseline.h//2)
    h.mouse_click()
    h.until(b"[ALTOSecurity] Approval baseline saved with SHA-256 hashes\r\n",timeout=35)
    started=launch("folder test",20)
    assert "[ALTOS App] Application started." in started,started
    if "--game3d" in sys.argv:
        time.sleep(.5)
        h.capture("game3d-a")
        def color_pixels(name):
            with (h.ART/(name+".ppm")).open("rb") as f:
                f.readline();w,height=map(int,f.readline().split());f.readline();rgb=f.read()
            points=[]
            for y in range(238,358):
                for x in range(108,268):
                    i=(y*w+x)*3;r,g,b=rgb[i:i+3]
                    if max(r,g,b)>100 and max(r,g,b)-min(r,g,b)>55:
                        points.append((x,y,r,g,b))
            assert len(points)>40,(name,len(points))
            return points
        first=color_pixels("game3d-a")
        h.press("d");time.sleep(.35);h.capture("game3d-b")
        assert color_pixels("game3d-b")!=first
        h.press("spc");time.sleep(.35);h.capture("game3d-c")
        assert color_pixels("game3d-c")!=color_pixels("game3d-b")
        h.press("q");h.until(b"[ALTOS App] Application finished.\r\n",timeout=10)
        print("PASS: native software 3D scene rendered and animated, Q exit",flush=True)
        return
    if "--game" in sys.argv:
        time.sleep(1)
        h.capture("game-frame-a")
        def colored(name,kind):
            p=h.ART/(name+".ppm")
            with p.open("rb") as f:
                f.readline();w,height=map(int,f.readline().split());f.readline();rgb=f.read()
            # The composited window is translucent, so classify colors rather than require exact RGB.
            found=[]
            for y in range(238,358):
                for x in range(108,268):
                    i=(y*w+x)*3;r,g,b=rgb[i:i+3]
                    if (kind=="paddle" and r<150 and g>155 and b>190) or (kind=="ball" and r>190 and g>145 and b<150):
                        found.append((x,y))
            assert len(found)>= (100 if kind=="paddle" else 20),(name,kind,len(found))
            return min(found)
        x=colored("game-frame-a","paddle")[0]
        ball=colored("game-frame-a","ball")
        h.press("d");time.sleep(.4);h.capture("game-frame-b")
        assert colored("game-frame-b","paddle")[0]==x+8
        assert colored("game-frame-b","ball")!=ball
        h.pointer_to(225,290);h.mouse_click();time.sleep(.4);h.capture("game-frame-c")
        assert colored("game-frame-c","paddle")[0]>x+8
        h.press("q");h.until(b"[ALTOS App] Application finished.\r\n",timeout=10)
        print("PASS: native game animated and keyboard controlled",flush=True)
        return
    if "Application finished" not in started:
        h.until(b"[ALTOS App] Application finished.\r\n",timeout=20)
    h.capture("system-apps-launch")
    launch("terminal",4)
    h.send("reboot -i")
    h.login(reboot=True)
    h.until(b"[ALTOS Desktop] Session ready; terminal is windowed / not bash.\r\n",timeout=45)
    h.mouse_home()
    restarted=launch("folder test",20)
    assert "[ALTOS App] Application started." in restarted,restarted
    if "Application finished" not in restarted:
        h.until(b"[ALTOS App] Application finished.\r\n",timeout=20)
    launch("terminal",4)
    h.command("rm /sysapps/drop/hello.alt","Entry deleted and clusters freed.")
    h.command("rm /sysapps/drop","Entry deleted and clusters freed.")
    h.press("tab");h.until(b"[ALTOS GUI] Start: 1\r\n");h.send("folder test");time.sleep(.5)
    # Enter on the removed item must leave Start open rather than launch an app.
    before=bytes(h.transcript);h.press("esc");h.until(b"[ALTOS GUI] Start: 0\r\n",timeout=10)
    assert b"[ALTOS App] Application started." not in bytes(h.transcript)[len(before):]
    h.send("shutdown -i")
    h.until(b"invoking UEFI shutdown.",timeout=30)
    assert h.process.wait(timeout=20)==0
    print("PASS: copied system app folder auto-registered, blocked before approval, launched after approval",flush=True)
