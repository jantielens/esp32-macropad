#!/usr/bin/env python3
"""Exercise the author preview's output and watch-mode failure handling."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest


ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "tools/template-preview.py"
CATALOG = ROOT / "docs/samples/template-preview-nested.json"
FIXTURES = ROOT / "docs/samples/template-preview-fixtures.json"
DEVICE_CATALOG = ROOT / "docs/samples/template-catalog.json"


class TemplatePreviewTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)
        self.catalog = self.root / "catalog.json"
        self.fixtures = self.root / "fixtures.json"
        self.output = self.root / "preview.png"
        self.catalog.write_bytes(CATALOG.read_bytes())
        self.fixtures.write_bytes(FIXTURES.read_bytes())
        self.command = [sys.executable, str(TOOL), str(self.catalog),
                        "--id", "preview_schedule", "--size", "320x240",
                        "--fixtures", str(self.fixtures), "--output", str(self.output)]

    def tearDown(self):
        self.directory.cleanup()

    def test_one_shot_does_not_replace_image_on_validation_failure(self):
        result = subprocess.run(self.command, text=True, capture_output=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        before = self.output.read_bytes()
        self.assertTrue(before.startswith(b"\x89PNG\r\n\x1a\n"))
        self.catalog.write_text('{"schema":2,"templates":[{"id":"bad"}]}', encoding="utf-8")
        result = subprocess.run(self.command, text=True, capture_output=True, check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("stale", result.stderr)
        self.assertEqual(before, self.output.read_bytes())

    def test_collection_error_and_missing_fixture(self):
        data = json.loads(FIXTURES.read_text(encoding="utf-8"))
        data["collections"]["[preview:groups]"] = {"error": "Offline"}
        self.fixtures.write_text(json.dumps(data), encoding="utf-8")
        result = subprocess.run(self.command, text=True, capture_output=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        previous = self.output.read_bytes()
        del data["collections"]["[preview:groups]"]
        self.fixtures.write_text(json.dumps(data), encoding="utf-8")
        result = subprocess.run(self.command, text=True, capture_output=True, check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(previous, self.output.read_bytes())

    def test_device_health_collection_fixture(self):
        self.catalog.write_bytes(DEVICE_CATALOG.read_bytes())
        self.fixtures.write_text(json.dumps({
            "collections": {
                "[health:metrics]": [{"id": "cpu", "title": "CPU", "value": 42, "unit": "%"}]
            }
        }), encoding="utf-8")
        command = list(self.command)
        command[command.index("preview_schedule")] = "health_overview"
        result = subprocess.run(command, text=True, capture_output=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(self.output.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"))

    def test_combined_device_samples(self):
        samples = ROOT / "docs/samples"
        combined = json.loads((samples / "template-all-samples.json").read_text(encoding="utf-8"))
        sources = ("template-catalog.json", "pad-launcher-timer-health.json",
                   "week-calendar-stress.json", "weather-dashboard.json", "template-graphics.json")
        expected = [entry for name in sources
                    for entry in json.loads((samples / name).read_text(encoding="utf-8"))["templates"]]
        self.assertEqual(combined["templates"], expected)
        self.catalog.write_text(json.dumps(combined), encoding="utf-8")
        fixtures = json.loads((samples / "template-graphics-fixtures.json").read_text(encoding="utf-8"))
        fixtures["collections"] = {"[health:metrics]": [], "[pad:pads]": []}
        self.fixtures.write_text(json.dumps(fixtures), encoding="utf-8")
        command = list(self.command)
        command[command.index("preview_schedule")] = "clock_station"
        command[command.index("320x240")] = "320x320"
        result = subprocess.run(command, text=True, capture_output=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_diagnostic_words_are_valid_label_text(self):
        catalog = {
            "schema": 2, "templates": [{
                "id": "labels", "name": "Labels", "view": {
                    "type": "column", "children": [
                        {"type": "label", "text": text}
                        for text in ("Loading", "Binding error", "Source error", "Layout does not fit")
                    ]
                }
            }]
        }
        self.catalog.write_text(json.dumps(catalog), encoding="utf-8")
        self.fixtures.write_text("{}", encoding="utf-8")
        command = list(self.command)
        command[command.index("preview_schedule")] = "labels"
        result = subprocess.run(command, text=True, capture_output=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_time_fixtures_drive_nested_expressions(self):
        catalog = {
            "schema": 2, "templates": [{
                "id": "clock", "name": "Clock", "view": {
                    "type": "column", "children": [{
                        "type": "label", "text": "[expr:[time:%H]*60+[time:%M];%.0f]"
                    }]
                }
            }]
        }
        self.catalog.write_text(json.dumps(catalog), encoding="utf-8")
        command = list(self.command)
        command[command.index("preview_schedule")] = "clock"
        self.fixtures.write_text(json.dumps({"time": {"%H": "10", "%M": "08"}}), encoding="utf-8")
        result = subprocess.run(command, text=True, capture_output=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        previous = self.output.read_bytes()
        self.fixtures.write_text(json.dumps({"time": {"%H": "15", "%M": "30"}}), encoding="utf-8")
        result = subprocess.run(command, text=True, capture_output=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotEqual(previous, self.output.read_bytes())
        self.fixtures.write_text(json.dumps({"time": {"%H": 15}}), encoding="utf-8")
        result = subprocess.run(command, text=True, capture_output=True, check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("must be a string", result.stderr)

    def test_layout_failure_does_not_replace_image(self):
        result = subprocess.run(self.command, text=True, capture_output=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        before = self.output.read_bytes()
        catalog = {
            "schema": 2, "templates": [{
                "id": "overflow", "name": "Overflow", "view": {
                    "type": "column", "style": {"font_size": 14}, "children": [{
                        "type": "label", "height": 18,
                        "text": "A very long event title that cannot fit", "overflow": "wrap"
                    }]
                }
            }]
        }
        self.catalog.write_text(json.dumps(catalog), encoding="utf-8")
        command = list(self.command)
        command[command.index("preview_schedule")] = "overflow"
        command[command.index("320x240")] = "60x40"
        result = subprocess.run(command, text=True, capture_output=True, check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Layout does not fit", result.stderr)
        self.assertEqual(before, self.output.read_bytes())

    def test_external_collection_fixture(self):
        catalog = {
            "schema": 2, "templates": [{
                "id": "external", "name": "External", "view": {
                    "type": "column", "children": [{
                        "type": "repeat", "source": {
                            "source": "demo", "path": "rows", "layout": "objects",
                            "window": {"offset": 0, "count": 2},
                            "fields": {
                                "id": {"path": "id", "type": "string"},
                                "title": {"path": "title", "type": "string"}
                            }
                        }, "as": "row",
                        "item": {"type": "label", "text": "[item:row.title]"}
                    }]
                }
            }]
        }
        self.catalog.write_text(json.dumps(catalog), encoding="utf-8")
        self.fixtures.write_text(json.dumps({
            "external": {"demo": {"rows": [{"id": "a", "title": "Ready"}]}}
        }), encoding="utf-8")
        command = list(self.command)
        command[command.index("preview_schedule")] = "external"
        result = subprocess.run(command, text=True, capture_output=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_watch_recovers_after_invalid_fixture(self):
        log_path = self.root / "watch.log"
        with log_path.open("w", encoding="utf-8") as log, subprocess.Popen(
            self.command + ["--watch"], stdout=log, stderr=subprocess.STDOUT, text=True
        ) as process:
            try:
                self.wait_for(lambda: self.output.exists())
                original = self.output.read_bytes()
                self.fixtures.write_text("{", encoding="utf-8")
                self.wait_for(lambda: "Preview failed" in log_path.read_text(encoding="utf-8"))
                self.assertEqual(original, self.output.read_bytes())
                data = json.loads(FIXTURES.read_text(encoding="utf-8"))
                data["variables"]["location"] = "Workshop"
                self.fixtures.write_text(json.dumps(data), encoding="utf-8")
                self.wait_for(lambda: self.output.read_bytes() != original)
                updated = self.output.read_bytes()
                catalog = json.loads(CATALOG.read_text(encoding="utf-8"))
                catalog["templates"][0]["view"]["children"][0]["text"] = "Updated"
                self.catalog.write_text(json.dumps(catalog), encoding="utf-8")
                self.wait_for(lambda: self.output.read_bytes() != updated)
            finally:
                process.terminate()
                process.wait(timeout=10)

    def wait_for(self, condition):
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            if condition():
                return
            time.sleep(0.05)
        self.fail("preview did not reach expected state")


if __name__ == "__main__":
    unittest.main()
