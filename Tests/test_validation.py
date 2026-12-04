import ctypes
from ctypes import wintypes
import os
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class ValidationTests(unittest.TestCase):
    def test_spi_exports_in_non_game_process(self):
        mod = ctypes.WinDLL(str(ROOT / "Builds/Universal/DynamicStats.asi"))
        name, author, version = (ctypes.c_wchar_p() for _ in range(3))
        flags, min_spi = ctypes.c_int(), ctypes.c_int()
        mod.SpiSupportDecl(*(ctypes.byref(v) for v in (name,author,version,flags,min_spi)))
        self.assertEqual((name.value,version.value,flags.value,min_spi.value),
                         ("Universal Dynamic Stats","1.5.25",(1<<1)|(1<<2)|(1<<3),3))
        for entry in ("SpiShouldPreload","SpiShouldSpawnThread","SpiOnAttach","SpiOnDetach"):
            getattr(mod,entry).restype = ctypes.c_bool
        mod.SpiOnAttach.argtypes = (ctypes.c_void_p,)
        mod.SpiOnDetach.argtypes = (ctypes.c_void_p,)
        self.assertFalse(mod.SpiShouldPreload())
        self.assertFalse(mod.SpiShouldSpawnThread())
        self.assertFalse(mod.SpiOnAttach(None))
        self.assertTrue(mod.SpiOnDetach(None))

    def test_host_dispatch_checks_the_executable_before_hooks(self):
        mod = ctypes.WinDLL(str(ROOT / "Builds/Universal/DynamicStats.asi"))
        mod.SpiOnAttach.argtypes = (ctypes.c_void_p,)
        mod.SpiOnAttach.restype = ctypes.c_bool
        with tempfile.TemporaryDirectory() as temp:
            saved = {key:os.environ.get(key) for key in ("TEMP","TMP")}
            os.environ.update(TEMP=temp,TMP=temp)
            try:
                host = 0
                calls = []

                @ctypes.WINFUNCTYPE(ctypes.c_short,ctypes.c_void_p,ctypes.POINTER(ctypes.c_int))
                def get_game(_proxy, out):
                    calls.append(host)
                    out[0] = host
                    return 1

                @ctypes.WINFUNCTYPE(ctypes.c_short,ctypes.c_void_p,ctypes.c_void_p,ctypes.c_void_p)
                def find_pattern(_proxy, _out, _pattern):
                    calls.append("unexpected pattern lookup")
                    return 10

                table = (ctypes.c_void_p * 6)()
                table[2] = ctypes.cast(get_game,ctypes.c_void_p)
                table[3] = ctypes.cast(find_pattern,ctypes.c_void_p)
                proxy = (ctypes.c_void_p * 1)(ctypes.addressof(table))
                diagnostic = Path(temp) / "UniversalDynamicStats"
                for host in (0,1,2,3):
                    self.assertFalse(mod.SpiOnAttach(proxy))
                    self.assertFalse(diagnostic.exists())
                self.assertEqual(calls,[0,1,2,3])
            finally:
                for key,value in saved.items():
                    if value is None:
                        os.environ.pop(key,None)
                    else:
                        os.environ[key] = value

    def test_release_builds_have_no_runtime_diagnostics(self):
        build = ROOT / "Builds/Universal"
        binary = (build / "DynamicStats.asi").read_bytes()
        for marker in (b"UniversalDynamicStats\x00", b".jsonl\x00", b"-attach.txt\x00", b"uiProbe",
                       "DynamicStatsLE1-Test.log".encode("utf-16-le")):
            self.assertNotIn(marker, binary)
        self.assertNotIn("[Diagnostics]", (build / "DynamicStats.ini").read_text())

    def test_release_settings_use_in_game_panel(self):
        path = ROOT / "Builds/Universal/DynamicStats.asi"
        binary = path.read_bytes()
        for label in ("Show extra stats", "Round RPM", "Round damage", "Show RPM with reload",
                      "Show RPM in magazine"):
            self.assertTrue(label.encode("utf-16-le") in binary, label)
        mod = ctypes.WinDLL(str(path))
        describe = mod.AssortedAsiMenuDescribeV1
        describe.argtypes = (ctypes.c_void_p,)
        self.assertEqual(describe(None), 0)
        save = mod.AssortedAsiMenuSaveV1
        save.argtypes = (ctypes.c_uint32,) * 3
        self.assertEqual(save(1, 1, 11), 0)
        publish = mod.AssortedAsiMenuCaptionV2
        publish.argtypes = (ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32)
        self.assertEqual(publish("Offline", 7, 1000), 0)
        self.assertNotIn("Settings hotkey".encode("utf-16-le"), binary)
        self.assertNotIn("Back to mods".encode("utf-16-le"), binary)
        for label in ("Open / close menu", "Move selection", "Close the menu.", "Закрыть меню."):
            marker = label.encode("utf-16-le")
            self.assertTrue(marker in binary, label)
        description = mod.AssortedAsiMenuDescribeOptionV1
        description.argtypes = (ctypes.c_uint32,)
        description.restype = ctypes.c_wchar_p
        self.assertIsNone(description(0))  # No game backend is attached.
        kernel = ctypes.WinDLL("kernel32")
        kernel.FindResourceW.argtypes = (wintypes.HMODULE, ctypes.c_void_p, ctypes.c_void_p)
        kernel.FindResourceW.restype = wintypes.HANDLE
        for resource in (101, 102):
            self.assertIsNone(kernel.FindResourceW(mod._handle, resource, 5))  # RT_DIALOG

if __name__=="__main__":
    unittest.main()
