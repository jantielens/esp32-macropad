import base64
import copy
from concurrent.futures import ThreadPoolExecutor
import importlib.util
import json
from html.parser import HTMLParser
from pathlib import Path
import re
import socket
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch
import zlib
from urllib.error import HTTPError
from urllib.request import Request, urlopen
from urllib.parse import urlencode


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
SPEC = importlib.util.spec_from_file_location("portal_dev_server", ROOT / "tools/portal-dev-server.py")
PORTAL = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PORTAL)

from widget_manifest import load_widgets, firmware_includes, portal_assets, portal_widgets, validate_editors


class PortalDevServerTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = PORTAL.ThreadingHTTPServer(("127.0.0.1", 0), PORTAL.PortalHandler)
        cls.server.profile = "esp32-p4-lcd4b"
        cls.server.logs_started = PORTAL.time.monotonic()
        cls.server.mock_config = {
            **PORTAL.SCREENSAVER_DEFAULTS,
            "caps": {"ble": True, "ble_hid": True, "usb_hid": True, "ha_live": True},
            "ha_url": "http://ha.example.test", "ha_token_set": True,
            "backlight_brightness": 80, "current_backlight_brightness": 80,
            "audio_volume": 70, "current_audio_volume": 70, "keyboard_transport": "none",
            "keyboard_layout": "us", "keyboard_active_layout": "us",
            "keyboard_active_transport": "none", "device_name": "Mock",
            "bluetooth_tx_power_dbm": 9,
            "wifi_failure_mode": "ap", "ap_password": "",
        }
        cls.thread = threading.Thread(target=cls.server.serve_forever, daemon=True)
        cls.thread.start()
        cls.base = f"http://127.0.0.1:{cls.server.server_port}"

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server.server_close()
        cls.thread.join()

    def setUp(self):
        PORTAL.reset_pad_fixtures(self.server)
        self.server.mock_ha_key = PORTAL.MOCK_HA_KEY
        self.server.mock_config.pop("external_data", None)
        for key in [key for key in self.server.mock_config if key.startswith("voice_notes_")]:
            self.server.mock_config.pop(key, None)
        self.server.mock_config.pop("microphone_gain_db", None)
        self.server.mock_config.pop("microphone_reduce_rumble", None)
        self.server.mock_config.pop("current_microphone_gain_db", None)
        self.server.mock_config.pop("current_microphone_reduce_rumble", None)

    def request(self, path, method="GET", body=None, profile="esp32-p4-lcd4b", raw=False,
                content_type="application/json", extra_headers=None, wait_for_file_manager=True):
        headers = {"Cookie": "portal_mock_profile=" + profile, "Content-Type": content_type}
        headers.update(extra_headers or {})
        data = body if isinstance(body, bytes) else json.dumps(body).encode() if body is not None else None
        request = Request(self.base + path, data=data, headers=headers, method=method)
        try:
            response = urlopen(request, timeout=5)
        except HTTPError as error:
            response = error
        with response:
            if response.headers.get_content_type() == "image/png":
                result = response.status, response.read()
            else:
                text = response.read().decode()
                result = response.status, text if raw else json.loads(text)
        if wait_for_file_manager and path.startswith("/api/files/") and method in ("POST", "DELETE"):
            self.assertTrue(self.server.mock_file_lock.acquire(timeout=5), "File manager did not become idle")
            self.server.mock_file_lock.release()
        return result

    def test_production_assets_and_templates(self):
        status, shell = self.request("/", raw=True)
        self.assertEqual(status, 200)
        self.assertNotIn("{{", shell)
        self.assertIn('/portal.js?v=dev-mock', shell)
        self.assertIn('/portal-all.css?v=dev-mock', shell)
        self.assertEqual(shell.count('id="binding-help-overlay"'), 1)
        headless_shell = self.request("/?profile=reterminal-e1003-frame", raw=True)[1]
        self.assertNotIn('id="binding-help-overlay"', headless_shell)
        self.assertNotIn("{{", headless_shell)
        status, fragment = self.request("/api/section/pad-editor", raw=True)
        self.assertEqual(status, 200)
        self.assertNotIn("{{", fragment)
        self.assertIn('id="pad-edit-gauge-min"', fragment)
        self.assertIn('id="pad-edit-slider-axis"', fragment)
        self.assertIn('id="pad-edit-face-emotion"', fragment)
        self.assertIn("Data binding", fragment)
        self.assertNotIn("pad-slider-preview", fragment)
        self.assertNotIn('id="binding-help-overlay"', fragment)
        self.assertIn('id="pad-edit-template-id"', fragment)
        template_fragment = self.request("/api/section/templates", raw=True)[1]
        self.assertIn('id="templates-json"', template_fragment)
        self.assertIn('aria-live="polite"', template_fragment)
        self.assertIn("Download Saved Catalog", template_fragment)

    def test_ha_assist_editor(self):
        for profile, enabled in (("esp32-p4-lcd4b", True), ("esp32-p4-lcd4b-sd", True),
                                 ("reterminal-sticky-interactive", True),
                                 ("reterminal-sticky-interactive-sd", True)):
            fragment = self.request("/api/section/pad-editor", profile=profile, raw=True)[1]
            self.assertEqual('id="pad-edit-ha-assist-volume-section"' in fragment, enabled)
            info = self.request("/api/info?catalog=1", profile=profile)[1]
            self.assertEqual(any(widget["type"] == "ha_assist" for widget in info["widget_catalog"]), enabled)
            self.assertEqual(any(action["type"] == "ha_assist" for action in info["catalog"]), enabled)

    def test_satellite_start_conversation_permission(self):
        profile = "esp32-p4-lcd4b-sd"
        previous = copy.deepcopy(self.server.mock_config)
        try:
            config = self.request("/api/config", profile=profile)[1]
            self.assertIs(config["ha_satellite_allow_start_conversation"], True)
            self.assertIs(config["ha_satellite_allow_start_conversation_active"], True)
            field = "ha_satellite_allow_start_conversation"
            self.assertEqual(self.request("/api/config?no_reboot=1", "POST", {field: False}, profile=profile)[0], 200)
            config = self.request("/api/config", profile=profile)[1]
            self.assertIs(config[field], False)
            self.assertIs(config[field + "_active"], True)
            self.assertEqual(self.request("/api/config?no_reboot=1", "POST", {field: "false"}, profile=profile)[0], 400)
            self.assertIs(self.request("/api/config", profile=profile)[1][field], False)
        finally:
            self.server.mock_config = previous
        text_only = self.request("/api/config", profile="reterminal-sticky-interactive")[1]
        self.assertIn("ha_satellite_status", text_only)
        self.assertNotIn("ha_satellite_allow_start_conversation", text_only)
        self.assertEqual(self.request(
            "/api/config?no_reboot=1", "POST",
            {"ha_satellite_allow_start_conversation": False},
            profile="reterminal-sticky-interactive")[0], 400)

    def test_esphome_key_without_voice(self):
        path = "/api/config?no_reboot=1"
        previous = copy.deepcopy(self.server.mock_config)
        for profile in ("jc4880p433", "jc4880p433-sd"):
            with self.subTest(profile=profile):
                self.server.mock_config = copy.deepcopy(previous)
                try:
                    config = self.request("/api/config", profile=profile)[1]
                    self.assertTrue(config["ha_api_key_set"])
                    self.assertNotIn("ha_assist_transport", config)
                    reveal_headers = {"X-Portal-Key": "reveal"}
                    self.assertEqual(self.request("/api/ha/key", "POST", profile=profile)[0], 403)
                    status, revealed = self.request("/api/ha/key", "POST", profile=profile,
                                                    extra_headers=reveal_headers)
                    self.assertEqual(status, 200)
                    self.assertEqual(revealed["key"], PORTAL.MOCK_HA_KEY)
                    mock_key = "A" * 43 + "="
                    self.assertEqual(self.request(path, "POST", {"ha_api_key": mock_key}, profile=profile)[0], 200)
                    self.assertEqual(self.request(path, "POST", {"ha_api_key": ""}, profile=profile)[0], 200)
                    self.assertEqual(self.request(path, "POST", {"ha_api_key": mock_key, "ha_api_key_clear": True},
                                                  profile=profile)[0], 400)
                    config = self.request("/api/config", profile=profile)[1]
                    self.assertTrue(config["ha_api_key_set"])
                    self.assertEqual(config["ha_api_key"], "")
                    self.assertEqual(self.request("/api/ha/key", "POST", profile=profile,
                                                  extra_headers=reveal_headers)[1]["key"], mock_key)
                    self.assertEqual(self.request(path, "POST", {"ha_api_key_clear": True}, profile=profile)[0], 200)
                    self.assertFalse(self.request("/api/config", profile=profile)[1]["ha_api_key_set"])
                    self.assertEqual(self.request("/api/ha/key", "POST", profile=profile,
                                                  extra_headers=reveal_headers)[0], 503)
                finally:
                    self.server.mock_config = previous
                    self.server.mock_ha_key = PORTAL.MOCK_HA_KEY

        request = Request(self.base + "/api/ha/key", method="POST",
                          headers={"Cookie": "portal_mock_profile=jc4880p433", "X-Portal-Key": "reveal"})
        with urlopen(request, timeout=5) as response:
            self.assertEqual(response.headers["Cache-Control"], "no-store")

    def test_ha_remote_actions(self):
        path = "/api/component/ha-remote-actions/config"
        payload = {"action_format_version": 1, "buttons": [
            {"actions": [{"op": "screen.open", "args": {"target": "pad_1"}}]},
            {"actions": []}, {"actions": []},
        ]}
        nav = self.request("/api/portal/nav")[1]
        actions = next(category for category in nav["categories"] if category["id"] == "actions")
        self.assertIn("ha-remote-actions", [item["id"] for item in actions["items"]])
        self.assertEqual(self.request("/api/section/ha-remote-actions", raw=True)[0], 200)
        self.assertEqual(self.request(path)[1]["buttons"], [{"actions": []}] * 3)
        self.assertEqual(self.request(path, "POST", payload)[0], 200)
        self.assertEqual(self.request(path)[1]["buttons"], payload["buttons"])
        invalid = copy.deepcopy(payload)
        invalid["buttons"][0]["actions"] = [{"type": "screen"}]
        self.assertEqual(self.request(path, "POST", invalid)[0], 400)
        self.assertEqual(self.request(path)[1]["buttons"], payload["buttons"])
        self.server.scenario = "save-error"
        self.assertEqual(self.request(path, "POST", payload)[0], 503)
        self.assertEqual(self.request(path)[1]["buttons"], payload["buttons"])
        for profile in ("firebeetle2-esp32c6-aht10", "reterminal-e1003-frame"):
            self.assertEqual(self.request(path, profile=profile)[0], 404)
            self.assertEqual(self.request(path, "POST", payload, profile=profile)[0], 404)
            self.assertEqual(self.request("/api/section/ha-remote-actions", profile=profile, raw=True)[0], 404)

    def test_ha_preview_navigation_and_status(self):
        profiles = {
            "firebeetle2-esp32c6-aht10": ["ha-overview", "ha-connection"],
            "speaker-only-preview": ["ha-overview", "ha-connection"],
            "jc4880p433": ["ha-overview", "ha-connection", "ha-camera"],
            "esp32-p4-lcd4b-sd": ["ha-overview", "ha-connection", "ha-voice"],
            "esp32-p4-lcd4b": ["ha-overview", "ha-connection", "ha-voice"],
            "jc3248w535": ["ha-overview", "ha-connection"],
            "reterminal-e1003-frame": ["ha-overview", "ha-connection"],
        }
        for profile, expected in profiles.items():
            with self.subTest(profile=profile):
                nav = self.request("/api/portal/nav", profile=profile)[1]
                category = next(category for category in nav["categories"] if category["id"] == "home-assistant")
                self.assertEqual([item["id"] for item in category["items"]], expected)
                for fragment in expected:
                    self.assertEqual(self.request("/api/section/" + fragment, profile=profile, raw=True)[0], 200)
                for fragment in set(("ha-voice", "ha-camera")) - set(expected):
                    self.assertEqual(self.request("/api/section/" + fragment, profile=profile, raw=True)[0], 404)
        profile = "jc4880p433"
        for state, expected in (("waiting", "Waiting"), ("connected", "Connected"),
                                ("unpaired", "Ready to add in Home Assistant.")):
            with self.subTest(state=state):
                headers = {"Cookie": "portal_mock_profile=" + profile + "; portal_mock_ha_state=" + state}
                config = self.request("/api/config", profile=profile, extra_headers=headers)[1]
                self.assertIn(expected, config["ha_api_status"])
                self.assertEqual(config["ha_api_key"], "")
                if state == "unpaired":
                    self.assertFalse(config["ha_api_key_set"])

        previous = copy.deepcopy(self.server.mock_config)
        try:
            self.server.mock_config["ha_api_key_set"] = False
            headers = {"Cookie": "portal_mock_profile=" + profile + "; portal_mock_ha_state=connected"}
            config = self.request("/api/config", profile=profile, extra_headers=headers)[1]
            self.assertFalse(config["ha_api_key_set"])
            self.assertEqual(config["ha_api_status"], "Connected to Home Assistant.")
        finally:
            self.server.mock_config = previous

    def test_asset_cache_policy(self):
        for path in ("/", "/portal.js?v=dev-mock", "/portal-all.css?v=dev-mock",
                     "/portal-live-microphone.js?v=dev-mock", "/api/section/welcome"):
            with urlopen(self.base + path, timeout=5) as response:
                self.assertEqual(response.status, 200)
                self.assertEqual(response.headers["Cache-Control"], "no-cache")
                response.read()

    def test_file_manager_capabilities_paging_and_download_fixture(self):
        self.server.mock_directories.update({"/z-folder", "/a-folder"})
        self.server.mock_file_data["/zeta.txt"] = b"zeta"
        self.server.mock_file_data["/Alpha.txt"] = b"alpha"
        self.server.mock_file_data["/a-folder/inside.txt"] = b"inside"
        self.server.mock_file_modified["/zeta.txt"] = 1766100100

        status, capabilities = self.request("/api/files/storage/capabilities")
        self.assertEqual(status, 200)
        self.assertEqual(capabilities["page_size"], PORTAL.FILE_MANAGER_PAGE_SIZE)
        self.assertTrue(capabilities["operations"]["download"])
        self.assertTrue(capabilities["operations"]["upload"])
        self.assertTrue(capabilities["operations"]["create_folder"])
        self.assertTrue(capabilities["operations"]["delete_file"])
        self.assertTrue(capabilities["operations"]["delete_folder"])

        status, page = self.request("/api/files/storage/entries?path=%2F&sort=name&order=asc")
        self.assertEqual(status, 200)
        self.assertEqual([entry["name"] for entry in page["entries"]],
                         ["a-folder", "camera", "config", "fonts", "images", "media", "sounds",
                          "z-folder", "Alpha.txt", "zeta.txt"])
        self.assertEqual(page["next_cursor"], None)

        status, files = self.request("/api/files/storage/entries?path=%2Fa-folder")
        self.assertEqual(status, 200)
        self.assertEqual(files["entries"][0]["path"], "/a-folder/inside.txt")

        status, body = self.request("/api/files/storage/file?path=%2Fzeta.txt", raw=True)
        self.assertEqual(status, 200)
        self.assertEqual(body, "zeta")
        status, error = self.request("/api/files/storage/entries?path=%2F&cursor=invalid")
        self.assertEqual(status, 400)
        self.assertFalse(error["success"])

        for index in range(101):
            self.server.mock_file_data[f"/page-{index:03}.txt"] = b"x"
        status, first = self.request("/api/files/storage/entries?path=%2F&sort=name&order=asc")
        self.assertEqual(status, 200)
        self.assertEqual(len(first["entries"]), PORTAL.FILE_MANAGER_PAGE_SIZE)
        self.assertEqual((first["total_entries"], first["total_files"]), (111, 103))
        self.assertIsNotNone(first["next_cursor"])
        next_query = urlencode({"path": "/", "sort": "name", "order": "asc",
                                "cursor": first["next_cursor"]})
        status, second = self.request("/api/files/storage/entries?" + next_query)
        self.assertEqual(status, 200)
        self.assertEqual(len(second["entries"]), 11)
        self.assertEqual((second["total_entries"], second["total_files"]), (111, 103))
        self.assertIsNone(second["next_cursor"])
        mismatch_query = urlencode({"path": "/", "sort": "modified", "order": "asc",
                                    "cursor": first["next_cursor"]})
        self.assertEqual(self.request("/api/files/storage/entries?" + mismatch_query)[0], 400)
        del self.server.mock_file_data[first["entries"][-1]["path"]]
        self.assertEqual(self.request("/api/files/storage/entries?" + next_query)[1]["entries"],
                         second["entries"])

    def test_file_manager_storage_mutations(self):
        create = "/api/files/storage/directory?path=%2Fnew"
        self.assertEqual(self.request(create, "POST")[0], 201)
        self.assertEqual(self.request(create, "POST")[0], 409)
        self.assertEqual(self.request("/api/files/storage/directory?path=%2Fmissing%2Fchild", "POST")[0], 404)
        self.assertEqual(self.request("/api/files/storage/directory?path=%2F", "DELETE")[0], 400)
        self.assertEqual(self.request(create, "DELETE")[0], 400)
        self.assertEqual(self.request("/api/files/images/directory?path=%2Fimages%2Fnew", "POST")[0], 405)
        self.server.mock_file_data["/new/one.txt"] = b"one"
        self.server.mock_directories.add("/new/nested")
        self.server.mock_file_data["/new/nested/two.txt"] = b"two"
        self.assertEqual(self.request("/api/files/storage/file?path=%2Fnew%2Fone.txt", "DELETE")[0], 200)
        self.assertEqual(self.request("/api/files/storage/file?path=%2Fnew%2Fone.txt", "DELETE")[0], 404)
        self.assertEqual(self.request(create + "&recursive=1", "DELETE")[0], 200)
        self.assertNotIn("/new/nested", self.server.mock_directories)
        self.assertNotIn("/new/nested/two.txt", self.server.mock_file_data)

    def test_file_manager_concurrent_mutations_and_invalid_delete(self):
        started = threading.Event()
        finish = threading.Event()
        original = PORTAL.PortalHandler._file_manager_mutate_locked

        def hold_mutation(handler, route, query, method):
            started.set()
            if not finish.wait(timeout=5):
                raise TimeoutError("Timed out waiting to finish the file mutation")
            return original(handler, route, query, method)

        with patch.object(PORTAL.PortalHandler, "_file_manager_mutate_locked", hold_mutation):
            with ThreadPoolExecutor(max_workers=1) as executor:
                first = executor.submit(self.request, "/api/files/storage/directory?path=%2Ffirst", "POST")
                try:
                    self.assertTrue(started.wait(timeout=5), "File mutation did not start")
                    busy = self.request("/api/files/storage/directory?path=%2Fsecond", "POST",
                                        wait_for_file_manager=False)
                    self.assertEqual(busy[0], 503)
                    invalid = self.request("/api/files/storage/directory?path=%2Ffirst", "DELETE",
                                           wait_for_file_manager=False)
                    self.assertEqual(invalid[0], 400)
                finally:
                    finish.set()
                self.assertEqual(first.result(timeout=5)[0], 201)

    def test_file_manager_storage_upload_round_trip_and_duplicates(self):
        target = "/api/files/storage/file?path=%2Fconfig%2Fdevice.json"
        self.assertEqual(self.request(target, "POST", b"replacement",
                                      content_type="application/octet-stream")[0], 409)
        self.assertEqual(self.server.mock_file_data["/config/device.json"], b'{"name":"Mock device"}')
        target = "/api/files/storage/file?path=%2Fnew.txt"
        self.assertEqual(self.request(target, "POST", b"hello", content_type="application/octet-stream")[0], 201)
        self.assertEqual(self.request(target, raw=True)[1], "hello")
        self.assertEqual(self.request(target, "POST", b"other", content_type="application/octet-stream")[0], 409)
        self.assertEqual(self.request(target, raw=True)[1], "hello")
        self.assertEqual(self.request("/api/files/storage/file?path=%2Fempty", "POST", b"",
                                      content_type="application/octet-stream")[0], 201)

    def test_file_manager_image_upload_validation_and_scope(self):
        target = "/api/files/images/file?path=%2Fimages%2Fnew.jpg"
        self.assertEqual(self.request(target, "POST", b"invalid", content_type="application/octet-stream")[0], 400)
        jpeg = b"\xff\xd8\xfftest\xff\xd9"
        self.assertEqual(self.request(target, "POST", jpeg, content_type="application/octet-stream")[0], 201)
        self.assertEqual(self.request(target, "POST", jpeg, content_type="application/octet-stream")[0], 409)
        self.assertEqual(self.request("/api/files/images/file?path=%2Fimages%2Falbum%2Fnew.jpg", "POST", jpeg,
                                      content_type="application/octet-stream")[0], 405)
        self.assertEqual(self.request(target, "DELETE")[0], 200)

    def test_file_manager_provider_capabilities_and_pages(self):
        matrix = {
            "music": ("/media", True, True, False, False, False),
            "images": ("/images", True, True, False, False, False),
            "fonts": ("/fonts", True, False, False, False, False),
            "sounds": ("/sounds", True, False, False, False, True),
            "storage": ("/", True, True, True, True, False),
        }
        for provider, (root, upload, browse, mkdir, rmdir, play) in matrix.items():
            with self.subTest(provider=provider):
                descriptor = self.request(f"/api/files/{provider}/capabilities")[1]
                self.assertEqual(set(descriptor), {
                    "id", "root", "default_sort", "default_order", "page_size", "sorts",
                    "naming", "path_max_bytes", "accepted_extensions", "max_upload_bytes",
                    "available_bytes", "operations", "runtime_catalog_limit", "runtime_catalog_label",
                    *({"warning"} if provider == "storage" else set()),
                })
                self.assertEqual(set(descriptor["naming"]),
                                 {"mode", "required_extension", "pattern", "max_name_bytes"})
                self.assertEqual(descriptor["root"], root)
                if provider in ("music", "images"):
                    self.assertGreater(descriptor["runtime_catalog_limit"], 0)
                    self.assertEqual(self.request(f"/api/files/{provider}/entries")[1]["warnings"], [])
                if provider in ("fonts", "sounds"):
                    self.assertEqual(descriptor["naming"]["pattern"],
                                     "^[a-z0-9_-]{1,31}$" if provider == "fonts"
                                     else "^[a-zA-Z0-9_-]{1,31}$")
                    self.assertEqual(descriptor["naming"]["required_extension"],
                                     ".ttf" if provider == "fonts" else ".mp3")
                self.assertEqual([descriptor["operations"][name] for name in
                                  ("upload", "browse_folders", "create_folder", "delete_folder", "play")],
                                 [upload, browse, mkdir, rmdir, play])
                self.assertTrue(descriptor["operations"]["delete_file"])
                self.assertTrue(descriptor["operations"]["download"])
        for provider in ("images", "fonts", "sounds"):
            first = self.request(f"/api/files/{provider}/entries")[1]
            self.assertEqual(len(first["entries"]), 100)
            self.assertIsNotNone(first["next_cursor"])
            second = self.request(f"/api/files/{provider}/entries?" + urlencode({"cursor": first["next_cursor"]}))[1]
            self.assertTrue(second["entries"])
            self.assertEqual(len(first["entries"]) + len(second["entries"]), first["total_entries"])
            self.assertEqual(len({entry["path"] for entry in first["entries"] + second["entries"]}),
                             first["total_entries"])
            if provider in ("fonts", "sounds"):
                self.assertTrue(all(entry["asset_id"] == entry["name"].rsplit(".", 1)[0]
                                    for entry in first["entries"] + second["entries"]))
        for provider in ("music", "images", "sounds", "snapshots"):
            self.assertEqual(self.request(f"/api/files/{provider}/capabilities", profile="jc3248w535")[0], 404)
        self.assertEqual(self.request("/api/files/fonts/capabilities", profile="reterminal-e1003-frame")[0], 404)
        self.assertEqual(self.request("/api/files/unknown/entries")[0], 404)

    def test_file_manager_ordering_scope_and_mutations(self):
        self.server.mock_directories.update({"/media/folder", "/media/another"})
        self.server.mock_file_data.update({"/media/Alpha.mp3": b"ID3a", "/media/alpha.mp3": b"ID3b",
                                           "/media/zeta.mp3": b"ID3c", "/media/ignore.txt": b"x"})
        self.server.mock_file_modified.update({"/media/Alpha.mp3": 20, "/media/alpha.mp3": 20,
                                               "/media/zeta.mp3": 10})
        expected = {
            ("name", "asc"): ["another", "folder", "Alpha.mp3", "alpha.mp3", "example.mp3", "zeta.mp3"],
            ("name", "desc"): ["folder", "another", "zeta.mp3", "example.mp3", "Alpha.mp3", "alpha.mp3"],
            ("modified", "asc"): ["another", "folder", "zeta.mp3", "Alpha.mp3", "alpha.mp3", "example.mp3"],
            ("modified", "desc"): ["another", "folder", "Alpha.mp3", "alpha.mp3", "zeta.mp3", "example.mp3"],
        }
        for (sort, order), names in expected.items():
            result = self.request("/api/files/music/entries?" + urlencode({"sort": sort, "order": order}))[1]
            self.assertEqual([entry["name"] for entry in result["entries"]], names)
            self.assertEqual((result["total_entries"], result["total_files"]), (6, 4))
        folder = self.request("/api/files/music/entries?path=/media/folder")[1]
        self.assertFalse(folder["operations"]["upload"])
        upload = lambda path, data: self.request(path, "POST", data, content_type="application/octet-stream")[0]
        self.assertEqual(upload("/api/files/music/file?path=/media/folder/a.mp3", b"ID3x"), 405)
        self.assertEqual(upload("/api/files/music/file?path=/media/new.mp3", b"ID3x"), 201)
        self.assertEqual(upload("/api/files/music/file?path=/media/new.mp3", b"ID3x"), 409)
        self.assertEqual(upload("/api/files/sounds/file?path=/sounds/Alert.mp3", b"bad"), 400)
        self.assertEqual(upload("/api/files/sounds/file?path=/sounds/Alert.mp3", b"ID3x"), 201)
        self.assertEqual(self.request("/api/sounds/play?name=Alert", "POST"), (200, {"status": "ok"}))
        self.assertEqual(self.request("/api/sounds/play?name=alert", "POST")[0], 404)
        self.assertEqual(upload("/api/files/sounds/file?path=/sounds/sub/Alert.mp3", b"ID3x"), 400)
        self.assertEqual(self.request("/api/files/music/file?path=/images/background.png", raw=True)[0], 400)
        self.assertEqual(self.request("/api/files/music/directory?path=/media/folder&recursive=1", "DELETE")[0], 405)

    def test_file_manager_skips_invalid_entries_and_streams_upload(self):
        self.server.mock_file_data["/fonts/Invalid.ttf"] = b"x"
        self.server.mock_file_data["/fonts/.upload-part.tmp"] = b"x"
        self.server.mock_file_data["/fonts/not-a-font.txt"] = b"x"
        self.server.mock_file_data["/fonts/" + "a" * 190 + ".ttf"] = b"x"
        listing = self.request("/api/files/fonts/entries")[1]
        self.assertEqual(listing["skipped_entries"], 2)
        self.assertEqual(listing["total_files"], 105)
        self.assertTrue(listing["warnings"])
        target = "/api/files/storage/file?path=/large.bin"
        content = b"abc123" * 22000
        self.assertEqual(self.request(target, "POST", content, content_type="application/octet-stream")[0], 201)
        self.assertEqual(self.server.mock_file_data["/large.bin"], content)
        self.assertEqual(self.request("/api/files/sounds/file?path=/sounds/big.mp3", "POST",
                                      b"x" * (512 * 1024 + 1), content_type="application/octet-stream")[0], 413)
        self.assertEqual(self.request("/api/files/storage/file?path=/wrong-type", "POST", b"x")[0], 400)
        self.server.mock_directories.remove("/fonts")
        self.assertEqual(self.request("/api/files/fonts/entries")[1]["entries"], [])
        self.assertEqual(self.request("/api/files/fonts/file?path=/fonts/new.ttf", "POST", PORTAL.MOCK_FONT,
                                      content_type="application/octet-stream")[0], 201)
        self.assertIn("/fonts", self.server.mock_directories)

    def test_file_manager_snapshots_and_download_headers(self):
        original_info = PORTAL.PortalHandler._device_info
        def camera_info(handler, include_catalog=False):
            return {**original_info(handler, include_catalog), "has_camera": True}
        with patch.object(PORTAL.PortalHandler, "_device_info", camera_info):
            descriptor = self.request("/api/files/snapshots/capabilities")[1]
            self.assertEqual(set(descriptor), {
                "id", "root", "default_sort", "default_order", "page_size", "sorts",
                "naming", "path_max_bytes", "accepted_extensions", "max_upload_bytes",
                "available_bytes", "operations", "runtime_catalog_limit", "runtime_catalog_label",
            })
            self.assertEqual(set(descriptor["naming"]),
                             {"mode", "required_extension", "pattern", "max_name_bytes"})
            self.assertEqual(descriptor["default_order"], "desc")
            self.assertFalse(descriptor["operations"]["upload"])
            self.assertTrue(descriptor["operations"]["delete_folder"])
            root = self.request("/api/files/snapshots/entries")[1]
            self.assertEqual([(entry["name"], entry["type"]) for entry in root["entries"]],
                             [("20261219", "directory"), ("latest.jpg", "file")])
            self.assertEqual((root["total_entries"], root["total_files"]), (2, 1))
            latest = "/api/files/snapshots/file?path=/camera/latest.jpg"
            with urlopen(self.base + latest + "&download=1", timeout=5) as response:
                self.assertEqual(response.headers.get_content_type(), "image/jpeg")
                self.assertIn("attachment", response.headers["Content-Disposition"])
                self.assertEqual(response.read(), PORTAL.MOCK_SNAPSHOT)
            self.assertEqual(self.request("/api/files/snapshots/file?path=/camera/other.jpg", raw=True)[0], 400)
            self.assertEqual(self.request(latest, "DELETE")[0], 200)
            self.assertEqual(self.request(latest, "DELETE")[0], 404)
            self.assertIn("/camera/20261219/115015.jpg", self.server.mock_file_data)
            self.assertEqual(self.request("/api/files/snapshots/file?path=/camera/20261219/115015.jpg",
                                          "POST", b"x", content_type="application/octet-stream")[0], 405)
            self.assertEqual(self.request("/api/files/snapshots/directory?path=/camera/20261219", "DELETE")[0], 400)
            self.assertEqual(self.request("/api/files/snapshots/directory?path=/camera/20261219&recursive=1",
                                          "DELETE")[0], 200)
            self.assertNotIn("/camera/20261219/115015.jpg", self.server.mock_file_data)
        for provider, path, mime in (("images", "/images/background.png", "image/png"),
                                     ("fonts", "/fonts/sample-000.ttf", "font/ttf"),
                                     ("sounds", "/sounds/Sample-000.mp3", "audio/mpeg")):
            for download in (False, True):
                query = {"path": path, **({"download": "1"} if download else {})}
                with urlopen(self.base + f"/api/files/{provider}/file?" + urlencode(query), timeout=5) as response:
                    self.assertEqual(response.headers.get_content_type(), mime)
                    self.assertEqual(response.headers.get_all("Cache-Control"), ["no-store"])
                    self.assertEqual(response.headers["X-Content-Type-Options"], "nosniff")
                    self.assertEqual("Content-Disposition" in response.headers, download)
                    self.assertEqual(response.read(), self.server.mock_file_data[path])
        self.server.mock_file_data['/quoted "name".txt'] = b"data"
        with urlopen(self.base + "/api/files/storage/file?" +
                     urlencode({"path": '/quoted "name".txt', "download": "1"}), timeout=5) as response:
            self.assertIn('filename="quoted \\"name\\".txt"', response.headers["Content-Disposition"])

    def test_file_manager_legacy_routes_removed(self):
        for path, method in (("/api/music", "GET"), ("/api/images", "GET"), ("/api/fonts/list", "GET"),
                             ("/api/fonts/upload", "POST"), ("/api/fonts", "DELETE"),
                             ("/api/sounds/list", "GET"), ("/api/sounds/upload", "POST"),
                             ("/api/sounds/delete", "DELETE"), ("/api/component/storage/list", "GET"),
                             ("/api/component/storage/file", "GET"), ("/api/component/storage/delete", "POST")):
            self.assertEqual(self.request(path, method, raw=True)[0], 404, (path, method))

    def test_storage_and_image_manager_navigation_fixtures(self):
        nav = self.request("/api/portal/nav")[1]
        item_ids = {item["id"] for category in nav["categories"] for item in category["items"]}
        self.assertIn("storage", item_ids)
        self.assertIn("image-library", item_ids)
        storage_fragment = self.request("/api/section/storage", raw=True)[1]
        self.assertIn('id="file-manager-storage"', storage_fragment)
        image_fragment = self.request("/api/section/image-library", raw=True)[1]
        self.assertIn('id="image-library-files"', image_fragment)

        status, images = self.request("/api/files/images/entries?path=%2Fimages")
        self.assertEqual(status, 200)
        self.assertIn("/images/background.png", [entry["path"] for entry in images["entries"]])
        self.assertIsNotNone(images["next_cursor"])
        config_path = "/api/component/image-library/config"
        config = {"directory": "/images/album", "interval_seconds": 15}
        self.assertEqual(self.request(config_path, "POST", config)[0], 200)
        self.assertEqual(self.request(config_path)[1], config)
        self.assertEqual(self.request(config_path, "POST",
                                      {**config, "directory": "/images/album/nested"})[0], 400)
        for profile, image_enabled in (("esp32-p4-lcd4b-sd", True), ("jc3248w535", False),
                                       ("reterminal-e1003-frame", False)):
            with self.subTest(profile=profile):
                nav = self.request("/api/portal/nav", profile=profile)[1]
                ids = {item["id"] for category in nav["categories"] for item in category["items"]}
                self.assertEqual("image-library" in ids, image_enabled)
                bundle = self.request("/portal.js", profile=profile, raw=True)[1]
                self.assertIn("global.portalFileManagerMount =", bundle)
                self.assertIn("init_storage_fragment", bundle)
                self.assertEqual("window.init_image_library_fragment =" in bundle, image_enabled)
                self.assertEqual(self.request("/api/files/images/capabilities", profile=profile)[0],
                                 200 if image_enabled else 404)

    def test_file_manager_music_and_standalone_asset_navigation(self):
        for profile, enabled in (("esp32-p4-lcd4b-sd", True), ("jc3248w535", False),
                                 ("reterminal-e1003-frame", False)):
            with self.subTest(profile=profile):
                nav = self.request("/api/portal/nav", profile=profile)[1]
                items = [item for category in nav["categories"] for item in category["items"]]
                self.assertEqual(any(item["id"] == "music" for item in items), enabled)
                self.assertEqual(any(item["id"] == "sounds" for item in items), enabled)
                self.assertEqual(self.request("/api/section/music", profile=profile, raw=True)[0],
                                 200 if enabled else 404)
                self.assertEqual("window.init_music_fragment" in self.request(
                    "/portal.js", profile=profile, raw=True)[1], enabled)
                self.assertFalse(any(item["id"] == "camera-snapshots" for item in items))
                self.assertEqual(self.request("/portal-camera.js", profile=profile, raw=True)[0], 404)
        for profile, enabled in (("esp32-p4-lcd4b-sd", True), ("jc3248w535", True),
                                 ("crowpanel-4.2-interactive", False)):
            nav = self.request("/api/portal/nav", profile=profile)[1]
            fonts = next(item for category in nav["categories"] for item in category["items"]
                         if item["id"] == "fonts")
            self.assertEqual(fonts.get("portal_script"), "/portal_fonts.js" if enabled else None)
            self.assertEqual(self.request("/portal_fonts.js", profile=profile, raw=True)[0],
                             200 if enabled else 404)

        original_info = PORTAL.PortalHandler._device_info
        def camera_info(handler, include_catalog=False):
            return {**original_info(handler, include_catalog), "has_camera": True}
        with patch.object(PORTAL.PortalHandler, "_device_info", camera_info):
            nav = self.request("/api/portal/nav")[1]
            snapshots = next(item for category in nav["categories"] for item in category["items"]
                             if item["id"] == "camera-snapshots")
            self.assertEqual(snapshots["portal_script"], "/portal-camera.js")
            self.assertEqual(snapshots["portal_style"], "/portal-camera.css")
            self.assertIn('id="snapshot-file-manager"',
                          self.request("/api/section/camera-snapshots", raw=True)[1])
            self.assertIn("window.init_camera_snapshots_fragment",
                          self.request("/portal-camera.js", raw=True)[1])
            self.assertEqual(self.request("/portal-camera.css", raw=True)[0], 200)
            self.assertEqual(self.request("/api/files/snapshots/capabilities")[0], 200)

    def test_power_savings_capability_and_round_trip(self):
        profile = "reterminal-sticky-interactive"
        self.server.mock_config.pop("auto_shutdown_timeout_seconds", None)
        self.assertEqual(self.request("/api/config", profile=profile)[1]["auto_shutdown_timeout_seconds"], 300)
        for value in ("0", "65535"):
            status, result = self.request("/api/config?no_reboot=1", "POST",
                                          {"auto_shutdown_timeout_seconds": value}, profile=profile)
            self.assertEqual(status, 200)
            self.assertTrue(result["success"])
            self.assertEqual(self.request("/api/config", profile=profile)[1]["auto_shutdown_timeout_seconds"], int(value))
        for value in (-1, 65536, 1.5, True, "", "300s"):
            self.assertEqual(self.request("/api/config", "POST",
                                         {"auto_shutdown_timeout_seconds": value}, profile=profile)[0], 400)
        self.assertNotIn("auto_shutdown_timeout_seconds", self.request("/api/config")[1])
        for selected, enabled in ((profile, True), ("reterminal-e1003-frame", False)):
            nav = self.request("/api/portal/nav", profile=selected)[1]
            entries = [item["id"] for category in nav["categories"] for item in category["items"]]
            self.assertEqual("power-savings" in entries, enabled)
            shell = self.request("/?profile=" + selected, profile=selected, raw=True)[1]
            self.assertEqual('src="/portal_power_savings.js' in shell, enabled)
            expected = 200 if enabled else 404
            self.assertEqual(self.request("/portal_power_savings.js", profile=selected, raw=True)[0], expected)
            self.assertEqual(self.request("/api/section/power-savings", profile=selected, raw=True)[0], expected)
            self.assertEqual(self.request("/api/component/power-savings/activity", "POST",
                                          profile=selected, raw=True)[0], 204 if enabled else 404)
        self.server.mock_config.pop("auto_shutdown_timeout_seconds", None)

    def test_live_microphone_shell_asset(self):
        for profile, enabled in (("esp32-p4-lcd4b", True), ("reterminal-sticky-interactive-sd", True),
                                 ("reterminal-e1003-frame", False)):
            shell = self.request("/?profile=" + profile, profile=profile, raw=True)[1]
            script = 'src="/portal-live-microphone.js'
            self.assertEqual(script in shell, enabled)
            if enabled:
                self.assertLess(shell.index(script), shell.index('src="/portal.js'))
            self.assertEqual(self.request("/portal-live-microphone.js", profile=profile, raw=True)[0],
                             200 if enabled else 404)

    def test_microphone_settings_and_levels_fixture(self):
        config_path = "/api/config?no_reboot=1"
        nav = self.request("/api/portal/nav")[1]
        audio = next(category for category in nav["categories"] if category["id"] == "audio")
        self.assertIn("microphone", [item["id"] for item in audio["items"]])
        self.assertEqual(self.request("/api/section/microphone", raw=True)[0], 200)
        self.assertEqual(self.request("/api/section/microphone", profile="jc3248w535", raw=True)[0], 404)
        self.assertEqual(self.request("/api/section/live-microphone", raw=True)[0], 404)
        self.assertEqual(self.request("/api/config")[1]["microphone_gain_db"], 0)
        self.assertEqual(self.request(config_path, "POST", {"microphone_gain_db": "-12",
                         "microphone_reduce_rumble": True})[0], 200)
        current = self.request("/api/config")[1]
        self.assertEqual(current["microphone_gain_db"], -12)
        self.assertIs(current["microphone_reduce_rumble"], True)
        for invalid in ("1.5", "1x", 25, -13, True):
            self.assertEqual(self.request(config_path, "POST", {"microphone_gain_db": invalid})[0], 400)
        self.assertEqual(self.request(config_path, "POST", {"microphone_reduce_rumble": "true"})[0], 400)
        self.assertEqual(self.request("/api/component/microphone/levels")[0], 403)
        status, data = self.request("/api/component/microphone/levels?state=clipped",
                                    extra_headers={"X-Microphone-Test": "1"})
        self.assertEqual(status, 200)
        self.assertTrue(data["fresh"] and data["input_full_scale"] and data["gain_clipped"])
        self.assertEqual(data["peak"], 32768)

    def test_microphone_live_settings_do_not_persist(self):
        endpoint = "/api/component/microphone/settings"
        self.assertEqual(self.request(endpoint, "PUT", {"microphone_gain_db": 6,
                         "microphone_reduce_rumble": True})[0], 200)
        config = self.request("/api/config")[1]
        self.assertEqual(config["current_microphone_gain_db"], 6)
        self.assertIs(config["current_microphone_reduce_rumble"], True)
        self.assertEqual(config["microphone_gain_db"], 0)
        self.assertIs(config["microphone_reduce_rumble"], False)
        status, levels = self.request("/api/component/microphone/levels",
                                      extra_headers={"X-Microphone-Test": "1"})
        self.assertEqual(status, 200)
        self.assertGreater(levels["peak"], 18000)
        self.assertTrue(levels["gain_clipped"])
        self.assertEqual(self.request("/api/config?no_reboot=1", "POST", {"device_name": "Mock"})[0], 200)
        self.assertEqual(self.request("/api/config")[1]["current_microphone_gain_db"], 6)
        for invalid in ({}, [], {"microphone_gain_db": 25}, {"microphone_reduce_rumble": "true"}):
            self.assertEqual(self.request(endpoint, "PUT", invalid)[0], 400)
        self.assertEqual(self.request("/api/config")[1]["current_microphone_gain_db"], 6)
        self.assertEqual(self.request(endpoint, "PUT", {"microphone_gain_db": 0,
                         "microphone_reduce_rumble": False})[0], 200)
        self.assertEqual(self.request("/api/config")[1]["current_microphone_gain_db"], 0)
        self.assertEqual(self.request(endpoint, "PUT", {"microphone_gain_db": 6},
                                      profile="jc3248w535")[0], 404)

    def test_voice_notes_automatic_processing_fixture(self):
        profile = "reterminal-sticky-interactive-sd"
        base = "/api/component/voice-notes/"
        config_path = "/api/config?no_reboot=1"
        field = "voice_notes_auto_process"
        self.assertNotIn(field, self.request("/api/config", profile="jc3248w535")[1])
        self.assertIs(self.request("/api/config", profile=profile)[1][field], False)
        self.assertEqual(self.request(config_path, "POST", {field: True}, profile=profile)[0], 200)
        self.assertIs(self.request("/api/config", profile=profile)[1][field], True)
        for invalid in ("true", 1, None):
            self.assertEqual(self.request(config_path, "POST", {field: invalid}, profile=profile)[0], 400)
            self.assertIs(self.request("/api/config", profile=profile)[1][field], True)
        status = self.request(base + "status", profile=profile)[1]
        self.assertEqual(status["processing"], {"state": "blocked", "reason": "configuration", "service": "transcription"})
        self.assertEqual(status["transcription"]["retry_status"], "")
        self.assertEqual(status["enrichment"]["retry_status"], "")
        settings = {"voice_notes_transcription_endpoint": "https://example.test", "voice_notes_transcription_deployment": "deployment",
                    "voice_notes_transcription_api_key": "test-key"}
        self.assertEqual(self.request(config_path, "POST", settings, profile=profile)[0], 200)
        self.assertIs(self.request("/api/config", profile=profile)[1][field], True)
        for attribute, value, reason in (
                ("mock_voice_recording", True, "recording"),
                ("mock_voice_resource_available", False, "update"),
                ("mock_voice_online", False, "offline"),
                ("mock_voice_retry", True, "retry")):
            original = getattr(self.server, attribute)
            setattr(self.server, attribute, value)
            self.assertEqual(self.request(base + "status", profile=profile)[1]["processing"],
                             {"state": "waiting", "reason": reason, "service": "transcription"})
            if reason == "offline":
                self.assertEqual(self.request(base + "process?id=0000000100000002", "POST",
                                              profile=profile)[0], 503)
            setattr(self.server, attribute, original)
        self.server.mock_voice_cooldown = True
        self.assertEqual(self.request(base + "process?id=0000000100000002", "POST", profile=profile)[0], 429)
        self.server.mock_voice_cooldown = False
        # Each status poll completes the preceding operation and starts the next oldest note.
        seen = []
        for _ in range(4):
            result = self.request(base + "status", profile=profile)[1]
            seen.append((result["processing"]["state"], result["transcription"]["note_id"]))
        self.assertEqual(seen, [("running", "0000000100000004"), ("running", "0000000100000003"),
                                ("running", "0000000100000002"), ("idle", "0000000100000002")])
        self.assertTrue(all(entry["has_transcript"] for entry in self.request(base + "list", profile=profile)[1]["entries"]))
        self.assertEqual(self.request(config_path, "POST", {field: False, "voice_notes_transcription_api_key": ""},
                                      profile=profile)[0], 200)
        saved = self.request("/api/config", profile=profile)[1]
        self.assertIs(saved[field], False)
        self.assertTrue(saved["voice_notes_transcription_api_key_set"])

    def test_voice_notes_fixture_and_profile_isolation(self):
        profile = "reterminal-sticky-interactive-sd"
        base = "/api/component/voice-notes/"
        clip_id = "0000000100000002"
        for selected, enabled in ((profile, True), ("esp32-p4-lcd4b-sd", True),
                                  ("reterminal-sticky-interactive", False), ("esp32-p4-lcd4b", False),
                                  ("jc3248w535", False)):
            nav = self.request("/api/portal/nav", profile=selected)[1]
            entries = {item["id"] for category in nav["categories"] for item in category["items"]}
            self.assertEqual("voice-notes" in entries, enabled)
            for suffix in ("", "?docs=1"):
                schemes = self.request("/api/bindings" + suffix, profile=selected)[1]["schemes"]
                self.assertEqual(any(scheme["name"] == "voice_note" for scheme in schemes), enabled)
                if enabled:
                    voice = next(scheme for scheme in schemes if scheme["name"] == "voice_note")
                    self.assertTrue({"loaded.transcript", "loaded.summary", "loaded.title",
                                     "latest_transcript.text", "latest_transcript.id"} <= set(voice["keys"]))
            catalog = self.request("/api/info?catalog=1", profile=selected)[1]["catalog"]
            for action_type in ("vnote_record", "vnote_process", "vnote_load", "vnote_delete"):
                self.assertEqual(any(action["type"] == action_type for action in catalog), enabled)
            if enabled:
                recording = next(action for action in catalog if action["type"] == "vnote_record")
                for operation in recording["operations"]:
                    if operation["id"] in ("voice_note.record.save", "voice_note.record.toggle"):
                        option = operation["arguments"][0]
                        self.assertEqual(option["control"],
                                         "hidden" if selected == "reterminal-sticky-interactive-sd" else "checkbox")
                        self.assertFalse(option["default"])
            sources = self.request("/api/info?catalog=1", profile=selected)[1]["list_sources"]
            self.assertEqual(any(source["token"] == "[voice_note:recent_notes]" for source in sources), enabled)
            for path in ("/portal-voice-notes.js", "/api/section/voice-notes",
                         "/api/section/voice-notes-settings"):
                self.assertEqual(self.request(path, profile=selected, raw=True)[0], 200 if enabled else 404)
            self.assertEqual(self.request(base + "list", profile=selected)[0], 200 if enabled else 404)
            config = self.request("/api/config", profile=selected)[1]
            self.assertEqual("voice_notes_auto_process" in config, enabled)
            if enabled:
                status = self.request(base + "status", profile=selected)[1]
                self.assertEqual(status["backend"], "sd_spi" if selected == profile else "sdmmc")
        self.assertEqual(self.request("/api/config?no_reboot=1", "POST",
                                      {"voice_notes_auto_process": True}, profile="esp32-p4-lcd4b-sd")[0], 200)
        self.assertIs(self.request("/api/config", profile="esp32-p4-lcd4b-sd")[1]["voice_notes_auto_process"], True)
        self.assertEqual(self.request("/api/config?no_reboot=1", "POST",
                                      {"voice_notes_auto_process": False}, profile="esp32-p4-lcd4b-sd")[0], 200)

        listing = self.request(base + "list", profile=profile)[1]
        self.assertEqual(listing["entries"][0]["id"], clip_id)
        self.assertEqual(listing["entries"][0]["created_at"], PORTAL.MOCK_NOW_EPOCH)
        self.assertFalse(listing["entries"][0]["has_transcript"])
        self.assertIsNone(self.request(base + "detail?id=" + clip_id, profile=profile)[1]["transcript"])
        self.assertEqual(self.request(base + "process?id=" + clip_id, "POST", profile=profile)[0], 400)
        settings = {"voice_notes_transcription_endpoint": "https://example.test", "voice_notes_transcription_deployment": "deployment",
                    "voice_notes_transcription_api_key": "test-key"}
        self.assertEqual(self.request("/api/config?no_reboot=1", "POST", settings, profile=profile)[0], 200)
        saved = self.request("/api/config", profile=profile)[1]
        self.assertEqual(saved["voice_notes_transcription_endpoint"], "https://example.test/")
        self.assertEqual(saved["voice_notes_transcription_api_key"], "")
        self.assertTrue(saved["voice_notes_transcription_api_key_set"])
        self.assertEqual(self.request("/api/config?no_reboot=1", "POST",
                                     {"voice_notes_transcription_api_key": ""}, profile=profile)[0], 200)
        self.assertTrue(self.request("/api/config", profile=profile)[1]["voice_notes_transcription_api_key_set"])
        self.assertEqual(self.request(base + "process?id=" + clip_id, "POST", profile=profile)[0], 202)
        self.assertEqual(self.request(base + "process?id=" + clip_id, "POST", profile=profile)[0], 409)
        self.server.mock_voice_transcription_started -= 2
        self.assertEqual(self.request(base + "status", profile=profile)[1]["transcription"]["state"], "ready")
        self.assertTrue(self.request(base + "list", profile=profile)[1]["entries"][0]["has_transcript"])
        self.assertTrue(self.request(base + "detail?id=" + clip_id, profile=profile)[1]["transcript"]["text"])
        llm = {"voice_notes_llm_endpoint": "https://llm.example.test", "voice_notes_llm_deployment": "llm",
               "voice_notes_llm_api_key": "llm-test-key"}
        self.assertEqual(self.request("/api/config?no_reboot=1", "POST", llm, profile=profile)[0], 200)
        self.assertEqual(self.request("/api/config?no_reboot=1", "POST",
                                     {"voice_notes_llm_api_key": ""}, profile=profile)[0], 200)
        saved = self.request("/api/config", profile=profile)[1]
        self.assertTrue(saved["voice_notes_llm_api_key_set"])
        self.assertTrue(saved["voice_notes_transcription_api_key_set"])
        self.assertEqual(self.request(base + "process?id=" + clip_id, "POST", profile=profile)[0], 202)
        self.server.mock_voice_transcription_started -= 2
        self.assertEqual(self.request(base + "status", profile=profile)[1]["enrichment"]["state"], "ready")
        detail = self.request(base + "detail?id=" + clip_id, profile=profile)[1]
        self.assertEqual(detail["enrichment"]["title"], "Sample voice note")
        self.assertEqual(self.request(base + "process?id=" + clip_id, "POST", profile=profile)[1]["state"], "unchanged")
        self.assertEqual(self.request(base + "regenerate?id=" + clip_id, "POST", profile=profile)[0], 202)
        self.server.mock_voice_transcription_started -= 2
        self.request(base + "status", profile=profile)
        url = self.base + base + "file?id=" + clip_id
        cookie = {"Cookie": "portal_mock_profile=" + profile}
        with urlopen(Request(url, headers=cookie)) as response:
            data = response.read()
            self.assertEqual(response.headers.get_content_type(), "audio/wav")
        self.assertEqual(data[:4], b"RIFF")
        self.assertEqual(len(data), listing["entries"][0]["size_bytes"])
        for header, expected, content_range in (
                ("bytes=0-9", data[:10], f"bytes 0-9/{len(data)}"),
                ("bytes=-4", data[-4:], f"bytes {len(data)-4}-{len(data)-1}/{len(data)}")):
            with urlopen(Request(url, headers={**cookie, "Range": header})) as response:
                self.assertEqual(response.status, 206)
                self.assertEqual(response.headers["Content-Range"], content_range)
                self.assertEqual(response.read(), expected)
        with self.assertRaises(HTTPError) as raised:
            urlopen(Request(url, headers={**cookie, "Range": "bytes=99999-"}))
        with raised.exception as response:
            self.assertEqual(response.code, 416)
            self.assertEqual(response.headers["Content-Range"], f"bytes */{len(data)}")
        self.assertEqual(self.request(base + "delete?id=" + clip_id, "DELETE", profile=profile)[0], 200)
        self.assertNotIn(clip_id, [entry["id"] for entry in self.request(base + "list", profile=profile)[1]["entries"]])
        self.assertEqual(self.request(base + "file?id=" + clip_id, profile=profile)[0], 404)

    def test_bthome_capability_validation_save_reload_and_failure(self):
        profile = "reterminal-sticky-interactive"
        status, config = self.request("/api/config", profile=profile)
        self.assertEqual(status, 200)
        self.assertTrue(config["caps"]["bthome_events"])
        self.assertFalse(config["caps"]["ble_hid"])
        nav = self.request("/api/portal/nav", profile=profile)[1]
        connectivity = next(category for category in nav["categories"] if category["id"] == "connectivity")
        self.assertIn("bluetooth", {item["id"] for item in connectivity["items"]})
        bluetooth = next(item for item in connectivity["items"] if item["id"] == "bluetooth")
        self.assertEqual(bluetooth["portal_script"], "/portal-bluetooth.js")
        self.assertEqual(self.request(bluetooth["portal_script"], profile=profile, raw=True)[0], 200)
        self.assertEqual(self.request(bluetooth["portal_script"], profile="reterminal-e1003-frame", raw=True)[0], 404)
        self.assertEqual(self.request("/api/section/bluetooth", profile=profile, raw=True)[0], 200)
        update = {"bluetooth_tx_power_dbm": "-12", "bthome_event_burst_ms": "900",
                  "bthome_event_adv_interval_ms": "300"}
        self.assertEqual(self.request("/api/config?no_reboot=1", "POST", update, profile=profile)[0], 200)
        saved = self.request("/api/config", profile=profile)[1]
        self.assertEqual(saved["bluetooth_tx_power_dbm"], -12)
        self.assertEqual(saved["bluetooth_active_tx_power_dbm"], 9)
        self.assertEqual(self.request("/api/reboot", "POST", {}, profile=profile)[0], 200)
        self.assertEqual(self.request("/api/config", profile=profile)[1]["bluetooth_active_tx_power_dbm"], -12)
        self.assertEqual(saved["bthome_event_burst_ms"], 900)
        for update in [{"bthome_event_burst_ms": 899}, {"bthome_event_burst_ms": False},
                       {"bthome_event_burst_ms": None}, {"bthome_event_burst_ms": "900junk"},
                       {"bluetooth_tx_power_dbm": 4294967296}, {"bluetooth_tx_power_dbm": None},
                       {"bluetooth_tx_power_dbm": True}, {"bluetooth_tx_power_dbm": " 3"},
                       {"bluetooth_tx_power_dbm": 1}]:
            self.assertEqual(self.request("/api/config", "POST", update, profile=profile)[0], 400)
        self.assertEqual(self.request("/api/config", profile=profile)[1]["bthome_event_burst_ms"], 900)
        self.server.scenario = "save-error"
        self.assertEqual(self.request("/api/config", "POST", {"bthome_event_burst_ms": 1000}, profile=profile)[0], 500)
        self.assertEqual(self.request("/api/config", profile=profile)[1]["bthome_event_burst_ms"], 900)
        self.server.scenario = "normal"
        for disabled in ("esp32-p4-lcd4b", "reterminal-e1003-frame"):
            config = self.request("/api/config", profile=disabled)[1]
            self.assertFalse(config["caps"]["bthome_events"])
            self.assertNotIn("bthome_event_burst_ms", config)
            nav = self.request("/api/portal/nav", profile=disabled)[1]
            self.assertNotIn("bluetooth", {item["id"] for category in nav["categories"] for item in category["items"]})
            self.assertEqual(self.request("/api/section/bluetooth", profile=disabled, raw=True)[0], 404)
            self.assertNotIn("bluetooth_tx_power_dbm", config)
            self.assertEqual(self.request("/api/config", "POST", {"bluetooth_tx_power_dbm": 3}, profile=disabled)[0], 400)
            self.assertEqual(self.request("/api/config", "POST", {"bthome_event_burst_ms": 350}, profile=disabled)[0], 400)

    def test_production_bundles_and_binding_templates(self):
        status, bundle = self.request("/portal.js", raw=True)
        self.assertEqual(status, 200)
        self.assertIn("async function padInit()", bundle)
        self.assertLess(bundle.index("function actionEditorHTML("), bundle.index("async function padInit()"))
        self.assertNotIn("portal_shutter", bundle)
        self.assertIn("function haBindingBuilderHTML(", bundle)
        for profile, display in (("jc3248w535", True), ("reterminal-e1003-frame", False)):
            other_bundle = self.request("/portal.js", profile=profile, raw=True)[1]
            self.assertEqual("function showBindingHelp(" in other_bundle, display)
            self.assertEqual("function haBindingBuilderHTML(" in other_bundle, display)
            self.assertEqual("function bindingSourcePickerHTML(" in other_bundle, display)
            self.assertNotIn("const mqttBindingProvider =", other_bundle)
            other_styles = self.request("/portal-all.css", profile=profile, raw=True)[1]
            self.assertEqual(".binding-docs-overlay" in other_styles, display)
            self.assertEqual(".binding-builder-step" in other_styles, display)
            self.assertEqual(".pad-button-builder-entry" in other_styles, display)
            self.assertEqual("const catalogButtonBuilderProvider =" in other_bundle, display)
            self.assertNotIn("const mqttButtonBuilderProvider =", other_bundle)
            for suffix in ("", "?docs=1"):
                other_schema = self.request("/api/bindings" + suffix, profile=profile)[1]
                self.assertNotIn("ha", {scheme["name"] for scheme in other_schema["schemes"]})
        status, schema = self.request("/api/bindings")
        self.assertEqual(status, 200)
        self.assertIn("ha", {scheme["name"] for scheme in schema["schemes"]})
        self.assertNotIn("mqtt", {scheme["name"] for scheme in schema["schemes"]})
        status, styles = self.request("/portal-all.css", raw=True)
        self.assertEqual(status, 200)
        headless_styles = self.request("/portal-all.css", profile="reterminal-e1003-frame", raw=True)[1]
        for filename in ("portal_widget_bar_chart.css", "portal_widget_gamepad_button.css"):
            widget_styles = (ROOT / "src/app/web" / filename).read_text().strip()
            self.assertIn(widget_styles, styles)
            self.assertNotIn(widget_styles, headless_styles)

    def test_idle_browser_connection_does_not_block_requests(self):
        with socket.create_connection(("127.0.0.1", self.server.server_port), timeout=5):
            status, config = self.request("/api/config")
            self.assertEqual(status, 200)
            self.assertEqual(config["device_name"], "Mock")

    def test_manual_sleep_does_not_change_saved_configuration(self):
        before = copy.deepcopy(self.server.mock_config)
        status, result = self.request("/api/sleep?seconds=5", method="POST")
        self.assertEqual(status, 200)
        self.assertTrue(result["success"])
        self.assertEqual(self.server.mock_config, before)
        self.assertEqual(self.request("/api/sleep?seconds=0", method="POST")[0], 400)
        self.assertEqual(self.request("/api/sleep?seconds=65535", method="POST")[0], 200)
        self.assertEqual(self.request("/api/sleep?seconds=65536", method="POST")[0], 400)

    def test_external_data_round_trip_and_partial_updates(self):
        source = {"name": "weather", "url": "https://example.test/data?location=pelt", "refresh_seconds": 1}
        self.assertEqual(self.request("/api/config?no_reboot=1", method="POST",
                                      body={"external_data": [source]})[0], 200)
        config = self.request("/api/config")[1]
        self.assertEqual(config["external_data"][0]["url"], source["url"])
        self.assertEqual(config["external_data"][0]["refresh_seconds"], 1)
        resolved = self.request("/api/pad/resolve", method="POST", body={"bindings": [
            "[ext:weather;current.temperature|missing]",
            "[ext:weather;missing|not found]",
            "[ext:weather;.@state|missing]"
        ]})[1]["resolved"]
        self.assertEqual([entry["value"] for entry in resolved], ["21.3", "not found", "healthy"])
        source["name"] = "renamed"
        source["refresh_seconds"] = 120
        self.assertEqual(self.request("/api/config?no_reboot=1", method="POST",
                                      body={"external_data": [source]})[0], 200)
        self.assertEqual(self.request("/api/config?no_reboot=1", method="POST",
                                      body={"device_name": "Mock"})[0], 200)
        config = self.request("/api/config")[1]
        self.assertEqual({key: config["external_data"][0][key] for key in source}, source)
        for invalid in [{"name": "renamed"}, {"name": "renamed", "url": ""},
                        {"name": "renamed", "url": source["url"], "refresh_seconds": 0},
                        {"name": "renamed", "url": None}]:
            self.assertEqual(self.request("/api/config?no_reboot=1", method="POST",
                                          body={"external_data": [invalid]})[0], 400)
        self.assertEqual(self.request("/api/config")[1]["external_data"][0]["url"], source["url"])
        self.assertEqual(self.request("/api/config?no_reboot=1", method="POST", body={"external_data": []})[0], 200)
        self.assertEqual(self.request("/api/config")[1]["external_data"], [])
        self.assertEqual(self.request("/api/section/external-data", profile="reterminal-e1003-frame", raw=True)[0], 404)

    def test_wifi_setup_config_fixture(self):
        status, config = self.request("/api/config")
        self.assertEqual(status, 200)
        self.assertEqual(config["wifi_failure_mode"], "ap")
        self.assertEqual(config["ap_password"], "")

        status, _ = self.request("/api/config?no_reboot=1", method="POST",
            body={"wifi_failure_mode": "offline", "ap_password": "share-me-123"})
        self.assertEqual(status, 200)
        saved = self.request("/api/config")[1]
        self.assertEqual(saved["wifi_failure_mode"], "offline")
        self.assertEqual(saved["ap_password"], "share-me-123")

        status, _ = self.request("/api/config?no_reboot=1", method="POST",
            body={"wifi_failure_mode": "ap", "ap_password": ""})
        self.assertEqual(status, 200)
        cleared = self.request("/api/config")[1]
        self.assertEqual(cleared["wifi_failure_mode"], "ap")
        self.assertEqual(cleared["ap_password"], "")

    def test_ha_lookup_jobs(self):
        config = self.request("/api/config")[1]
        self.assertTrue(config["caps"]["ha_live"])
        self.assertEqual(config["ha_url"], "http://ha.example.test")
        self.assertTrue(config["ha_token_set"])
        self.assertEqual(config["ha_token"], "")
        self.assertNotIn("capabilities", config)
        headless_config = self.request("/api/config", profile="reterminal-e1003-frame")[1]
        self.assertFalse(headless_config["caps"]["ha_live"])
        status, started = self.request("/api/ha/lookup?query=living")
        self.assertEqual(status, 202)
        status, matches = self.request("/api/ha/lookup?job=" + str(started["job"]))
        self.assertEqual(status, 200)
        self.assertEqual(len(matches["entities"]), 2)
        self.assertFalse(matches["more"])
        started = self.request("/api/ha/lookup?entity=sensor.living_room_temperature")[1]
        temperature = self.request("/api/ha/lookup?job=" + str(started["job"]))[1]
        self.assertEqual(temperature["state"], "21.37")
        self.assertEqual(temperature["unit"], "\u00b0C")
        started = self.request("/api/ha/lookup?entity=light.kitchen")[1]
        detail = self.request("/api/ha/lookup?job=" + str(started["job"]))[1]
        self.assertEqual(detail["state"], "on")
        self.assertIn({"path": "attributes.brightness", "value": "128"}, detail["paths"])
        self.assertEqual(self.request("/api/ha/lookup?job=0")[0], 404)
        started = self.request("/api/ha/lookup?query=nonadmin")[1]
        status, denied = self.request("/api/ha/lookup?job=" + str(started["job"]))
        self.assertEqual(status, 403)
        self.assertIn("administrator", denied["error"])
        self.assertEqual(self.request("/api/ha/lookup?entity=light.kitchen")[0], 202)
        self.assertEqual(self.request("/api/ha/lookup?query=ab")[0], 400)
        self.assertEqual(self.request("/api/ha/lookup?query=living", profile="reterminal-e1003-frame")[0], 404)
        self.server.scenario = "load-error"
        started = self.request("/api/ha/lookup?query=living")[1]
        self.assertEqual(self.request("/api/ha/lookup?job=" + str(started["job"]))[0], 503)

    def test_widget_manifest(self):
        widgets = load_widgets()
        self.assertEqual(portal_assets(widgets, "js").count("portal_widget_inputs.js"), 1)
        waveform = next(widget for widget in widgets if widget["type"] == "waveform")
        self.assertEqual(waveform["portal"]["js"], "portal_widget_waveform.js")
        firmware_only = [{key: value for key, value in waveform.items() if key != "portal"}]
        self.assertEqual(portal_assets(firmware_only, "js"), [])
        validate_editors(widgets)
        with self.assertRaisesRegex(ValueError, "registration mismatch"):
            validate_editors([{**widgets[0], "type": "mismatched_type"}])
        includes = firmware_includes(widgets)
        for kind, gates in {
            "mousepad": ["HAS_DISPLAY", "HAS_TOUCH"],
            "camera_preview": ["HAS_DISPLAY", "HAS_CAMERA"],
            "external": ["HAS_DISPLAY", "HAS_NATIVE_EXTENSIONS"],
            "waveform": ["HAS_DISPLAY", "IS_SHUTTER_TESTER"],
        }.items():
            widget = next(widget for widget in widgets if widget["type"] == kind)
            self.assertEqual(widget["gates"], gates)
            condition = " && ".join(gates)
            if kind == "mousepad":
                self.assertEqual(widget["any_gates"], ["HAS_USB_HID", "HAS_BLE_HID"])
                condition += " && (HAS_USB_HID || HAS_BLE_HID)"
            self.assertIn(f"#if {condition}\n#include \"{widget['source']}\"", includes)
        template = next(widget for widget in widgets if widget["type"] == "template")
        self.assertEqual(template["gates"], ["HAS_DISPLAY", "HAS_PSRAM", "HAS_FILESYSTEM"])
        self.assertEqual(template["portal"]["condition"], "HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM")
        self.assertIn(
            '#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM\n#include "widgets/template_widget.cpp"',
            includes,
        )
        self.assertIn("portal_widget_template.js", portal_assets(widgets, "js"))
        invalid = [
            widgets + [widgets[0]],
            [{**widgets[0], "gates": ["HAS_MISSPELLED_FLAG"]}],
            [{**widgets[0], "any_gates": ["HAS_MISSPELLED_FLAG"]}],
            [{**widgets[0], "source": "widgets/missing_widget.cpp"}],
            [{**widgets[0], "portal": {**widgets[0]["portal"], "html": "_missing.html"}}],
            [{**widgets[0], "portal": {"label": "Missing", "js": "portal_widget_table.js"}}],
        ]
        with tempfile.TemporaryDirectory() as directory:
            manifest = Path(directory) / "manifest.json"
            for entries in invalid:
                with self.subTest(entries=entries):
                    manifest.write_text(json.dumps(entries))
                    with self.assertRaises(ValueError):
                        load_widgets(manifest)

    def test_manifest_selector_and_partials(self):
        class WidgetParser(HTMLParser):
            def __init__(self):
                super().__init__()
                self.ids = []
                self.types = []
                self.in_selector = False

            def handle_starttag(self, tag, attrs):
                attrs = dict(attrs)
                if "id" in attrs:
                    self.ids.append(attrs["id"])
                if tag == "select":
                    self.in_selector = attrs.get("id") == "pad-edit-widget-type"
                if tag == "option" and self.in_selector and attrs.get("value"):
                    self.types.append(attrs["value"])

            def handle_endtag(self, tag):
                if tag == "select":
                    self.in_selector = False

        parser = WidgetParser()
        parser.feed(self.request("/api/section/pad-editor", raw=True)[1])
        widgets = portal_widgets(load_widgets(), {
            "HAS_DISPLAY", "HAS_TOUCH", "HAS_PSRAM", "HAS_FILESYSTEM",
            "HAS_FACE_WIDGET", "HAS_PROGRESS_WIDGET", "HAS_STATE_ICON_WIDGET",
            "HAS_NATIVE_EXTENSIONS", "HAS_USB_HID", "HAS_HA_VOICE"
        })
        self.assertEqual(parser.types, [widget["type"] for widget in widgets])
        self.assertEqual(len(parser.ids), len(set(parser.ids)), "Duplicate mounted control IDs")
        for widget in widgets:
            partial = WidgetParser()
            partial.feed((ROOT / "src/app/web" / widget["portal"]["html"]).read_text())
            for identifier in partial.ids:
                self.assertIn(identifier, parser.ids)

        no_touch = self.request("/api/section/pad-editor", profile="crowpanel-4.2-interactive", raw=True)[1]
        self.assertNotIn('id="pad-edit-mousepad-widget-option"', no_touch)
        self.assertNotIn('id="pad-edit-gamepad_stick-widget-option"', no_touch)

    def test_audio_amplifier_config(self):
        previous = copy.deepcopy(self.server.mock_config)
        try:
            config = self.request("/api/config")[1]
            self.assertTrue(config["caps"]["audio_amplifier_mute"])
            self.assertTrue(config["audio_idle_mute"])
            self.assertEqual(config["audio_wake_delay_ms"], 120)
            self.assertTrue(self.request("/api/info")[1]["has_audio_amplifier_mute"])
            self.assertEqual(self.request("/api/config?no_reboot=1", method="POST",
                body={"audio_idle_mute": False, "audio_wake_delay_ms": "35"})[0], 200)
            saved = self.request("/api/config")[1]
            self.assertFalse(saved["audio_idle_mute"])
            self.assertEqual(int(saved["audio_wake_delay_ms"]), 35)
            for profile in ("jc3248w535", "crowpanel-4.2-interactive"):
                unsupported = self.request("/api/config", profile=profile)[1]
                self.assertFalse(unsupported["caps"]["audio_amplifier_mute"])
                self.assertNotIn("audio_idle_mute", unsupported)
                self.assertFalse(self.request("/api/info", profile=profile)[1]["has_audio_amplifier_mute"])
        finally:
            self.server.mock_config = previous

    def test_epaper_presentation_config(self):
        profile = "crowpanel-4.2-interactive"
        status, config = self.request("/api/config", profile=profile)
        self.assertEqual(status, 200)
        self.assertEqual(config["epaper_bw_conversion"], "threshold")
        self.assertEqual(config["epaper_bw_threshold"], 128)
        self.assertEqual(config["epaper_vcom_mv"], 0)
        self.assertEqual(config["epaper_default_vcom_mv"], 0)
        self.assertEqual(config["epaper_supported_render_modes"], ["bw"])
        nav = self.request("/api/portal/nav", profile=profile)[1]
        items = [item for category in nav["categories"] for item in category["items"]]
        presentation = next(item for item in items if item["id"] == "epaper-refresh")
        self.assertEqual(self.request(presentation["portal_script"], profile=profile, raw=True)[0], 200)
        self.assertEqual(self.request(presentation["portal_script"], raw=True)[0], 404)
        previous = copy.deepcopy(self.server.mock_config)
        try:
            self.assertEqual(self.request("/api/config?no_reboot=1", method="POST",
                body={"epaper_bw_conversion": "blue_noise", "epaper_bw_threshold": "96",
                      "epaper_vcom_mv": "1480"}, profile=profile)[0], 200)
            saved = self.request("/api/config", profile=profile)[1]
            self.assertEqual(saved["epaper_bw_conversion"], "blue_noise")
            self.assertEqual(int(saved["epaper_bw_threshold"]), 96)
            self.assertEqual(int(saved["epaper_vcom_mv"]), 1480)
            lcd = self.request("/api/config")[1]
            self.assertNotIn("epaper_bw_conversion", lcd)
            self.assertNotIn("epaper_bw_threshold", lcd)
            self.assertNotIn("epaper_vcom_mv", lcd)
            self.assertNotIn("epaper_default_vcom_mv", lcd)
        finally:
            self.server.mock_config = previous

    def test_fragment_presentation(self):
        class FragmentParser(HTMLParser):
            def __init__(self):
                super().__init__()
                self.nodes = []
                self.stack = []

            def handle_starttag(self, tag, attrs):
                attributes = dict(attrs)
                node = {"tag": tag, "attrs": attributes,
                        "classes": set(attributes.get("class", "").split()),
                        "parent": self.stack[-1] if self.stack else None}
                self.nodes.append(node)
                if tag not in {"area", "base", "br", "col", "embed", "hr", "img",
                               "input", "link", "meta", "param", "source", "track", "wbr"}:
                    self.stack.append(node)

            def handle_endtag(self, tag):
                for index in range(len(self.stack) - 1, -1, -1):
                    if self.stack[index]["tag"] == tag:
                        del self.stack[index:]
                        break

        def descendants(nodes, parent):
            for node in nodes:
                ancestor = node["parent"]
                while ancestor is not None:
                    if ancestor is parent:
                        yield node
                        break
                    ancestor = ancestor["parent"]

        fragments = list((ROOT / "src/app/web").glob("*.fragment.html"))
        fragments += list((ROOT / "src/app/device_classes").glob("*/web/*.fragment.html"))
        for fragment in fragments:
            with self.subTest(fragment=fragment.name):
                parser = FragmentParser()
                parser.feed(fragment.read_text())
                headers = [node for node in parser.nodes if "section-header" in node["classes"]]
                self.assertTrue(headers)
                for header in headers:
                    headings = [node for node in descendants(parser.nodes, header) if node["tag"] == "h2"]
                    self.assertTrue(headings)
                    for heading in headings:
                        icons = [node for node in descendants(parser.nodes, heading)
                                 if "portal-icon" in node["classes"]]
                        self.assertEqual(len(icons), 1)
                        self.assertEqual(icons[0]["attrs"].get("aria-hidden"), "true")
                panels = [node for node in parser.nodes
                          if node["classes"] & {"card", "portal-section", "pad-workspace"}]
                self.assertTrue(panels, "Every fragment needs a content section")
                if fragment.name == "pad-editor.fragment.html":
                    continue
                for panel in panels:
                    siblings = [other for other in panels if other["parent"] is panel["parent"]]
                    children = list(descendants(parser.nodes, panel))
                    if len(siblings) < 2 or not children:
                        continue
                    self.assertTrue(any(node["tag"] in {"h2", "h3", "h4", "h5", "h6", "summary"}
                                        or "card-header" in node["classes"] for node in children),
                                    "Sibling sections need a title")

    def test_recipe_catalog(self):
        status, catalog = self.request("/api/recipes/catalog")
        self.assertEqual(status, 200)
        alarm = next(recipe for recipe in catalog["recipes"] if recipe["id"] == "alarm-clock")
        self.assertFalse(alarm["provision"]["components"]["alarms"]["1"]["enabled"])
        self.assertEqual(alarm["post_install"]["links"][0]["fragment"], "alarm-schedule")
        info = self.request("/api/info")[1]
        self.assertTrue(info["has_alarm"])
        self.assertTrue(info["has_sound_player"])
        self.assertTrue(info["has_ttf_fonts"])
        self.assertFalse(self.request("/api/info", profile="reterminal-e1003-frame")[1]["has_ttf_fonts"])
        self.assertFalse(self.request("/api/info", profile="jc3248w535")[1]["has_sound_player"])
        self.assertFalse(self.request("/api/info", profile="reterminal-e1003-frame")[1]["has_alarm"])
        nav = self.request("/api/portal/nav")[1]
        pads = next(category for category in nav["categories"] if category["id"] == "pads")
        self.assertIn("recipes", [item["id"] for item in pads["items"]])
        self.assertEqual(self.request("/api/section/recipes", raw=True)[0], 200)
        self.assertEqual(self.request("/api/recipes/catalog", "POST", {"schema": 2})[0], 400)
        self.assertEqual(self.request("/api/recipes/catalog")[1], catalog)
        empty = {"schema": 1, "catalog_version": "test", "recipes": []}
        self.assertEqual(self.request("/api/recipes/catalog", "POST", empty)[0], 200)
        self.assertEqual(self.request("/api/recipes/catalog")[1], empty)
        self.assertEqual(self.request("/api/recipes/catalog", "POST", {**empty, "padding": "x" * 65536})[0], 413)

    def test_font_storage_workflow(self):
        source = (ROOT / "tests/fixtures/BebasNeue.inc").read_text()
        font = bytes(int(value, 16) for value in re.findall(r"0x([0-9a-fA-F]{2})", source))
        target = "/api/files/fonts/file?path=%2Ffonts%2Ftest-font.ttf"
        upload = lambda path, data: self.request(path, "POST", data, content_type="application/octet-stream")[0]
        self.assertEqual(upload(target, font), 201)
        self.assertEqual(self.server.mock_file_data["/fonts/test-font.ttf"], font)
        self.assertEqual(upload(target, font), 409)
        self.assertEqual(upload("/api/files/fonts/file?path=%2Ffonts%2FBad.ttf", font), 400)
        self.assertEqual(upload("/api/files/fonts/file?path=%2Ffonts%2Finvalid.ttf", b"OTTO"), 400)
        self.assertEqual(self.request("/api/files/fonts/entries", profile="reterminal-e1003-frame")[0], 404)
        self.assertEqual(self.request(target, "DELETE")[0], 200)
        self.assertEqual(self.request(target, "DELETE")[0], 404)

    def test_alarms(self):
        status, alarm = self.request("/api/component/alarms/config")
        self.assertEqual(status, 200)
        self.assertFalse(alarm["1"]["enabled"])
        self.assertEqual(alarm["lateness_minutes"], 360)
        for minutes in (0, 360, 10080):
            alarm["lateness_minutes"] = minutes
            self.assertEqual(self.request("/api/component/alarms/config", "POST", alarm)[0], 200)
            self.assertEqual(self.request("/api/component/alarms/config")[1]["lateness_minutes"], minutes)
            self.assertEqual(self.request("/api/component/alarms/status")[1]["lateness_minutes"], minutes)
        for minutes in (-1, 10081, 1.5, True, "360"):
            invalid = copy.deepcopy(alarm)
            invalid["lateness_minutes"] = minutes
            self.assertEqual(self.request("/api/component/alarms/config", "POST", invalid)[0], 400)
        alarm["lateness_minutes"] = 360
        alarm["1"].update(enabled=True, hour=8, on_ring=[{"op": "alarm.tone", "args": {"pattern": "", "volume": 0}}])
        self.assertEqual(self.request("/api/component/alarms/config", "POST", alarm)[0], 200)
        self.assertEqual(self.request("/api/component/alarms/config")[1], alarm)
        invalid = copy.deepcopy(alarm)
        invalid["1"]["on_ring"] = [{"type": "delay", "duration_ms": 10}]
        self.assertEqual(self.request("/api/component/alarms/config", "POST", invalid)[0], 400)
        self.request("/__mock/alarm", "POST", {"state": "ringing", "active_id": 1})
        self.assertEqual(self.request("/api/component/alarms/snooze", "POST", {})[0], 200)
        self.assertEqual(self.request("/api/component/alarms/status")[1]["state"], "snoozed")
        self.assertEqual(self.request("/api/component/alarms/cancel", "POST", {})[0], 200)
        self.assertEqual(self.request("/api/component/alarms/status")[1]["state"], "idle")
        alarm["1"]["weekdays"] = 0
        self.assertEqual(self.request("/api/component/alarms/config", "POST", alarm)[0], 200)
        once = self.request("/api/component/alarms/status")[1]
        self.assertTrue(once["enabled"])
        self.assertGreater(once["once_epoch"], PORTAL.MOCK_NOW_EPOCH)
        self.assertRegex(once["once_local"], r"2026-10-0[78] 08:00")
        self.assertEqual(self.request("/api/component/alarms/config", "POST", alarm)[0], 200)
        self.assertEqual(self.request("/api/component/alarms/status")[1]["once_epoch"], once["once_epoch"])
        self.request("/__mock/alarm", "POST", {"state": "ringing", "active_id": 1})
        self.assertFalse(self.request("/api/component/alarms/config")[1]["1"]["enabled"])
        self.assertEqual(self.request("/api/component/alarms/status")[1]["once_epoch"], 0)
        self.assertEqual(self.request("/api/component/alarms/snooze", "POST", {})[0], 200)
        self.assertEqual(self.request("/api/component/alarms/status")[1]["state"], "snoozed")
        self.assertEqual(self.request("/api/component/alarms/config", profile="reterminal-e1003-frame")[0], 404)
        for fragment_id in ("alarm-schedule", "alarm-behavior"):
            self.assertEqual(self.request("/api/section/" + fragment_id, profile="reterminal-e1003-frame", raw=True)[0], 404)
        self.assertEqual(self.request("/portal_alarms.js", profile="reterminal-e1003-frame", raw=True)[0], 404)
        self.assertIn("init_alarm_schedule_fragment", self.request("/portal_alarms.js", raw=True)[1])
        self.assertIn("init_alarm_behavior_fragment", self.request("/portal_alarms.js", raw=True)[1])
        self.assertIn('server->on("/portal_alarms.js", HTTP_GET, handlePortalAlarmsJS)',
                  (ROOT / "src/app/web_portal_routes.cpp").read_text())
        bundle = self.request("/portal.js", raw=True)[1]
        self.assertIn("if (!navigationReady) return;", bundle)
        self.assertNotIn("loadNavigationAssets(data)", bundle)
        self.assertLess(bundle.index("await loadItemAssets("),
            bundle.index("var initFn = window["))
        fragment = self.request("/api/section/alarm-schedule", raw=True)[1]
        self.assertNotIn('id="alarm-snooze"', fragment)
        self.assertNotIn('id="alarm-cancel"', fragment)
        self.assertNotIn('id="alarm-state"', fragment)
        self.assertIn('id="alarm-repeat-summary"', fragment)
        self.assertIn('id="alarm-once-target"', fragment)
        self.assertNotIn('id="alarm-lateness-minutes"', fragment)
        self.assertNotIn('id="alarm-snooze-minutes"', fragment)
        behavior = self.request("/api/section/alarm-behavior", raw=True)[1]
        self.assertIn('id="alarm-lateness-minutes"', behavior)
        self.assertNotIn('id="alarm-time"', behavior)
        self.assertNotIn("setTimeout", self.request("/portal_alarms.js", raw=True)[1])

    def test_alarm_sections(self):
        categories = self.request("/api/portal/nav")[1]["categories"]
        category_ids = [category["id"] for category in categories]
        self.assertEqual(category_ids[category_ids.index("actions") + 1], "alarm")
        alarm_category = next(category for category in categories if category["id"] == "alarm")
        self.assertEqual([item["display_name"] for item in alarm_category["items"]], ["Schedule", "Behavior"])
        config = self.request("/api/component/alarms/config")[1]
        schedule = {"enabled": True, "hour": 10, "minute": 20, "weekdays": 127}
        self.assertEqual(self.request("/api/component/alarms/schedule", "POST", schedule)[0], 200)
        current = self.request("/api/component/alarms/config")[1]
        for key in ("snooze_minutes", "auto_dismiss_minutes", "on_ring", "on_stop"):
            self.assertEqual(current["1"][key], config["1"][key])
        self.assertEqual(current["lateness_minutes"], config["lateness_minutes"])
        behavior = {"action_format_version": 1, "lateness_minutes": 12, "snooze_minutes": 4, "auto_dismiss_minutes": 15,
                    "on_ring": [{"op": "alarm.tone", "args": {"pattern": "", "volume": 0}}], "on_stop": []}
        self.assertEqual(self.request("/api/component/alarms/behavior", "POST", behavior)[0], 200)
        current = self.request("/api/component/alarms/config")[1]
        for key, value in schedule.items():
            self.assertEqual(current["1"][key], value)
        self.assertEqual(current["lateness_minutes"], 12)
        self.assertEqual(current["1"]["snooze_minutes"], 4)
        self.assertEqual(self.request("/api/component/alarms/schedule", "POST", {**schedule, "on_ring": []})[0], 400)
        self.assertEqual(self.request("/api/component/alarms/behavior", "POST", {**behavior, "enabled": False})[0], 400)

    def test_alarm_reset_sections(self):
        for section, body in (
            ("schedule", {"enabled": False, "hour": 7, "minute": 0, "weekdays": 0}),
            ("behavior", {"action_format_version": 1, "lateness_minutes": 360, "snooze_minutes": 9,
                          "auto_dismiss_minutes": 30, "on_ring": [], "on_stop": []}),
        ):
            with self.subTest(section=section):
                self.server.mock_alarms["config_reset"] = True
                self.assertTrue(self.request("/api/component/alarms/config")[1]["config_reset"])
                self.server.scenario = "save-error"
                self.assertEqual(self.request(f"/api/component/alarms/{section}", "POST", body)[0], 503)
                self.assertTrue(self.request("/api/component/alarms/config")[1]["config_reset"])
                self.server.scenario = ""
                self.assertEqual(self.request(f"/api/component/alarms/{section}", "POST", body)[0], 200)
                self.assertFalse(self.request("/api/component/alarms/config")[1]["config_reset"])

    def test_alarm_authoring_metadata(self):
        catalog = self.request("/api/info?catalog=1")[1]["catalog"]
        action = next(item for item in catalog if item["type"] == "alarm")
        header = (ROOT / "src/app/alarm_manager.h").read_text()
        commands = re.search(r'alarm_command_names\[\].*?\{(.*?)\}', header, re.S).group(1)
        operations = {item["id"]: item for item in action["operations"]}
        self.assertEqual(set(operations), {"alarm." + item for item in re.findall(r'"([^"]*)"', commands) if item})
        minutes = operations["alarm.adjust_minutes"]["arguments"][0]
        self.assertTrue(minutes["dynamic"])
        self.assertEqual(minutes["example"], "[event:step]")
        target = operations["alarm.cancel"]["arguments"][0]
        self.assertEqual(target["choices"], ["0", "1"])
        day = operations["alarm.weekday_toggle"]["arguments"][0]
        self.assertEqual(day["choices"], [str(value) for value in range(7)])
        schema = self.request("/api/bindings")[1]
        alarm = next(item for item in schema["schemes"] if item["name"] == "alarm")
        source = (ROOT / "src/app/alarm_binding.cpp").read_text()
        keys = re.search(r'alarm_keys\[\].*?\{(.*?)\}', source, re.S).group(1)
        self.assertEqual(alarm["keys"], re.findall(r'"([^"]+)"', keys))

    def test_timezone(self):
        status, catalog = self.request("/api/component/timezone/catalog")
        self.assertEqual(status, 200)
        self.assertGreaterEqual(len(catalog["cities"]), 50)
        self.assertLessEqual(len(catalog["cities"]), 70)
        kathmandu = next(city for city in catalog["cities"] if city["name"] == "Asia/Kathmandu")
        before = self.request("/api/config")[1]
        status, preview = self.request("/api/component/timezone/preview?" + urlencode({"timezone": kathmandu["posix"]}))
        self.assertEqual(status, 200)
        self.assertEqual(preview["utc_offset"], "+0545")
        self.assertTrue(preview["ready"])
        self.assertEqual(self.request("/api/config")[1], before)
        self.assertEqual(self.request("/api/component/timezone/preview?timezone=")[0], 400)
        self.assertIn('id="timezone-city"', self.request("/api/section/timezone", raw=True)[1])
        self.assertNotIn('id="timezone"', self.request("/api/section/device-name", raw=True)[1])
        self.assertIn("init_timezone_fragment", self.request("/portal.js", raw=True)[1])
        nav = self.request("/api/portal/nav", profile="reterminal-e1003-frame")[1]
        self.assertTrue(any(item["id"] == "timezone" for category in nav["categories"] for item in category["items"]))

    def test_logs(self):
        status, data = self.request("/api/logs?limit=100")
        self.assertEqual(status, 200)
        self.assertEqual(len(data["records"]), 32)
        self.assertTrue(data["has_more"])
        _, incremental = self.request(f"/api/logs?after={data['next']}&boot_id=123")
        self.assertEqual(incremental["records"][0]["sequence"], data["next"] + 1)
        _, boot = self.request("/api/logs?source=boot")
        self.assertEqual(len(boot["records"]), 8)
        self.assertTrue(boot["boot_complete"])
        self.assertEqual(self.request("/api/logs?after=-1")[0], 400)
        self.assertEqual(self.request("/api/logs?source=invalid")[0], 400)
        self.assertIn("init_logs_fragment", self.request("/portal-logs.js", raw=True)[1])
        self.assertIn('id="logs-output"', self.request("/api/section/logs", raw=True)[1])
        categories = self.request("/api/portal/nav")[1]["categories"]
        device = next(category for category in categories if category["id"] == "device")
        self.assertTrue(any(item["id"] == "logs" for item in device["items"]))

    def test_crash_logs(self):
        status, crash = self.request("/api/logs/crash")
        self.assertEqual(status, 200)
        self.assertTrue(crash["available"])
        self.assertEqual(crash["size"], 1024)
        self.assertEqual(crash["task"], "loopTask")
        self.assertEqual(len(crash["elf_sha256"]), 64)
        self.assertEqual(crash["exception_cause"], 7)
        self.assertEqual(crash["trap_value"], "0x500d2000")
        self.assertEqual(crash["registers"]["RA"], "0x400cfc8c")
        self.assertEqual(crash["current_reset_reason"], 3)
        self.assertNotEqual(crash["elf_sha256"], crash["current_elf_sha256"])
        with urlopen(self.base + "/api/logs/crash/download", timeout=5) as response:
            self.assertEqual(response.status, 200)
            self.assertEqual(response.headers["Content-Type"], "application/octet-stream")
            self.assertEqual(response.read(), bytes(range(256)) * 4)
        fragment = self.request("/api/section/logs", raw=True)[1]
        self.assertIn('id="logs-crash-download"', fragment)
        self.assertIn('id="logs-crash-details"', fragment)
        self.assertIn('id="logs-crash-copy"', fragment)
        self.assertIn('id="logs-crash-registers"', fragment)
        self.assertIn('Exception PC', fragment)

    def test_profile_and_capabilities(self):
        _, info = self.request("/api/info?catalog=1")
        self.assertTrue(info["has_display"])
        self.assertEqual((info["display_coord_width"], info["display_coord_height"]), (720, 720))
        self.assertEqual(len(info["available_screens"]), 17)
        self.assertFalse(info["has_camera"])
        self.assertNotIn("catalog", self.request("/api/info")[1])
        self.assertFalse(self.request("/api/config")[1]["caps"]["ble_hid"])
        self.assertEqual(self.request("/api/portal/nav")[1]["primary"]["fragment"], "pad-editor")
        self.assertEqual(self.request("/api/portal/nav", profile="reterminal-e1003-frame")[1]["primary"]["fragment"], "epaper-image")
        self.assertEqual(self.request("/api/section/epaper-image", profile="reterminal-e1003-frame", raw=True)[0], 200)
        self.assertEqual(self.request("/?profile=unknown", raw=True)[0], 400)

    def test_boot_settings_and_logo_fixtures(self):
        previous = copy.deepcopy(self.server.mock_config)
        try:
            config = self.request("/api/config")[1]
            self.assertTrue(config["caps"]["boot_appearance"])
            self.assertTrue(config["caps"]["boot_logo"])
            self.assertEqual(config["boot_appearance_font_size"], 0)
            self.assertEqual(config["boot_logo_slot"], 255)
            fragment = self.request("/api/section/boot-actions", raw=True)[1]
            self.assertNotIn('id="boot-appearance-settings"', fragment)
            self.assertIn('onclick="saveBootActions()"', fragment)
            fragment = self.request("/api/section/system-screens", raw=True)[1]
            self.assertIn('id="boot-appearance-settings"', fragment)
            self.assertIn('id="boot-logo-settings"', fragment)
            self.assertIn('onclick="saveSystemScreenAppearance()"', fragment)
            self.assertNotIn('id="boot-action-editors"', fragment)
            self.assertIn('Reset to device default', fragment)
            self.assertIn('onclick="deleteBootLogo()"', fragment)
            self.assertIn('baseline (non-progressive) JPEG', fragment)

            self.assertEqual(self.request("/api/component/boot-actions/config")[1],
                             {"action_format_version": 1, "actions": []})
            actions = [{"op": "screen.back", "args": {}}]
            self.assertEqual(self.request("/api/component/boot-actions/config", "POST",
                                          {"action_format_version": 1, "actions": actions})[0], 200)
            self.assertEqual(self.request("/api/component/boot-actions/config", "POST",
                                          {"actions": [{"type": "screen"}]})[0], 400)
            self.assertEqual(self.request("/api/component/boot-actions/config")[1],
                             {"action_format_version": 1, "actions": actions})

            png = base64.b64decode(
                "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+/p2cAAAAASUVORK5CYII=")
            status, uploaded = self.request("/api/boot-logo/upload", "POST", png)
            self.assertEqual(status, 200)
            self.assertEqual(uploaded, {"success": True, "slot": 0})
            logo_status = self.request("/api/boot-logo")[1]
            self.assertEqual(logo_status["active_slot"], 255)
            self.assertTrue(logo_status["slot0_available"])
            with urlopen(self.base + "/api/boot-logo/thumbnail?slot=0", timeout=5) as response:
                self.assertEqual(response.headers["Content-Type"], "image/png")
                self.assertEqual(response.read(), png)

            self.assertEqual(self.request("/api/config?no_reboot=1", "POST",
                                          {"boot_logo_slot": 0})[0], 200)
            self.assertEqual(self.request("/api/boot-logo")[1]["active_slot"], 0)
            status, second_upload = self.request("/api/boot-logo/upload", "POST", png)
            self.assertEqual(status, 200)
            self.assertEqual(second_upload, {"success": True, "slot": 1})
            invalid_status, invalid_upload = self.request("/api/boot-logo/upload", "POST", b"not an image")
            self.assertEqual(invalid_status, 400)
            self.assertIn("baseline (non-progressive) JPEG", invalid_upload["message"])
            self.assertEqual(self.request("/api/boot-logo", "DELETE")[0], 409)
            self.assertEqual(self.request("/api/config?no_reboot=1", "POST",
                                          {"boot_logo_slot": 255})[0], 200)
            self.assertEqual(self.request("/api/boot-logo", "DELETE"), (200, {"success": True}))
            deleted_status = self.request("/api/boot-logo")[1]
            self.assertEqual(deleted_status["active_slot"], 255)
            self.assertFalse(deleted_status["slot0_available"])
            self.assertFalse(deleted_status["slot1_available"])
            self.assertEqual(self.request("/api/boot-logo/thumbnail?slot=0")[0], 404)
            headless = self.request("/api/config", profile="reterminal-e1003-frame")[1]
            self.assertFalse(headless["caps"]["boot_appearance"])
            self.assertFalse(headless["caps"]["boot_logo"])
            self.assertEqual(self.request("/api/boot-logo", profile="reterminal-e1003-frame")[0], 404)
        finally:
            self.server.mock_config = previous

    def test_layouts_and_template(self):
        for pad in self.server.mock_pads.values():
            self.assertTrue(PORTAL.PortalHandler._valid_pad(pad))
        self.assertEqual(len(self.server.mock_pads["5"]["buttons"]), 64)
        self.assertEqual(self.server.mock_pads["1"]["buttons"], [])
        self.assertEqual(self.request("/api/pad?page=4")[1]["template_pad"], 3)
        self.assertEqual(len(self.request("/api/pad?page=3")[1]["buttons"]), 3)
        self.assertEqual(self.request("/api/pad?page=15")[0], 404)
        self.assertEqual(self.request("/api/pad?page=00")[1], self.request("/api/pad?page=0")[1])
        for query in ("", "?page=-1", "?page=16", "?page=wrong"):
            self.assertEqual(self.request("/api/pad" + query)[0], 400)
        info = self.request("/api/info")[1]
        self.assertEqual((info["max_grid_cols"], info["max_grid_rows"]), (10, 10))
        pad = {"cols": 10, "rows": 10, "buttons": [{"col": 9, "row": 9}]}
        self.assertEqual(self.request("/api/pad?page=0", "POST", pad)[0], 200)
        self.assertEqual(self.request("/api/pad/button_sizes?cols=10&rows=10")[0], 200)
        pad["cols"] = 11
        self.assertEqual(self.request("/api/pad?page=0", "POST", pad)[0], 400)
        self.assertEqual(self.request("/api/pad/button_sizes?cols=11&rows=10")[0], 400)
        pad = {"cols": 10, "rows": 10,
               "buttons": [{"col": index % 10, "row": index // 10} for index in range(64)],
               "overlay_buttons": [{"col": 0, "row": 0}]}
        self.assertEqual(self.request("/api/pad?page=0", "POST", pad)[0], 400)
        pad["overlay_buttons"] = []
        self.assertEqual(self.request("/api/pad?page=0", "POST", pad)[0], 200)

    def test_pad_background_image_preview(self):
        image_path = "/images/background.png"
        self.assertIn(image_path, [entry["path"] for entry in self.request("/api/files/images/entries")[1]["entries"]])
        status, image = self.request("/api/files/images/file?" + urlencode({"path": image_path}))
        self.assertEqual(status, 200)
        self.assertEqual(image, self.server.mock_images[image_path])
        self.assertEqual(self.request("/api/files/images/file?path=/images/missing.png")[0], 404)
        pad = {"cols": 1, "rows": 1, "buttons": [], "bg_image_path": image_path}
        self.assertEqual(self.request("/api/pad?page=0", "POST", pad)[0], 200)
        self.assertEqual(self.request("/api/pad?page=0")[1]["bg_image_path"], image_path)

    def test_screensaver_panel_policy_and_save(self):
        for profile, keep_panel in (("esp32-p4-lcd4b", False), ("jc3248w535", True)):
            config = self.request("/api/config", profile=profile)[1]
            self.assertEqual(config["screen_saver_keeps_panel_awake"], keep_panel)
            self.assertFalse(config["screen_saver_backlight_only"])
            self.assertTrue(config["caps"]["touch"])
            nav = self.request("/api/portal/nav", profile=profile)[1]
            self.assertTrue(any(item["id"] == "screensaver" for category in nav["categories"] for item in category["items"]))
            fragment = self.request("/api/section/screensaver", profile=profile, raw=True)[1]
            self.assertIn('id="screen_saver_enabled"', fragment)
            self.assertIn('id="screen_saver_fade_out_ms"', fragment)
            self.assertIn('id="screen_saver_fade_in_ms"', fragment)
            info = self.request("/api/info", profile=profile)[1]
            self.assertEqual(len(info["available_screens"]), 17)
            if profile == "jc3248w535":
                self.assertTrue(config["caps"]["usb_hid"])
                self.assertFalse(config["caps"]["ble_hid"])
                self.assertTrue(info["has_native_extensions"])
                self.assertEqual((info["display_coord_width"], info["display_coord_height"]), (480, 320))
            updates = {"screen_saver_enabled": False, "screen_saver_fade_out_ms": 1500,
                       "screen_saver_fade_in_ms": 750, "idle_screen_pad": "pad_1"}
            self.assertEqual(self.request("/api/config?no_reboot=1", "POST", updates, profile=profile)[0], 200)
            loaded = self.request("/api/config", profile=profile)[1]
            for key, value in updates.items():
                self.assertEqual(loaded[key], value)
            self.assertEqual(loaded["screen_saver_keeps_panel_awake"], keep_panel)

    def test_save_reload_delete_and_reset(self):
        pad = self.request("/api/pad?page=0")[1]
        pad.update(name="Edited pad", future_field="preserved")
        self.assertEqual(self.request("/api/pad?page=0", "POST", pad)[0], 200)
        self.assertEqual(self.request("/api/pad?page=0")[1], pad)
        self.assertEqual(self.request("/api/info")[1]["available_screens"][0]["name"], "Edited pad")
        self.assertIn(0, self.request("/api/info")[1]["configured_pads"])
        invalid = copy.deepcopy(pad)
        invalid["buttons"].append(copy.deepcopy(invalid["buttons"][0]))
        self.assertEqual(self.request("/api/pad?page=0", "POST", invalid)[0], 400)
        self.assertEqual(self.request("/api/pad?page=0", "POST", [pad])[0], 400)
        self.assertEqual(self.request("/api/pad?page=0", "DELETE")[0], 200)
        self.assertNotIn(0, self.request("/api/info")[1]["configured_pads"])
        self.assertEqual(self.request("/api/pad?page=0")[0], 404)
        self.assertEqual(self.request("/__mock/reset", "POST", {})[0], 200)
        self.assertEqual(self.request("/api/pad?page=0")[1]["name"], "Living Room")

    def test_icon_dependency_context(self):
        self.server.mock_pads = {
            "0": {"cols": 2, "rows": 2, "buttons": [{"col": 0, "row": 0}]},
            "1": {"template_pad": 0, "cols": 3, "rows": 2,
                  "column_widths_px": [40, 0, 0], "row_heights_px": [0, 60],
                  "buttons": [{"col": 1, "row": 0, "col_span": 2, "row_span": 1,
                               "label_top": "Private", "bg_image_password": "Secret",
                               "actions": [{"type": "reboot"}]}],
                  "overlay_buttons": [{"col": 0, "row": 0}]},
            "2": {"cols": 1, "rows": 1, "buttons": []},
        }
        status, context = self.request("/api/pad/icon_context?page=0")
        self.assertEqual(status, 200)
        self.assertEqual(context, {"dependents": [{
            "page": 1, "cols": 3, "rows": 2, "button_count": 2,
            "column_widths_px": [40, 0, 0], "row_heights_px": [0, 60],
            "buttons": [{"col": 1, "row": 0, "col_span": 2, "row_span": 1}],
        }]})
        self.assertEqual(self.request("/api/pad/icon_context?page=15")[1], {"dependents": []})
        self.server.mock_pads["1"]["template_pad"] = 2
        self.assertEqual(self.request("/api/pad/icon_context?page=0")[1], {"dependents": []})
        self.assertEqual(self.request("/api/pad/icon_context?page=2")[1]["dependents"][0]["page"], 1)
        for query in ("", "?page=-1", "?page=16", "?page=invalid"):
            self.assertEqual(self.request("/api/pad/icon_context" + query)[0], 400)

    def test_binding_preview_shapes(self):
        _, result = self.request("/api/pad/resolve", "POST", {
            "screen": "pad_0", "bindings": ["[pad:temperature]", "[ha:sensor.unknown]", "literal"],
            "button": {"label_center": "[pad:temperature]"},
        })
        self.assertEqual([value["value"] for value in result["resolved"]], ["21.37", "---", "literal"])
        self.assertEqual(result["button"]["label_center"], "21.37")
        self.assertEqual(self.request("/api/pad/resolve", "POST", {"button": {"label_center": 5}})[0], 400)
        _, local = self.request("/api/pad/resolve", "POST", {
            "bindings": ["[health:cpu]", "[health:wifi_rssi]", "[health:wifi_ssid]", "[health:wifi_state]"],
        }, profile="jc3248w535")
        self.assertEqual([value["value"] for value in local["resolved"]],
                         ["23", "-55", "Portal dev Wi-Fi", "CONNECTED"])

    def test_live_levels_save_independently_and_reboot(self):
        original = dict(self.server.mock_config)
        try:
            self.server.mock_config.update(backlight_brightness=80, current_backlight_brightness=80,
                                           audio_volume=70, current_audio_volume=70)
            self.assertEqual(self.request("/api/component/display/brightness", "PUT", {"brightness": 45})[0], 200)
            self.assertEqual(self.request("/api/component/volume/level", "PUT", {"volume": 30})[0], 200)
            self.assertEqual(self.request("/api/config?no_reboot=1", "POST", {"device_name": "Test"})[0], 200)
            config = self.request("/api/config")[1]
            self.assertEqual((config["backlight_brightness"], config["audio_volume"]), (80, 70))
            self.assertEqual((config["current_backlight_brightness"], config["current_audio_volume"]), (45, 30))
            self.assertEqual(self.request("/api/config?no_reboot=1", "POST", {"save_current_volume": True})[0], 200)
            self.assertEqual(self.request("/api/reboot", "POST", {})[0], 200)
            config = self.request("/api/config")[1]
            self.assertEqual((config["current_backlight_brightness"], config["current_audio_volume"]), (80, 30))
            self.assertEqual(self.request("/api/component/display/brightness", "PUT", {"brightness": 55})[0], 200)
            self.assertEqual(self.request("/api/config?no_reboot=1", "POST", {"save_current_brightness": True})[0], 200)
            self.assertEqual(self.request("/api/reboot", "POST", {})[0], 200)
            config = self.request("/api/config")[1]
            self.assertEqual((config["current_backlight_brightness"], config["current_audio_volume"]), (55, 30))
        finally:
            self.server.mock_config = original

    def test_display_icons_defaults_and_catalog_routes(self):
        self.assertEqual(self.request("/api/component/display/brightness", "PUT", {"brightness": 0})[0], 200)
        self.assertEqual(self.request("/api/config")[1]["current_backlight_brightness"], 0)
        self.assertEqual(self.request("/api/component/display/brightness", "PUT", {"brightness": 101})[0], 400)
        self.assertEqual(self.request("/api/component/display/screen", "PUT", {"screen": "pad_4"})[0], 200)
        self.assertEqual(self.server.mock_screen, "pad_4")
        self.assertEqual(self.request("/api/component/display/screen", "PUT", {"screen": "missing"})[0], 400)
        source = {"catalog_id": "material-symbols:home", "kind": "mono",
              "media_type": "image/svg+xml", "data": "<svg></svg>"}
        self.assertEqual(self.request("/api/icons/source", "POST", {**source, "kind": "color"})[0], 400)
        self.assertEqual(self.request("/api/icons/source", "POST",
                          {**source, "data": "x" * (64 * 1024)})[0], 413)
        self.assertEqual(self.request("/api/icons/source", "POST", source)[0], 201)
        source_id = self.request("/api/icons/installed")[1]
        self.assertEqual(source_id["icons"], [])
        uploaded = self.request("/api/icons/source?id=s_000000000000000000000001")[1]
        self.assertEqual(uploaded, source)
        self.assertEqual(self.request("/api/icons/source?id=bad")[0], 400)
        self.assertEqual(self.request("/api/icons/source?id=s_000000000000000000000002")[0], 404)
        png = base64.b64decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+aD1sAAAAASUVORK5CYII=")
        install_url = "/api/icons/install?id=pad_0_main_0_0&source_id=s_000000000000000000000001&kind=1"
        self.assertEqual(self.request(install_url, "POST", png)[0], 400)
        for render_key in ("00000000", "not-hex"):
            self.assertEqual(self.request(install_url + "&render_key=" + render_key, "POST", png)[0], 400)
        install_url += "&render_key=4c31e060"
        self.assertEqual(self.request(install_url, "POST", png)[0], 200)
        second_source = {"catalog_id": "noto:smiling-face", "kind": "color",
                 "media_type": "image/svg+xml", "data": "<svg></svg>"}
        self.assertEqual(self.request("/api/icons/source", "POST", second_source)[0], 201)
        second_install = "/api/icons/install?id=pad_1_main_0_0&source_id=s_000000000000000000000002&kind=0&render_key=12345678"
        self.assertEqual(self.request(second_install, "POST", png)[0], 200)
        info = self.request("/api/info")[1]
        self.assertEqual(info["icon_max_png_size"], 512 * 1024)
        self.assertEqual(info["icon_max_source_json_size"], 704 * 1024)
        chunk = b"tEXt" + b"padding\x00" + b"x" * (100 * 1024)
        chunk = (len(chunk) - 4).to_bytes(4, "big") + chunk + zlib.crc32(chunk).to_bytes(4, "big")
        local_png = png[:-12] + chunk + png[-12:]
        self.assertGreater(len(local_png), 65535)
        self.assertEqual(self.request("/api/icons/source", "POST", local_png, content_type="image/png")[0], 201)
        self.assertEqual(self.request("/api/icons/source?id=s_000000000000000000000003")[1], local_png)
        invalid_png = bytearray(local_png)
        invalid_png[16:20] = (721).to_bytes(4, "big")
        self.assertEqual(self.request("/api/icons/source", "POST", bytes(invalid_png), content_type="image/png")[0], 400)
        self.assertEqual(self.request("/api/icons/source", "POST", b"\x00" * (512 * 1024 + 1), content_type="image/png")[0], 413)
        self.assertEqual(self.request("/api/icons/source", "POST", local_png[:-1], content_type="image/png")[0], 400)
        self.assertEqual(self.request("/api/icons/source", "POST", b"not png", content_type="image/jpeg")[0], 415)
        self.assertEqual(self.request("/api/icons/source", "POST", {
            "kind": "color", "media_type": "image/png", "data": base64.b64encode(png).decode("ascii")})[0], 400)
        self.assertEqual(len(self.server.mock_icon_sources), 3)
        self.assertEqual(self.request("/api/icons/installed")[1]["icons"],
                 ["pad_0_main_0_0", "pad_1_main_0_0"])
        metadata = self.request("/api/icons/installed?pages=0")[1]["artifacts"]
        self.assertEqual(metadata, {"pad_0_main_0_0": {
            "source_id": "s_000000000000000000000001", "kind": 1,
            "width": 1, "height": 1, "render_key": "4c31e060",
        }})
        self.assertEqual(len(self.request("/api/icons/installed?pages=0,1")[1]["artifacts"]), 2)
        self.assertEqual(self.request("/api/icons/installed?pages=15")[1]["artifacts"], {})
        self.assertEqual(self.request("/api/icons/installed?keys=pad_0_main_0_0")[1]["artifacts"], metadata)
        self.assertEqual(self.request("/api/icons/installed?keys=pad_0_main_0_0_opt_5")[1]["artifacts"], {})
        for keys in ("", "bad", "pad_0_main_0_0,", ",".join(["pad_0_main_0_0"] * 5)):
            self.assertEqual(self.request("/api/icons/installed?keys=" + keys)[0], 400)
        self.assertEqual(self.request("/api/icons/installed?keys=pad_0_main_0_0&pages=0")[0], 400)
        for pages in ("", "16", "-1", "0,,1"):
            self.assertEqual(self.request("/api/icons/installed?pages=" + pages)[0], 400)
        self.server.mock_icons["pad_0_main_0_0"] = png[:8]
        self.assertEqual(self.request("/api/icons/installed?pages=0")[1]["artifacts"], {})
        self.server.mock_icons["pad_0_main_0_0"] = png
        self.assertEqual(self.request("/api/icons/file?name=../unsafe.png", "DELETE")[0], 400)
        self.assertEqual(self.request("/api/icons/file?name=pad_0_main_0_0.png", "DELETE")[0], 200)
        self.assertEqual(self.request("/api/icons/installed?pages=0")[1]["artifacts"], {})
        self.assertEqual(self.request("/api/icons/page?page=0", "DELETE")[0], 200)
        self.assertEqual(set(self.server.mock_icons), {"pad_1_main_0_0"})
        self.assertEqual(set(self.server.mock_icon_metadata), {"pad_1_main_0_0"})
        self.assertEqual(self.request("/api/icons/page?page=1", "DELETE")[0], 200)
        self.assertEqual(self.request("/api/icons/installed?pages=1")[1]["artifacts"], {})
        _, sizes = self.request("/api/pad/button_sizes?cols=4&rows=3")
        self.assertTrue(all(sizes[field] > 0 for field in ("button_w", "button_h", "padding", "gap", "font_small_h")))
        self.assertEqual((sizes["button_w"], sizes["button_h"], sizes["gap"], sizes["padding"]), (173, 233, 6, 4))
        self.assertEqual(self.request("/api/pad/button_sizes?cols=0&rows=3")[0], 400)
        self.assertEqual(self.request("/api/component/button-defaults/config", "POST", {"corner_radius": "4"})[0], 200)
        self.assertEqual(self.request("/api/component/button-defaults/config")[1]["corner_radius"], "4")
        self.assertEqual(self.request("/api/component/button-defaults/config", "POST", {"base_text_size": -1})[0], 400)
        defaults = self.request("/api/component/button-defaults/config")[1]
        self.assertEqual(defaults["firmware_defaults"]["bg_color"], "#333333")
        self.assertEqual(defaults["firmware_defaults"]["pixel_shift_distance_px"], 4)
        self.assertNotIn("bg_color", defaults)
        for path in ("/api/pad/blocks", "/api/files/sounds/entries", "/api/extensions", "/api/files/images/entries"):
            self.assertEqual(self.request(path)[0], 200)

    def test_dialog_appearance_test_is_not_saved(self):
        before = self.request("/api/config")[1]
        for kind in ("notification", "confirmation"):
            payload = {"type": kind, "appearance": {
                "background_opacity": 0, "background_pattern": "diagonal",
                "background_pattern_color": "#226D78", "pattern_spacing": 12,
                "pattern_stroke_width": 2}}
            self.assertEqual(self.request("/api/component/dialog-appearance/test", "POST", payload)[0], 200)
            self.assertEqual(self.server.mock_dialog_test, payload)
            self.assertEqual(self.request("/api/config")[1], before)
        self.assertEqual(self.request("/api/component/dialog-appearance/test", "POST", {"type": "unknown"})[0], 400)

    def test_named_colors(self):
        path = "/api/component/named-colors/config"
        palette = {"media-bg": "#263238"}
        self.assertEqual(self.request(path, "POST", palette)[0], 200)
        self.assertEqual(self.request(path)[1], palette)
        schemes = self.request("/api/bindings")[1]["schemes"]
        self.assertTrue(any(scheme["name"] == "color" for scheme in schemes))
        resolve = "/api/pad/resolve"
        payload = {"button": {"bg_color": "[color:media-bg]"}, "bindings": []}
        self.assertEqual(self.request(resolve, "POST", payload)[1]["button"]["bg_color"], "#263238")
        self.assertEqual(self.request(path, "POST", {"media-bg": "#123456"})[0], 200)
        self.assertEqual(self.request(resolve, "POST", payload)[1]["button"]["bg_color"], "#123456")
        self.assertEqual(self.request(path, "POST", {})[0], 200)
        self.assertEqual(self.request(resolve, "POST", payload)[1]["button"]["bg_color"], "#FF00FF")
        self.assertEqual(self.request(path, "POST", {"media-bg": "[color:other]"})[0], 400)

    def test_epaper_appearance_defaults(self):
        profile = "crowpanel-4.2-interactive"
        self.request("/api/component/pad-defaults/config", "POST", {}, profile=profile)
        self.request("/api/component/fonts/config", "POST", {}, profile=profile)
        self.assertEqual(self.request("/api/component/button-defaults/config", "POST", {}, profile=profile)[0], 200)
        defaults = self.request("/api/component/button-defaults/config", profile=profile)[1]
        self.assertEqual(set(defaults), {"firmware_defaults", "typography_status"})
        self.assertEqual(defaults["firmware_defaults"]["bg_color"], "#FFFFFF")
        self.assertEqual(defaults["firmware_defaults"]["fg_color"], "#000000")
        self.assertEqual(defaults["firmware_defaults"]["pixel_shift_distance_px"], 0)
        self.assertEqual(self.request("/api/pad/button_sizes?cols=4&rows=3", profile=profile)[1]["pixel_shift_margin"], 0)
        bundle = self.request("/portal.js", profile=profile, raw=True)[1]
        self.assertIn("function padLoadButtonDefaults(defs)", bundle)
        self.assertEqual(self.request("/api/info", profile=profile)[1]["display_coord_width"], 400)

    def test_typography_defaults(self):
        path = "/api/component/fonts/config"
        settings = {"default_font": "missing-font", "base_text_size": 60}
        self.assertEqual(self.request(path, "POST", settings)[0], 200)
        saved = self.request(path)[1]
        self.assertEqual(saved["default_font"], "missing-font")
        self.assertEqual(saved["base_text_size"], 60)
        self.assertTrue(saved["typography_status"]["reboot_required"])
        self.assertEqual(saved["typography_status"]["active_font"], "@builtin")
        self.assertEqual(self.request("/api/reboot", "POST", {})[0], 200)
        active = self.request(path)[1]["typography_status"]
        self.assertEqual(active["active_font"], "missing-font")
        self.assertEqual(active["active_base_text_size"], 60)
        self.assertFalse(active["reboot_required"])
        for settings in ({"base_text_size": -1}, {"base_text_size": 65536}, {"base_text_size": 1.5},
                         {"base_text_size": True}, {"default_font": "../font"}):
            self.assertEqual(self.request(path, "POST", settings)[0], 400)
        self.assertEqual(self.request(path)[1]["default_font"], "missing-font")

    def test_scoped_defaults_and_typography_without_ttf(self):
        profile = "crowpanel-4.2-interactive"
        def request(section, values=None):
            return self.request("/api/component/" + section + "/config",
                                "GET" if values is None else "POST", values, profile=profile)
        self.assertEqual(request("fonts", {"base_text_size": 30})[0], 200)
        self.assertEqual(request("pad-defaults", {"default_pad_bg_color": "#123456", "base_text_size": 80})[0], 200)
        self.assertEqual(request("button-defaults", {"bg_color": "#654321", "default_pad_bg_color": "#000000"})[0], 200)
        saved = request("fonts")[1]
        self.assertEqual(saved["base_text_size"], 30)
        self.assertEqual(saved["default_pad_bg_color"], "#123456")
        self.assertEqual(saved["bg_color"], "#654321")
        self.assertFalse(saved["typography_status"]["ttf_supported"])
        self.assertEqual(request("pad-defaults", {})[0], 200)
        saved = request("pad-defaults")[1]
        self.assertNotIn("default_pad_bg_color", saved)
        self.assertEqual(saved["base_text_size"], 30)
        self.assertEqual(saved["bg_color"], "#654321")
        self.assertEqual(self.request("/api/section/fonts", profile=profile, raw=True)[0], 200)
        self.assertEqual(self.request("/portal_fonts.js", profile=profile, raw=True)[0], 404)
        categories = self.request("/api/portal/nav", profile=profile)[1]["categories"]
        display = next(category for category in categories if category["id"] == "display")["items"]
        pads = next(category for category in categories if category["id"] == "pads")["items"]
        fonts = next(item for item in display if item["id"] == "fonts")
        self.assertNotIn("portal_script", fonts)
        self.assertFalse(any(item["id"] == "fonts" for item in pads))
        ids = [item["id"] for item in pads]
        self.assertLess(ids.index("pad-editor"), ids.index("pad-defaults"))
        self.assertLess(ids.index("pad-defaults"), ids.index("button-defaults"))

    def test_failure_scenarios(self):
        self.request("/__mock/reset", "POST", {"scenario": "load-error"})
        self.assertEqual(self.request("/api/pad?page=0")[0], 503)
        self.request("/__mock/reset", "POST", {"scenario": "save-error"})
        pad = self.request("/api/pad?page=0")[1]
        self.assertEqual(self.request("/api/pad?page=0", "POST", pad)[0], 503)
        self.request("/__mock/reset", "POST", {"scenario": "invalid-bindings"})
        self.assertEqual(self.request("/api/pad?page=0")[1]["buttons"][0]["label_center"], "[pad:]")
        self.assertEqual(self.request("/__mock/reset", "POST", {"scenario": "unknown"})[0], 400)

    def test_catalog_source_parity(self):
        actions_dir = ROOT / "src/app/actions"
        manifest = (actions_dir / "action_modules.inc").read_text()
        action_files = {"list_nav": "list_navigation", "button_nav": "button_navigation",
                        **{"vnote_" + command: "voice_note_" + command
                           for command in ("record", "process", "load", "delete")}}
        expected = {next((key for key, value in action_files.items() if value == name), name)
                    for name in re.findall(r'#include "([^"/]+)_action.cpp"', manifest)}
        catalog = self.server.pad_fixture["catalog"]
        self.assertEqual({action["type"] for action in catalog}, expected)
        self.assertEqual(len(catalog), len(expected))
        for action in catalog:
            self.assertTrue(action["operations"], action["type"])
            for operation in action["operations"]:
                self.assertIn(operation["execution"], ("sync", "pausable"))
                self.assertEqual(operation["pausable"], operation["execution"] == "pausable")
        fields = ("name", "icon", "second_icon", "axis_field", "horizontal_icon", "vertical_icon", "default_axis")
        widgets = {widget["type"]: widget for widget in self.server.pad_fixture["widget_catalog"]}
        for path in (ROOT / "src/app/widgets").glob("*_widget.cpp"):
            source = path.read_text()
            match = re.search(r'static const WidgetPreview (\w+)_preview = \{([^}]+)\};', source)
            if path.name in ("list_widget.cpp", "progress_widget.cpp", "state_icon_widget.cpp"):
                match = re.search(r'const WidgetPreview (preview)\{([^}]+)\};', source)
            if not match or match[1] == "camera_preview":
                continue
            values = json.loads("[" + match[2].replace("nullptr", "null") + "]")
            widget_type = path.stem.removesuffix("_widget") if match[1] == "preview" else match[1]
            expected = {"type": widget_type}
            expected.update({field: value for field, value in zip(fields, values) if value is not None})
            if re.search(r"\.collectionRequired\s*=\s*true\s*;", source):
                expected["collection_required"] = True
            self.assertEqual(widgets.pop(widget_type), expected)
        self.assertEqual(widgets, {})

    def test_keyboard_layout_configuration(self):
        self.server.mock_config["bluetooth_tx_power_dbm"] = 9
        for layout in ("be", "us-intl", "hu"):
            self.assertEqual(self.request("/api/config", "POST", {"keyboard_layout": layout})[0], 200)
            config = self.request("/api/config")[1]
            self.assertEqual(config["keyboard_layout"], layout)
            self.assertEqual(config["keyboard_active_layout"], "us")
        for invalid in ("unknown", 2, None):
            self.assertEqual(self.request("/api/config", "POST", {"keyboard_layout": invalid})[0], 400)
        self.assertEqual(self.request("/api/reboot", "POST", {})[0], 200)
        self.assertEqual(self.request("/api/health")[1]["keyboard_layout"], "hu")
        self.server.mock_config["keyboard_layout"] = "us"
        self.server.mock_config["keyboard_active_layout"] = "us"

    def test_action_catalog_capability_projection(self):
        cases = (
            ("esp32-p4-lcd4b", {"alarm", "alarm_tone", "alarm_mp3", "image_next", "key"},
             {"display_refresh", "vnote_record", "camera_capture", "bthome"}),
            ("jc3248w535", {"key"}, {"alarm", "alarm_tone", "image_next", "display_refresh"}),
            ("crowpanel-4.2-interactive", {"alarm", "display_refresh"},
             {"alarm_tone", "key", "image_next", "vnote_record"}),
            ("reterminal-sticky-interactive", {"alarm", "alarm_tone", "display_refresh", "bthome"},
             {"alarm_mp3", "key", "image_next", "vnote_record", "ble_pair"}),
            ("reterminal-sticky-interactive-sd", {"vnote_record", "vnote_load", "display_refresh"},
             {"alarm_mp3", "key", "camera_capture", "ble_pair"}),
        )
        for profile, present, absent in cases:
            with self.subTest(profile=profile):
                info = self.request("/api/info?catalog=1", profile=profile)[1]
                types = {action["type"] for action in info["catalog"]}
                self.assertTrue(present <= types, present - types)
                self.assertFalse(absent & types, absent & types)
                sound = next((action for action in info["catalog"] if action["type"] == "sound_alert"), None)
                if sound:
                    self.assertEqual(any(op["id"] == "audio.alert.mp3" for op in sound["operations"]),
                                     info["has_sound_player"])
                self.assertEqual(info["has_alarm"], "alarm" in types)
                if profile.startswith("reterminal-sticky-interactive"):
                    caps = self.request("/api/config", profile=profile)[1]["caps"]
                    for capability in ("ble", "ble_hid", "usb_hid"):
                        self.assertEqual(caps[capability], info["has_" + capability])

    def test_alarm_typed_hook_validation(self):
        config = self.request("/api/component/alarms/config")[1]
        for hook in (
                {"op": "alarm.enable", "args": {}},
                {"op": "dialog.notify", "args": {"message": "Hello", "duration_ms": 1000}},
                {"op": "dialog.notify", "args": {"message": {"$template": "[var:message]"}, "duration_ms": 0}}):
            config["1"]["on_ring"] = [hook]
            self.assertEqual(self.request("/api/component/alarms/config", "POST", config)[0], 200)
        for hook in (
                {"op": "delay.wait", "args": {"duration_ms": 1000}},
                {"op": "camera.capture", "args": {"save_to": "both"}},
                {"op": "alarm.enable", "args": {"extra": 1}},
                {"op": "dialog.notify", "args": {"message": "Hello", "duration_ms": 999}},
                {"op": "dialog.notify", "args": {"message": "Hello"}},
                {"op": "dialog.notify", "args": {"message": {"$template": ""}, "duration_ms": 1000}}):
            config["1"]["on_ring"] = [hook]
            self.assertEqual(self.request("/api/component/alarms/config", "POST", config)[0], 400, hook)
        self.assertEqual(self.request("/api/component/alarms/config", profile="jc3248w535")[0], 404)

    def test_slider_catalog_requires_touch(self):
        _, touch_info = self.request("/api/info?catalog=1", profile="esp32-p4-lcd4b")
        slider = next(widget for widget in touch_info["widget_catalog"] if widget["type"] == "slider")
        self.assertEqual(slider["axis_field"], "widget_slider_axis")
        ha = next(action for action in touch_info["catalog"] if action["type"] == "ha_service")
        call = next(operation for operation in ha["operations"] if operation["id"] == "ha.service.call")
        data = next(argument for argument in call["arguments"] if argument["name"] == "data_json")
        self.assertEqual(data["max_length"], 63)

        _, non_touch_info = self.request("/api/info?catalog=1", profile="crowpanel-4.2-interactive")
        self.assertFalse(any(widget["type"] == "slider" for widget in non_touch_info["widget_catalog"]))
        self.assertTrue(any(widget["type"] == "face" for widget in touch_info["widget_catalog"]))
        self.assertTrue(any(widget["type"] == "face" for widget in non_touch_info["widget_catalog"]))
        _, lcd_info = self.request("/api/info?catalog=1", profile="jc3248w535")
        self.assertTrue(any(widget["type"] == "face" for widget in lcd_info["widget_catalog"]))

    def test_template_catalog_api_and_profile_gate(self):
        status, saved = self.request("/api/templates")
        self.assertEqual(status, 200)
        self.assertEqual(saved, self.server.mock_template_catalog)

        updated = {"schema": 2, "templates": []}
        status, result = self.request("/api/templates", "POST", updated)
        self.assertEqual(status, 200)
        self.assertEqual(result, {"success": True, "generation": 2})
        self.assertEqual(self.request("/api/templates")[1], updated)

        self.assertEqual(self.request("/api/templates", "POST", b"{" )[0], 400)
        self.assertEqual(self.request("/api/templates", "POST", {"schema": 1, "templates": []})[0], 400)
        compact = json.dumps(updated).encode()
        maximum = compact + b" " * (131072 - len(compact))
        self.assertEqual(self.request("/api/templates", "POST", maximum)[0], 200)
        self.assertEqual(self.request("/api/templates", "POST", maximum + b" ")[0], 413)
        self.assertEqual(self.request("/api/templates", "GET", profile="reterminal-e1003-frame")[0], 404)
        self.assertEqual(self.request("/api/templates", "POST", updated,
                                      profile="reterminal-e1003-frame")[0], 404)

        nav = self.request("/api/portal/nav")[1]
        pads = next(category for category in nav["categories"] if category["id"] == "pads")
        templates = next(item for item in pads["items"] if item["id"] == "templates")
        self.assertEqual(templates["display_name"], "Widget Templates")
        display = next(category for category in nav["categories"] if category["id"] == "display")
        self.assertFalse(any(item["id"] == "templates" for item in display["items"]))
        self.assertEqual(templates["portal_script"], "/portal_templates.js")
        self.assertEqual(self.request("/portal_templates.js", raw=True)[0], 200)
        unsupported_nav = self.request("/api/portal/nav", profile="reterminal-e1003-frame")[1]
        self.assertFalse(any(item["id"] == "templates"
                             for category in unsupported_nav["categories"] for item in category["items"]))

        self.server.scenario = "load-error"
        self.assertEqual(self.request("/api/templates")[0], 503)
        self.server.scenario = "save-error"
        self.assertEqual(self.request("/api/templates", "POST", updated)[0], 500)

    def test_binding_schema_source_parity(self):
        schema = self.server.pad_fixture["binding_schema"]["schemes"]
        fields = ("min_params", "max_params", "widget_max_params", "format_param", "validation_mode", "free_form")
        for scheme in schema:
            filename = "item_binding_scheme.cpp" if scheme["name"] == "item" else scheme["name"] + "_binding.cpp"
            source = (ROOT / "src/app" / filename).read_text()
            match = re.search(r'binding_template_register\("' + scheme["name"] + r'"[^{}]+\{([^}]+)\}', source)
            self.assertIsNotNone(match)
            parts = match[1].split(",")[:6]
            parts[4] = "1" if "EXPRESSION" in parts[4] else "0"
            parts[5] = "true" if "true" in parts[5] else "false"
            self.assertEqual([scheme[field] for field in fields], json.loads("[" + ",".join(parts) + "]"))


if __name__ == "__main__":
    unittest.main()