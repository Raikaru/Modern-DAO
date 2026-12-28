"""Exercise violations as well as legitimate references to the adapters."""
from pathlib import Path
import tempfile
import unittest

import check_boundaries as scan


class DependencyChecks(unittest.TestCase):
    def groups(self, source):
        return set(scan.inspect_source(source)[2])

    def test_comments_literals_and_game_methods(self):
        self.assertEqual(self.groups(r'''
            // ::ReadFile(fd, args);
            /* CSpeedTreeRT *tree;
            #include <fmod.hpp>
            */
            const char *message = "CreateFileW(\"BinkOpen()\")";
            tm->ResetEvent(); event.SetEvent(); EC::WaitForSingleObject();
            #include "Port/Providers/FmodAudio.h"
        '''), set())

    def test_real_includes_and_symbols(self):
        self.assertEqual(self.groups(r'''
            # include "fmod_event.hpp"
            #include <GraphicsStructures\SpeedTreeModel.h>
            BINK *handle = nullptr;
            Umbra::Object *object;
            NxActor *body;
            DIK_LSHIFT;
            WSAStartup(version, data);
            ::ReadFile(fd, args);
        '''), set(scan.TOKENS) | {"Selected Windows calls"})
        self.assertEqual(self.groups('::ResetEvent(token);'), {"Selected Windows calls"})
        self.assertEqual(self.groups('FMOD::Event *p;'), {"FMOD"})

    def test_msvc_symbol_names(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "game.map"
            path.write_bytes(b"?GetClassInfo@Scene@@\n?RegisterClass@Scene@@\n"
                             b"__imp_RegisterClassW\n?GetObjectW@CEzLcdPage@@\n")
            self.assertEqual(scan.engine_symbols(path), [])
            with path.open("ab") as dest:
                dest.write(b"?RegisterClassA@Other@@\n?PlaySoundW@Audio@@\n")
            self.assertEqual(len(scan.engine_symbols(path)), 2)
            path.write_bytes(b"?RegisterClass@Scene@@\n")
            self.assertIn("GetClassInfo", scan.engine_symbols(path)[0])

    def test_authorized_sources(self):
        self.assertFalse(scan.allowed("Winsock", "Network/CNetLayerInternalWin32.cpp"))
        self.assertFalse(scan.allowed("Winsock", "Network/CNetLayerInternal.cpp"))
        self.assertTrue(scan.allowed("Bink", "Video/BinkVideo.cpp"))
        self.assertTrue(scan.allowed("PhysX", "Physics/PhysicsScene.cpp"))
        self.assertFalse(scan.allowed("PhysX", "PhysicsExtra/RawAccess.cpp"))
        self.assertFalse(scan.allowed("FMOD", "Audio/AudioTask.cpp"))

    def test_inventory_rejects_regression(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src = root / "source/src"
            inc = root / "source/include"
            (src / "Rendering").mkdir(parents=True)
            (inc / "Port").mkdir(parents=True)
            (inc / "CCCreature.h").touch()
            unit = src / "Rendering/Renderer.cpp"
            unit.write_text('BINK *handle;\n', encoding="utf-8")
            (inc / "Port/Test.h").write_text('#include <windows.h>\n', encoding="utf-8")
            for name in scan.CONTRACTS:
                path = inc / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
            results = scan.inventory(root)
            self.assertEqual(len(results["violations"]), 2)
            self.assertEqual(results["translation_units"]["Bink"], ["Rendering/Renderer.cpp"])
            unit.write_text('#include "Port/Movie.h"\n', encoding="utf-8")
            (inc / "Port/Test.h").write_text('struct Movie {};\n', encoding="utf-8")
            self.assertEqual(scan.inventory(root)["violations"], [])
            (inc / "CNetLayer.h").write_text('struct hostent;\n', encoding="utf-8")
            (inc / "Eclipse/IGraphics.h").write_text('struct HWND__;\n', encoding="utf-8")
            (inc / "Other.h").write_text('#include <Windows.h>\n', encoding="utf-8")
            results = scan.inventory(root)
            self.assertEqual(len(results["violations"]), 2)
            self.assertEqual(results["direct_windows_includes_outside_port"]["headers"], ["Other.h"])


if __name__ == "__main__":
    unittest.main()
