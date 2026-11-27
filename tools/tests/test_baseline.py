import hashlib
import importlib.util
import json
import re
from pathlib import Path
import sys
import tempfile
import types
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class BaselineTests(unittest.TestCase):
    def test_battery_curve_is_the_firmware_curve(self):
        analyzer = load("analyzer", "tools/battery_test/analyze.py")
        mv, pct = analyzer.load_curve()
        self.assertEqual(mv[0], 3100)
        self.assertEqual(mv[-1], 4140)
        for voltage, expected in zip(mv, pct):
            self.assertEqual(analyzer.soc(voltage), expected)
        self.assertEqual(analyzer.soc(3000), 0)
        self.assertEqual(analyzer.soc(4300), 100)
        self.assertEqual(analyzer.soc(3800), 42.5)

    def test_capture_defaults_redact_private_content(self):
        capture = load("capture", "tools/capture_debug_serial.py")
        self.assertEqual(capture.redact_line("[BLE] RX NOTIF|Messages|private"), "[BLE] RX [redacted]")
        self.assertEqual(capture.redact({"message": "private", "sample": {"voltage": 3900, "caller": "name"}}),
                         {"message": "[redacted]", "sample": {"voltage": 3900, "caller": "[redacted]"}})
        self.assertEqual(capture.redact({"line": "[BLE] RX: CALL|private"}), {"line": "[BLE] RX: [redacted]"})

    def test_serial_discovery_is_portable_and_requires_unique_device(self):
        capture = load("capture_ports", "tools/capture_debug_serial.py")
        port = types.SimpleNamespace(device="COM7", vid=0x303A, hwid="", description="USB watch")
        other = types.SimpleNamespace(device="/dev/ttyUSB0", vid=0x10C4, hwid="", description="USB UART")
        self.assertEqual(capture.find_port(available_ports=[port]), "COM7")
        self.assertEqual(capture.find_port("/dev/ttyACM0", []), "/dev/ttyACM0")
        with self.assertRaises(SystemExit):
            capture.find_port(available_ports=[port, other])

    def test_case_button_wiring_matches_firmware_and_reference(self):
        config = (ROOT / "firmware/smartwatch/config.h").read_text()
        top = int(re.search(r"#define PIN_BUTTON\s+(\d+)", config)[1])
        bottom = int(re.search(r"#define PIN_BUTTON2\s+(\d+)", config)[1])
        case = (ROOT / "case/README.md").read_text()
        reference = (ROOT / "docs/WIRING.md").read_text()
        self.assertIn(f"Wire the top switch between D10 (GPIO{top})", case)
        self.assertIn(f"Wire the bottom switch between D0 (GPIO{bottom}, deep-sleep wake)", case)
        self.assertIn(f"| Top | D10 | GPIO{top} |", reference)
        self.assertIn(f"| Bottom | D0 | GPIO{bottom} |", reference)
        self.assertRegex(config, r"#define PIN_WAKE_BUTTON\s+PIN_BUTTON2")

    def test_portable_keepawake_has_no_windows_dependency_on_mac(self):
        battery = load("battery_runner", "tools/battery_test/battery_test.py")
        with patch.object(battery.sys, "platform", "darwin"), patch.object(battery.shutil, "which", return_value=None):
            with battery.keep_awake():
                pass

    def test_geometry_errors_fail_closed_before_export(self):
        with patch.dict(sys.modules, {"cadquery": types.SimpleNamespace()}):
            case = load("watch_case_test", "case/watch_case.py")
        class Broken:
            def val(self):
                raise ValueError("bad geometry")
        with self.assertRaisesRegex(RuntimeError, "not validated"):
            case.overlap_volume(Broken(), Broken())
        with tempfile.TemporaryDirectory() as temporary:
            out = Path(temporary) / "out"
            with patch.object(case, "make_body"), patch.object(case, "make_back"), patch.object(case, "make_button_cap"), patch.object(case, "components"), patch.object(case, "report", return_value=False), patch.object(case, "export") as exporter:
                with self.assertRaisesRegex(RuntimeError, "FIT CHECK FAILED"):
                    case.build_validated_revision(out)
                exporter.assert_not_called()
                self.assertFalse(out.exists())

    def test_complete_revision_publish_and_failed_rename_recovery(self):
        with patch.dict(sys.modules, {"cadquery": types.SimpleNamespace()}):
            case = load("watch_case_publish", "case/watch_case.py")
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            old, new = root / "out", root / "staging"
            old.mkdir(); new.mkdir()
            (old / "body.stl").write_text("validated old")
            (new / "manifest.json").write_text(json.dumps({"validated": True}))
            (new / "body.stl").write_text("validated new")
            replace = case.os.replace
            calls = 0
            def fail_second(source, destination):
                nonlocal calls
                calls += 1
                if calls == 2:
                    raise OSError("simulated publication failure")
                return replace(source, destination)
            with patch.object(case.os, "replace", side_effect=fail_second):
                with self.assertRaises(OSError):
                    case.publish_revision(new, old)
            self.assertEqual((old / "body.stl").read_text(), "validated old")
            previous = case.publish_revision(new, old)
            self.assertEqual((old / "body.stl").read_text(), "validated new")
            self.assertEqual((previous / "body.stl").read_text(), "validated old")

    def test_source_manifest_is_reproducible_and_excludes_vendor_builds(self):
        release = load("release", "tools/release_manifest.py")
        files = dict(release.source_files())
        self.assertIn("mac/SmartWatchMac/WatchBLEManager.swift", files)
        self.assertIn("mac/build.sh", files)
        self.assertIn("firmware/platformio.ini", files)
        self.assertNotIn("firmware/sdkconfig.defaults", files)
        self.assertNotIn("firmware/sdkconfig.xiao", files)
        self.assertFalse(any("managed_components" in name or "/build/" in name for name in files))
        with tempfile.NamedTemporaryFile() as file:
            file.write(b"artifact"); file.flush()
            self.assertEqual(release.sha256(file.name), hashlib.sha256(b"artifact").hexdigest())

    def test_release_manifest_excludes_its_existing_output(self):
        release = load("release_existing_output", "tools/release_manifest.py")
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "tools").mkdir()
            (root / "release.json").write_text('{"version": "test", "protocol": 2}')
            (root / "tools" / "source.py").write_text("pass\n")
            output = root / "tools" / "release-manifest.json"
            output.write_text('{"old": true}')
            with patch.object(release, "ROOT", root), patch.object(release, "git", return_value=None):
                manifest = release.make_manifest(exclude_paths=(output,))
            self.assertIn("tools/source.py", manifest["source_files"])
            self.assertNotIn("tools/release-manifest.json", manifest["source_files"])


if __name__ == "__main__":
    unittest.main()
