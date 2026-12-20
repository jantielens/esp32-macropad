#!/usr/bin/env python3
"""Local, device-free development server for the web portal.

Serves the production portal shell, styles, JavaScript sources, and selected
fragments from src/app, while answering the browser's device API requests
with deterministic in-memory fixtures. Prototype fragments remain available
as a fallback for quick layout work.

Usage:
    python3 tools/portal-dev-server.py [--port PORT]
"""

import argparse
import ast
import base64
import copy
import functools
import time
import json
import math
import os
import re
import struct
import sys
import subprocess
import threading
from _render_html_template import render
from widget_manifest import expand_bundle
from urllib.parse import parse_qs, quote, urlparse
from http.server import ThreadingHTTPServer, SimpleHTTPRequestHandler
from http.cookies import SimpleCookie
from pathlib import Path
from datetime import date, timedelta

SCRIPT_DIR = Path(__file__).resolve().parent
PROTO_DIR = SCRIPT_DIR / "portal-prototype"
MOCK_DIR = SCRIPT_DIR / "mock-data"
APP_WEB_DIR = SCRIPT_DIR.parent / "src" / "app" / "web"
EPAPER_WEB_DIR = SCRIPT_DIR.parent / "src" / "app" / "device_classes" / "epaper_frame" / "web"
SD_PROFILE_BASES = {
    "esp32-p4-lcd4b-sd": "esp32-p4-lcd4b",
    "reterminal-sticky-interactive-sd": "reterminal-sticky-interactive",
}
JC4880P433_PROFILES = ("jc4880p433", "jc4880p433-sd")
PROFILES = ("esp32-p4-lcd4b", "jc3248w535", "reterminal-e1003-frame", "crowpanel-4.2-interactive",
            "reterminal-sticky-interactive", *JC4880P433_PROFILES, *SD_PROFILE_BASES)
HA_API_PROFILES = ("esp32-p4-lcd4b-sd", *JC4880P433_PROFILES)
SCENARIOS = ("normal", "load-error", "save-error", "invalid-bindings")


def parse_microphone_settings(update):
    if not isinstance(update, dict):
        raise ValueError("Microphone settings must be an object")
    if "microphone_gain_db" in update:
        value = update["microphone_gain_db"]
        if isinstance(value, str) and re.fullmatch(r"[+-]?[0-9]+", value):
            value = int(value)
        if type(value) is not int or not -12 <= value <= 24:
            raise ValueError("Invalid microphone gain")
        update["microphone_gain_db"] = value
    if "microphone_reduce_rumble" in update and type(update["microphone_reduce_rumble"]) is not bool:
        raise ValueError("Invalid microphone rumble setting")
    return update


HA_ENTITIES = {
    "sensor.living_room_temperature": {
        "name": "Living room temperature", "state": "21.37", "unit": "\u00b0C",
        "paths": [{"path": "attributes.unit_of_measurement", "value": "\u00b0C"},
                  {"path": "attributes.friendly_name", "value": "Living room temperature"},
                  {"path": "attributes.battery", "value": "73"}],
    },
    "sensor.living_room_humidity": {
        "name": "Living room humidity", "state": "54.2", "unit": "%",
        "paths": [{"path": "attributes.unit_of_measurement", "value": "%"}],
    },
    "light.kitchen": {
        "name": "Kitchen light", "state": "on", "unit": "",
        "paths": [{"path": "attributes.brightness", "value": "128"}],
    },
    "switch.desk_fan": {
        "name": "Desk fan", "state": "off", "unit": "",
        "paths": [{"path": "attributes.friendly_name", "value": "Desk fan"}],
    },
}
MOCK_NOW_EPOCH = 1791370589
SCREENSAVER_DEFAULTS = {
    "screen_saver_enabled": True, "screen_saver_timeout_seconds": 300,
    "screen_saver_fade_out_ms": 800, "screen_saver_fade_in_ms": 400,
    "screen_saver_wake_on_touch": True, "screen_saver_wake_binding": "",
    "idle_screen_enabled": False, "idle_screen_timeout_seconds": 60, "idle_screen_pad": "",
}
EPAPER_PRESENTATION_DEFAULTS = {
    "epaper_render_mode": "bw", "epaper_supported_render_modes": ["bw"],
    "epaper_bw_conversion": "threshold", "epaper_bw_threshold": 128,
    "epaper_vcom_mv": 0, "epaper_default_vcom_mv": 0,
    "epaper_binding_refresh_interval_ms": 1000, "epaper_min_refresh_interval_ms": 500,
    "epaper_refresh_clock_on_minute_boundary": True, "epaper_full_refresh_threshold": 10,
}
BTHOME_EVENT_DEFAULTS = {
    "bthome_event_burst_ms": 350,
    "bthome_event_adv_interval_ms": 100,
}
DIALOG_APPEARANCE_DEFAULTS = {
    "font": "", "font_size": 0, "text_color": "#FFFFFF",
    "horizontal_align": 1, "vertical_align": 1,
    "background_color": "#333333", "background_opacity": 100,
    "background_pattern": "none", "background_pattern_color": "#111111",
    "pattern_spacing": 8, "pattern_stroke_width": 1,
    "backdrop_opacity": 60, "border_color": "#808080", "border_width": 1,
    "corner_radius": 8, "padding": 16, "margin": 16,
    "width": 0, "height": 0, "position": 1,
}


def remote_log_response_limit():
    source = (SCRIPT_DIR.parent / "src/app/remote_log.h").read_text(encoding="utf-8")
    match = re.search(r"^constexpr size_t REMOTE_LOG_RESPONSE_RECORDS\s*=\s*(\d+);", source, re.MULTILINE)
    if not match:
        raise RuntimeError("could not read REMOTE_LOG_RESPONSE_RECORDS")
    return int(match.group(1))


LOG_RESPONSE_RECORDS = remote_log_response_limit()
MOCK_FONT = (SCRIPT_DIR.parent / "tests/fixtures/DevanagariTest.ttf").read_bytes()
MOCK_SNAPSHOT = (SCRIPT_DIR.parent / "docs/dev/photoframe-next-image/conformance/photoframe-next-image-v1"
                 / "profiles/e1003-landscape/vectors/valid/baseline.jpg").read_bytes()


def reset_pad_fixtures(server, scenario="normal"):
    fixture = json.loads((MOCK_DIR / "pad-editor.json").read_text(encoding="utf-8"))
    server.pad_fixture = fixture
    server.mock_pads = fixture["pads"]
    server.mock_defaults = fixture["button_defaults"]
    server.mock_named_colors = {}
    server.mock_typography = {"default_font": "@builtin", "base_text_size": 0}
    server.scenario = scenario
    server.mock_ha_lookup_job = 0
    server.mock_ha_lookup_result = None
    server.mock_mqtt_inspections = {}
    server.mock_mqtt_next_handle = 1
    server.mock_screen = "pad_0"
    server.mock_icons = {}
    server.mock_icon_metadata = {}
    server.mock_icon_sources = {}
    server.mock_icon_source_counter = 1
    server.mock_boot_actions = []
    server.mock_boot_logo_slots = {}
    server.mock_images = {
        "/images/background.png": base64.b64decode(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR4nGNgYAAAAAMAASsJTYQAAAAASUVORK5CYII=")
    }
    server.mock_image_library_config = {"directory": "/images", "interval_seconds": 10}
    server.mock_file_data = {
        "/config/device.json": b'{"name":"Mock device"}',
        "/images/background.png": server.mock_images["/images/background.png"],
    }
    server.mock_directories = {"/", "/config", "/images", "/media", "/fonts", "/sounds",
                               "/camera", "/camera/20261219"}
    server.mock_file_lock = threading.Lock()
    for index in range(105):
        server.mock_file_data[f"/images/sample-{index:03}.png"] = server.mock_images["/images/background.png"]
        server.mock_file_data[f"/fonts/sample-{index:03}.ttf"] = MOCK_FONT
        server.mock_file_data[f"/sounds/Sample-{index:03}.mp3"] = b"ID3fixture"
    server.mock_file_data["/sounds/chime.mp3"] = b"ID3fixture"
    server.mock_file_data["/sounds/notification.mp3"] = b"ID3fixture"
    server.mock_file_data["/media/example.mp3"] = b"ID3fixture"
    server.mock_file_data["/camera/latest.jpg"] = MOCK_SNAPSHOT
    server.mock_file_data["/camera/20261219/115015.jpg"] = MOCK_SNAPSHOT
    server.mock_file_modified = {"/config/device.json": 1766100000}
    samples = b"\0\0" * (16000 * 3)
    wav = struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", 36 + len(samples), b"WAVE",
                      b"fmt ", 16, 1, 1, 16000, 32000, 2, 16, b"data", len(samples)) + samples
    server.mock_voice_notes = {
        "0000000100000002": wav,
        "0000000100000003": wav,
        "0000000100000004": wav,
    }
    server.mock_voice_note_times = {
        "0000000100000002": MOCK_NOW_EPOCH,
        "0000000100000003": MOCK_NOW_EPOCH - 3600,
        "0000000100000004": MOCK_NOW_EPOCH - 86400,
    }
    server.mock_voice_transcripts = {}
    server.mock_voice_enrichments = {}
    server.mock_voice_transcription = {"state": "idle", "note_id": "", "error": ""}
    server.mock_voice_enrichment = {"state": "idle", "note_id": "", "error": ""}
    server.mock_voice_transcription_started = 0
    server.mock_voice_chain = False
    server.mock_voice_automatic_active = False
    server.mock_voice_online = True
    server.mock_voice_recording = False
    server.mock_voice_resource_available = True
    server.mock_voice_retry = False
    server.mock_voice_cooldown = False
    server.mock_recipe_catalog = json.loads((SCRIPT_DIR.parent / "docs/samples/recipe-catalog.json").read_text(encoding="utf-8"))
    server.mock_template_catalog = json.loads((SCRIPT_DIR.parent / "docs/samples/template-catalog.json").read_text(encoding="utf-8"))
    server.mock_template_generation = 1
    server.mock_alarms = {"action_format_version": 1, "config_reset": False, "lateness_minutes": 360, "1": {"enabled": False, "hour": 7, "minute": 0, "weekdays": 62,
                               "snooze_minutes": 9, "auto_dismiss_minutes": 30,
                               "on_ring": [], "on_stop": []}}
    server.mock_alarm_status = {"active_id": 0, "state": "idle", "ready": True,
                               "ota_deferred": False, "storage_error": False, "hook_error": False,
                               "enabled": False, "once_epoch": 0, "once_local": "", "lateness_minutes": 360}
    fixture["binding_schema"]["schemes"].append({"name": "ha", "min_params": 1, "max_params": 3,
        "widget_max_params": 2, "format_param": 2, "validation_mode": 0, "free_form": True, "keys": []})
    fixture["binding_schema"]["schemes"].append({"name": "ext", "min_params": 1, "max_params": 3,
        "widget_max_params": 2, "format_param": 2, "validation_mode": 0, "free_form": True, "keys": []})
    fixture["binding_schema"]["schemes"].append({"name": "alarm", "min_params": 1, "max_params": 1,
        "widget_max_params": 1, "format_param": 1, "validation_mode": 0, "free_form": False,
        "keys": ["1_time", "1_enabled", "1_state", "1_ready", "active_id", "1_hour", "1_minute", "1_minutes",
             "1_weekdays", "1_day_0", "1_day_1", "1_day_2", "1_day_3", "1_day_4", "1_day_5", "1_day_6",
             "1_repeat", "1_snooze_minutes", "1_auto_dismiss_minutes", "1_once_at", "1_once_available",
             "1_next_at", "1_next_seconds", "1_next_available", "1_snooze_seconds", "1_snooze_available",
             "1_dismiss_seconds", "1_dismiss_available", "1_next_ring_seconds", "1_next_ring_available",
             "1_ota_deferred", "1_storage_error", "1_hook_error", "1_command_error", "1_command_message",
             "1_pending_commands", "1_completed_commands", "1_save_state"]})
    server.mock_pads["5"]["buttons"] = [
        {"col": col, "row": row, "label_center": f"{row * 8 + col + 1:02}",
         "bg_color": "#166b64" if (col + row) % 2 else "#273641"}
        for row in range(8) for col in range(8)
    ]
    if scenario == "invalid-bindings":
        server.mock_pads["0"]["buttons"][0]["label_center"] = "[pad:]"


def valid_alarm_hook(action, catalog):
    if not isinstance(action, dict):
        return False
    operation = next((op for item in catalog for op in item.get("operations", [])
                      if op["id"] == action.get("op")), None)
    if not operation or not operation["alarm_hook_allowed"] or set(action) != {"op", "args"}:
        return False
    args = action["args"]
    definitions = operation["arguments"]
    if not isinstance(args, dict) or set(args) != {arg["name"] for arg in definitions}:
        return False
    for arg in definitions:
        value = args[arg["name"]]
        if isinstance(value, dict):
            template = value.get("$template")
            if (not arg["dynamic"] or set(value) != {"$template"} or not isinstance(template, str)
                    or not 0 < len(template.encode("utf-8")) < 192 or "\0" in template):
                return False
        elif arg["type"] in ("string", "enum"):
            if (not isinstance(value, str) or "\0" in value
                    or (not value and not arg.get("allow_empty"))
                    or len(value.encode("utf-8")) > arg["max_length"]
                    or (arg["type"] == "enum" and value not in arg["choices"])):
                return False
        elif arg["type"] == "integer":
            if (type(value) is not int or not arg["min"] <= value <= arg["max"]
                    or (value != 0 and value < arg.get("nonzero_min", arg["min"]))):
                return False
        elif arg["type"] == "number":
            if (type(value) not in (int, float) or not arg["min"] <= value <= arg["max"]
                    or not math.isfinite(value)):
                return False
        elif arg["type"] == "boolean":
            if type(value) is not bool:
                return False
        else:
            return False
    return True


CONTENT_TYPES = {
    ".html": "text/html; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".js": "application/javascript; charset=utf-8",
    ".json": "application/json; charset=utf-8",
}
FILE_MANAGER_PAGE_SIZE = 100


class PortalHandler(SimpleHTTPRequestHandler):
    """Route portal assets and emulate the device API locally."""

    def _file_manager_descriptor(self, provider):
        info = self._device_info()
        specs = {
            "storage": (True, "/", [], None, 190, None, None),
            "music": (info.get("has_sound_player"), "/media", [".mp3"], None, 184, 32, "tracks"),
            "images": (info.get("has_image_library"), "/images", [".jpg", ".jpeg", ".png"],
                       4 * 1024 * 1024, 183, 128, "images"),
            "fonts": (self._fonts_available(), "/fonts", [".ttf"], None, 31, None, None),
            "sounds": (info.get("has_sound_player"), "/sounds", [".mp3"], 512 * 1024, 31, None, None),
            "snapshots": (info.get("has_camera"), "/camera", [".jpg"], None, 191, None, None),
        }
        if provider not in specs or not specs[provider][0]:
            return None
        _, root, extensions, maximum, max_name, catalog_limit, catalog_label = specs[provider]
        asset = provider in ("fonts", "sounds")
        patterns = {
            "storage": "Any filename except path separators, dot segments, and control bytes",
            "music": "Any supported filename; path separators and dot segments are not allowed",
            "images": "Letters, digits, spaces, dots, underscores, and hyphens",
            "fonts": "^[a-z0-9_-]{1,31}$",
            "sounds": "^[a-zA-Z0-9_-]{1,31}$",
            "snapshots": "Existing camera snapshot names only",
        }
        descriptor = {
            "id": provider, "root": root, "default_sort": "name",
            "default_order": "desc" if provider == "snapshots" else "asc",
            "page_size": FILE_MANAGER_PAGE_SIZE, "sorts": ["name", "modified"],
            "naming": {"mode": "asset_id" if asset else "filename",
                       "required_extension": extensions[0] if asset else None,
                       "pattern": patterns[provider], "max_name_bytes": max_name},
            "path_max_bytes": 191, "accepted_extensions": extensions,
            "max_upload_bytes": maximum, "available_bytes": None,
            "operations": {"upload": provider != "snapshots", "download": True, "delete_file": True,
                           "browse_folders": provider in ("storage", "music", "images", "snapshots"),
                           "create_folder": provider == "storage",
                           "delete_folder": provider in ("storage", "snapshots"), "play": provider == "sounds"},
            "runtime_catalog_limit": catalog_limit, "runtime_catalog_label": catalog_label,
        }
        if provider == "storage":
            descriptor["warning"] = ("Raw Storage is unmanaged. Changes can break configuration, assets, "
                                     "or indexed records; reboot may be needed.")
        return descriptor

    @staticmethod
    def _file_manager_path_valid(descriptor, path, directory):
        root = descriptor["root"]
        if (not path.startswith("/") or len(path.encode("utf-8")) > 191 or "\\" in path or
                any(ord(char) < 32 or ord(char) == 127 for char in path) or
                (path != "/" and any(not part or part in (".", "..") for part in path.split("/")[1:])) or
                not (root == "/" or path == root or path.startswith(root + "/"))):
            return False
        if path == root:
            return directory
        relative = path[len(root):].lstrip("/")
        parts = relative.split("/")
        provider = descriptor["id"]
        if directory:
            if not descriptor["operations"]["browse_folders"]:
                return False
            if provider == "images":
                return len(parts) == 1
            if provider == "snapshots":
                return len(parts) == 1 and re.fullmatch(r"[0-9]{8}", parts[0]) is not None
            return True
        if provider == "storage":
            return True
        name = parts[-1]
        if provider in ("fonts", "sounds"):
            pattern = r"[a-z0-9_-]{1,31}\.ttf" if provider == "fonts" else r"[A-Za-z0-9_-]{1,31}\.mp3"
            return len(parts) == 1 and re.fullmatch(pattern, name) is not None
        if provider == "snapshots":
            return (relative == "latest.jpg" or
                    len(parts) == 2 and re.fullmatch(r"[0-9]{8}", parts[0]) is not None and
                    re.fullmatch(r"[0-9]{6}\.jpg", name) is not None)
        if provider == "images" and len(parts) > 2:
            return False
        return any(name.lower().endswith(ext) and len(name) > len(ext)
                   for ext in descriptor["accepted_extensions"])

    def _file_manager_entries(self, provider, query):
        descriptor = self._file_manager_descriptor(provider)
        if descriptor is None:
            self._serve_json({"success": False, "message": "Unknown file provider"}, 404)
            return
        path = query.get("path", [descriptor["root"]])[0]
        sort = query.get("sort", [descriptor["default_sort"]])[0]
        order = query.get("order", [descriptor["default_order"]])[0]
        if (not self._file_manager_path_valid(descriptor, path, True) or sort not in ("name", "modified") or
                order not in ("asc", "desc")):
            self._serve_json({"success": False, "message": "Invalid file listing request"}, 400)
            return
        root = descriptor["root"]
        skipped = 0
        if path not in self.server.mock_directories:
            if provider != "storage" and path == root:
                children = []
            else:
                self._serve_json({"success": False, "message": "Directory not found"}, 404)
                return
        else:
            children = []
            prefix = "/" if path == "/" else path + "/"
            direct_paths = set()
            for directory in self.server.mock_directories:
                if directory.startswith(prefix) and directory != path:
                    suffix = directory[len(prefix):]
                    if suffix and "/" not in suffix:
                        direct_paths.add(directory)
            for filename in self.server.mock_file_data:
                if filename.startswith(prefix):
                    suffix = filename[len(prefix):]
                    if suffix and "/" not in suffix:
                        direct_paths.add(filename)
            for child_path in direct_paths:
                name = child_path.rsplit("/", 1)[-1]
                is_directory = child_path in self.server.mock_directories
                if provider != "storage" and (name.startswith(".upload-") or name.endswith(".tmp")):
                    continue
                if not is_directory and provider != "storage" and not any(
                        name.lower().endswith(ext) and len(name) > len(ext)
                        for ext in descriptor["accepted_extensions"]):
                    continue
                if not self._file_manager_path_valid(descriptor, child_path, is_directory):
                    if not is_directory or descriptor["operations"]["browse_folders"]:
                        skipped += 1
                    continue
                item = {
                    "path": child_path, "name": name,
                    "type": "directory" if is_directory else "file",
                    "size_bytes": None if is_directory else len(self.server.mock_file_data[child_path]),
                    "modified_at": self.server.mock_file_modified.get(child_path),
                }
                if provider in ("fonts", "sounds") and not is_directory:
                    item["asset_id"] = name.rsplit(".", 1)[0]
                children.append(item)

        def compare(left, right):
            def cmp(a, b):
                return (a > b) - (a < b)
            result = cmp(left["type"] != "directory", right["type"] != "directory")
            if result:
                return result
            if sort == "modified":
                a, b = left["modified_at"], right["modified_at"]
                result = cmp(a is None, b is None)
                if result:
                    return result
                if a is not None and b is not None and a != b:
                    return cmp(a, b) * (-1 if order == "desc" else 1)
            fold = lambda name: name.encode("utf-8").translate(bytes.maketrans(b"ABCDEFGHIJKLMNOPQRSTUVWXYZ", b"abcdefghijklmnopqrstuvwxyz"))
            result = cmp(fold(left["name"]), fold(right["name"]))
            if result:
                return result * (-1 if sort == "name" and order == "desc" else 1)
            return cmp(left["path"].encode(), right["path"].encode())

        children.sort(key=functools.cmp_to_key(compare))
        total_entries = len(children)
        total_files = sum(item["type"] == "file" for item in children)
        cursor = query.get("cursor", [None])[0]
        if cursor:
            try:
                decoded = json.loads(base64.urlsafe_b64decode(cursor + "=" * (-len(cursor) % 4)))
                if (not isinstance(decoded, dict) or decoded.get("provider") != provider or
                        decoded.get("path") != path or decoded.get("sort") != sort or
                        decoded.get("order") != order or not isinstance(decoded.get("last"), dict)):
                    raise ValueError()
                last = decoded["last"]
                if (set(last) != {"path", "name", "type", "modified_at"} or
                        not isinstance(last["path"], str) or not isinstance(last["name"], str) or
                        last["type"] not in ("file", "directory") or
                        (last["modified_at"] is not None and type(last["modified_at"]) is not int) or
                        not self._file_manager_path_valid(descriptor, last["path"], last["type"] == "directory") or
                        last["path"].rsplit("/", 1)[-1] != last["name"] or
                        (last["path"].rsplit("/", 1)[0] or "/") != path):
                    raise ValueError()
                children = [item for item in children if compare(item, last) > 0]
            except (ValueError, KeyError, TypeError, json.JSONDecodeError):
                self._serve_json({"success": False, "message": "Invalid or mismatched cursor"}, 400)
                return
        page = children[:FILE_MANAGER_PAGE_SIZE]
        next_cursor = None
        if len(children) > FILE_MANAGER_PAGE_SIZE:
            token = {"provider": provider, "path": path, "sort": sort, "order": order,
                     "last": {key: page[-1][key] for key in ("path", "name", "type", "modified_at")}}
            next_cursor = base64.urlsafe_b64encode(
                json.dumps(token, separators=(",", ":")).encode()).decode().rstrip("=")
        operations = descriptor["operations"].copy()
        if provider != "storage" and path != root:
            operations["upload"] = False
        self._serve_json({"path": path, "sort": sort, "order": order,
                          "operations": operations, "entries": page,
                          "total_entries": total_entries, "total_files": total_files,
                          "next_cursor": next_cursor, "skipped_entries": skipped,
                          "warnings": ([descriptor["warning"]] if descriptor.get("warning") else []) +
                                      (["Some entries could not be addressed because their names or paths exceed the supported limit."]
                                       if skipped else [])})

    def _file_manager_get(self, path, query):
        parts = path.split("/")
        if len(parts) != 5 or parts[1] != "api" or parts[2] != "files":
            self._serve_json({"success": False, "message": "Unknown file resource"}, 404)
            return
        provider, resource = parts[3], parts[4]
        descriptor = self._file_manager_descriptor(provider)
        if descriptor is None:
            self._serve_json({"success": False, "message": "Unknown file provider"}, 404)
        elif resource == "capabilities":
            self._serve_json(descriptor)
        elif resource == "entries":
            self._file_manager_entries(provider, query)
        elif resource == "file":
            file_path = query.get("path", [""])[0]
            if not self._file_manager_path_valid(descriptor, file_path, False):
                self._serve_json({"success": False, "message": "Invalid file path"}, 400)
                return
            if file_path not in self.server.mock_file_data:
                self._serve_json({"success": False, "message": "File not found"}, 404)
                return
            extension = Path(file_path).suffix.lower()
            content_type = {
                ".jpg": "image/jpeg", ".jpeg": "image/jpeg", ".png": "image/png",
                ".gif": "image/gif", ".webp": "image/webp", ".mp3": "audio/mpeg",
                ".wav": "audio/wav", ".ogg": "audio/ogg", ".ttf": "font/ttf",
            }.get(extension, "application/octet-stream")
            headers = {"Cache-Control": "no-store", "X-Content-Type-Options": "nosniff"}
            if query.get("download") == ["1"]:
                name = Path(file_path).name
                filename = name.encode("ascii", "replace").decode().replace("\\", "\\\\").replace('"', '\\"')
                headers["Content-Disposition"] = f'attachment; filename="{filename}"; filename*=UTF-8\'\'{quote(name)}'
            self._serve_bytes(self.server.mock_file_data[file_path], content_type, headers=headers)
        else:
            self._serve_json({"success": False, "message": "Unknown file resource"}, 404)

    @staticmethod
    def _valid_static_ttf(body):
        valid = len(body) >= 12 and body[:4] == b"\0\1\0\0"
        count = int.from_bytes(body[4:6], "big") if valid else 0
        valid = valid and 0 < count <= (len(body) - 12) // 16
        tables = set()
        for index in range(count if valid else 0):
            table = body[12 + index * 16:28 + index * 16]
            offset, size = int.from_bytes(table[8:12], "big"), int.from_bytes(table[12:16], "big")
            valid = valid and offset <= len(body) and size <= len(body) - offset
            tables.add(table[:4])
        return valid and {b"head", b"hhea", b"hmtx", b"maxp", b"cmap", b"loca", b"glyf"} <= tables and not (
            {b"fvar", b"CFF ", b"CFF2"} & tables)

    def _file_manager_mutate(self, route, query, method):
        if not self.server.mock_file_lock.acquire(blocking=False):
            self._serve_json({"success": False, "message": "File manager is busy"}, 503)
            return
        try:
            self._file_manager_mutate_locked(route, query, method)
        finally:
            self.server.mock_file_lock.release()

    def _file_manager_mutate_locked(self, route, query, method):
        parts = route.split("/")
        if len(parts) != 5 or self._file_manager_descriptor(parts[3]) is None:
            self._serve_json({"success": False, "message": "Unknown file provider"}, 404)
            return
        provider, resource = parts[3], parts[4]
        descriptor = self._file_manager_descriptor(provider)
        operation = {("POST", "directory"): "create_folder", ("POST", "file"): "upload",
                     ("DELETE", "directory"): "delete_folder", ("DELETE", "file"): "delete_file"}.get((method, resource))
        if operation is None or not descriptor["operations"][operation]:
            self._serve_json({"success": False, "message": "Unsupported file operation"}, 405)
            return
        target = query.get("path", [""])[0]
        if target == descriptor["root"] or not self._file_manager_path_valid(descriptor, target, resource == "directory"):
            self._serve_json({"success": False, "message": "Invalid file path"}, 400)
            return
        if method == "POST":
            parent = target.rsplit("/", 1)[0] or "/"
            if provider != "storage" and resource == "file" and parent != descriptor["root"]:
                self._serve_json({"success": False, "message": "Unsupported file operation"}, 405)
            elif target in self.server.mock_directories or target in self.server.mock_file_data:
                self._serve_json({"success": False, "message": "File or directory already exists"}, 409)
            elif parent not in self.server.mock_directories and not (provider != "storage" and parent == descriptor["root"]):
                self._serve_json({"success": False, "message": "File or directory not found"}, 404)
            else:
                if resource == "directory":
                    self.server.mock_directories.add(target)
                else:
                    length_header = self.headers.get("Content-Length", "")
                    if (self.headers.get_content_type() != "application/octet-stream" or
                            not length_header.isdecimal() or self.headers.get("Transfer-Encoding") is not None):
                        self._serve_json({"success": False, "message": "A raw upload with Content-Length is required"}, 400)
                        return
                    length = int(length_header)
                    if descriptor["max_upload_bytes"] is not None and length > descriptor["max_upload_bytes"]:
                        remaining = length
                        while remaining:
                            chunk = self.rfile.read(min(65536, remaining))
                            if not chunk:
                                break
                            remaining -= len(chunk)
                        self._serve_json({"success": False, "message": "Upload is too large"}, 413)
                        return
                    chunks = bytearray()
                    while len(chunks) < length:
                        chunk = self.rfile.read(min(65536, length - len(chunks)))
                        if not chunk:
                            self._serve_json({"success": False, "message": "Incomplete upload"}, 400)
                            return
                        chunks.extend(chunk)
                    body = bytes(chunks)
                    if provider == "images":
                        name = target.rsplit("/", 1)[-1]
                        if name.startswith(".") or re.fullmatch(r"[A-Za-z0-9 ._-]+", name) is None:
                            self._serve_json({"success": False, "message": "Invalid image filename"}, 400)
                            return
                        jpeg = body.startswith(b"\xff\xd8\xff") and body.endswith(b"\xff\xd9")
                        png = (len(body) >= 24 and body.startswith(b"\x89PNG\r\n\x1a\n") and
                               body[8:16] == b"\x00\x00\x00\rIHDR" and body.endswith(b"\xaeB`\x82") and
                               0 < int.from_bytes(body[16:20], "big") * int.from_bytes(body[20:24], "big") <= 2000000)
                        if not (jpeg or png):
                            self._serve_json({"success": False, "message": "Invalid image content"}, 400)
                            return
                    if provider == "fonts" and not self._valid_static_ttf(body):
                        self._serve_json({"success": False, "message": "Unsupported static TrueType file"}, 400)
                        return
                    if provider == "sounds" and not (len(body) >= 3 and
                            (body.startswith(b"ID3") or body[0] == 255 and body[1] & 0xe0 == 0xe0)):
                        self._serve_json({"success": False, "message": "Invalid MP3 content"}, 400)
                        return
                    if provider == "music" and not body:
                        self._serve_json({"success": False, "message": "Empty upload"}, 400)
                        return
                    if self.server.scenario == "save-error":
                        self._serve_json({"success": False, "message": "Mock storage failure"}, 507)
                        return
                    self.server.mock_directories.add(parent)
                    self.server.mock_file_data[target] = body
                    if provider == "images":
                        self.server.mock_images[target] = body
                self._serve_json({"success": True}, 201)
        elif resource == "directory":
            if query.get("recursive") != ["1"]:
                self._serve_json({"success": False, "message": "Recursive folder deletion must be explicitly requested"}, 400)
            elif target in self.server.mock_file_data:
                self._serve_json({"success": False, "message": "Invalid file path"}, 400)
            elif target not in self.server.mock_directories:
                self._serve_json({"success": False, "message": "File or directory not found"}, 404)
            else:
                prefix = target + "/"
                for filename in list(self.server.mock_file_data):
                    if filename.startswith(prefix):
                        del self.server.mock_file_data[filename]
                        self.server.mock_file_modified.pop(filename, None)
                self.server.mock_directories.difference_update(
                    directory for directory in list(self.server.mock_directories)
                    if directory == target or directory.startswith(prefix))
                self._serve_json({"success": True})
        elif target in self.server.mock_directories:
            self._serve_json({"success": False, "message": "Invalid file path"}, 400)
        elif target not in self.server.mock_file_data:
            self._serve_json({"success": False, "message": "File or directory not found"}, 404)
        else:
            del self.server.mock_file_data[target]
            self.server.mock_file_modified.pop(target, None)
            if provider == "images":
                self.server.mock_images.pop(target, None)
            self._serve_json({"success": True})

    def _selected_profile(self):
        cookie = SimpleCookie(self.headers.get("Cookie", ""))
        selected = cookie.get("portal_mock_profile")
        profile = selected.value if selected else self.server.profile
        return profile if profile in PROFILES else self.server.profile

    def _profile(self):
        profile = self._selected_profile()
        if profile in JC4880P433_PROFILES:
            return "esp32-p4-lcd4b"
        return SD_PROFILE_BASES.get(profile, profile)

    def _ha_assist_capable(self):
        return self._selected_profile() in ("esp32-p4-lcd4b", "esp32-p4-lcd4b-sd")

    def _microphone_capable(self):
        return self._ha_assist_capable() or self._profile() == "reterminal-sticky-interactive"

    def _bthome_capable(self):
        return self._profile() == "reterminal-sticky-interactive"

    def _voice_notes_capable(self):
        return self._selected_profile() in SD_PROFILE_BASES

    def _alarm_capable(self):
        return self._profile() in ("esp32-p4-lcd4b", "crowpanel-4.2-interactive",
                                   "reterminal-sticky-interactive")

    def _fonts_available(self):
        return self._profile() in ("esp32-p4-lcd4b", "jc3248w535")

    def _firmware_defaults(self):
        defaults = dict(self.server.pad_fixture["firmware_defaults"])
        if self._profile() == "crowpanel-4.2-interactive":
            defaults.update(self.server.pad_fixture["epaper_firmware_defaults"])
        return defaults

    @staticmethod
    def _valid_icon_source_id(source_id):
        return re.fullmatch(r"s_[0-9a-f]{24}", source_id) is not None

    @staticmethod
    def _valid_png_source(data):
        if (not 33 <= len(data) <= 512 * 1024 or data[:8] != b"\x89PNG\r\n\x1a\n" or
                data[8:16] != b"\x00\x00\x00\rIHDR" or
                not 1 <= int.from_bytes(data[16:20], "big") <= 720 or
                not 1 <= int.from_bytes(data[20:24], "big") <= 720):
            return False
        offset = 33
        image_data = False
        while len(data) - offset >= 12:
            size = int.from_bytes(data[offset:offset + 4], "big")
            kind = data[offset + 4:offset + 8]
            if size > len(data) - offset - 12 or kind in (b"IHDR", b"acTL", b"fcTL", b"fdAT"):
                return False
            offset += size + 12
            if kind == b"IDAT" and size:
                image_data = True
            if kind == b"IEND":
                return image_data and size == 0 and offset == len(data)
        return False

    @staticmethod
    def _valid_icon_source(source):
        if not isinstance(source, dict) or not isinstance(source.get("media_type"), str):
            return False
        try:
            source_size = len(json.dumps(source, separators=(",", ":"), ensure_ascii=False).encode("utf-8"))
        except (TypeError, UnicodeEncodeError):
            return False
        if source["media_type"] == "image/png":
            if set(source) != {"kind", "media_type", "data"} or source["kind"] != "color" or source_size > 704 * 1024:
                return False
            data = source["data"]
            if not isinstance(data, str):
                return False
            try:
                decoded = base64.b64decode(data, validate=True)
            except (ValueError, base64.binascii.Error):
                return False
            return (base64.b64encode(decoded).decode("ascii") == data and 33 <= len(decoded) <= 512 * 1024 and
                    decoded[:8] == b"\x89PNG\r\n\x1a\n" and decoded[8:12] == b"\x00\x00\x00\r" and
                    decoded[12:16] == b"IHDR" and
                    1 <= int.from_bytes(decoded[16:20], "big") <= 720 and
                    1 <= int.from_bytes(decoded[20:24], "big") <= 720)
        if source["media_type"] != "image/svg+xml" or set(source) != {"catalog_id", "kind", "media_type", "data"}:
            return False
        catalog_id = source["catalog_id"]
        match = re.fullmatch(r"(material-symbols|noto):([a-z0-9-]+)", catalog_id) \
            if isinstance(catalog_id, str) and len(catalog_id) <= 128 else None
        expected_kind = "mono" if match and match.group(1) == "material-symbols" else "color"
        return (match is not None and source["kind"] == expected_kind and source_size <= 64 * 1024 and
                isinstance(source["data"], str) and bool(source["data"]))

    @staticmethod
    def _valid_icon_key(key):
        return re.fullmatch(r"pad_(?:[0-9]|1[0-5])_(?:main|overlay)_[0-7]_[0-7](?:_opt_[1-5])?", key) is not None

    def _page(self, query):
        value = query.get("page", [""])[0]
        if not value.isascii() or not value.isdecimal() or not 0 <= int(value) < 16:
            self._serve_json({"error": "Missing or invalid page parameter"}, 400)
            return None
        return str(int(value))

    def do_GET(self):
        parsed = urlparse(self.path)
        path = parsed.path
        query = parse_qs(parsed.query)

        # Root → shell.html
        if path == "/":
            self._serve_shell(query)

        # Production portal assets
        elif path == "/portal-all.css":
            self._serve_production_styles()
        elif path == "/portal.js":
            self._serve_production_bundle()
        elif path == "/portal_power_savings.js":
            if self._profile() == "reterminal-sticky-interactive":
                self._serve_file(APP_WEB_DIR / "portal_power_savings.js")
            else:
                self._serve_json({"error": "Power savings is unavailable"}, 404)
        elif path == "/portal-live-microphone.js":
            if self._microphone_capable():
                self._serve_file(APP_WEB_DIR / "portal_live_microphone.js")
            else:
                self._serve_json({"error": "Live Microphone is unavailable"}, 404)
        elif path == "/portal-microphone.js":
            if self._microphone_capable():
                self._serve_file(APP_WEB_DIR / "portal_microphone.js")
            else:
                self._serve_json({"error": "Microphone unavailable"}, 404)
        elif path == "/portal-voice-notes.js":
            if self._voice_notes_capable():
                self._serve_file(APP_WEB_DIR / "portal_voice_notes.js")
            else:
                self._serve_json({"error": "Voice notes unavailable"}, 404)
        elif path == "/portal-bluetooth.js":
            if self._profile() == "reterminal-sticky-interactive":
                self._serve_file(APP_WEB_DIR / "portal_bluetooth.js")
            else:
                self.send_error(404, "Bluetooth unavailable")
        elif path == "/epaper_init.js":
            self._serve_file(EPAPER_WEB_DIR / "epaper_init.js")
        elif path == "/portal-logs.js":
            self._serve_file(APP_WEB_DIR / "portal_logs.js")
        elif path == "/portal-external-data.js":
            if self._profile() in ("esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive"):
                self._serve_file(APP_WEB_DIR / "portal_external_data.js")
            else:
                self.send_error(404, "External data unavailable")
        elif path == "/portal-epaper-refresh.js":
            if self._profile() == "crowpanel-4.2-interactive":
                self._serve_file(APP_WEB_DIR / "portal_epaper_refresh.js")
            else:
                self.send_error(404, "E-paper presentation unavailable")
        elif path == "/portal_fonts.js":
            if self._fonts_available():
                self._serve_file(APP_WEB_DIR / "portal_fonts.js")
            else:
                self.send_error(404, "Fonts unavailable")
        elif path in ("/portal-camera.js", "/portal-camera.css"):
            if not self._device_info().get("has_camera"):
                self.send_error(404, "Camera unavailable")
            elif path.endswith(".js"):
                self._serve_bundle("portal_camera.js.bundle", "application/javascript; charset=utf-8")
            else:
                self._serve_file(APP_WEB_DIR / "portal-camera.css")
        elif path == "/portal_templates.js":
            if self._template_catalog_available():
                self._serve_file(APP_WEB_DIR / "portal_templates.js")
            else:
                self.send_error(404, "Templates unavailable")
        elif path == "/portal_alarms.js":
            if not self._alarm_capable():
                self.send_error(404, "Alarm unavailable")
            else:
                self._serve_file(APP_WEB_DIR / "portal_alarms.js")

        # Prototype assets remain useful for fragments not yet migrated.
        elif path in ("/bootstrap.min.css", "/portal-custom.css", "/portal_nav.js"):
            self._serve_file(PROTO_DIR / path.lstrip("/"))

        # Mock nav API
        elif path == "/api/portal/nav":
            self._serve_json(self._navigation(self._profile()))
        elif path.startswith("/api/files/"):
            self._file_manager_get(path, query)
        elif path == "/api/component/storage/status":
            self._serve_json({"backend": "sdmmc", "mounted": True, "card_type": "sdhc",
                              "used_bytes": sum(len(data) for data in self.server.mock_file_data.values()),
                              "total_bytes": 64 * 1024 * 1024,
                              "free_bytes": 64 * 1024 * 1024 -
                                  sum(len(data) for data in self.server.mock_file_data.values())})

        # Device API fixtures. POSTs are accepted in do_POST below.
        elif path == "/api/config":
            if self.server.scenario == "load-error":
                self._serve_json({"success": False, "message": "Mock configuration load failed"}, 503)
                return
            config = copy.deepcopy(self.server.mock_config)
            if self._microphone_capable():
                config.setdefault("microphone_gain_db", 0)
                config.setdefault("microphone_reduce_rumble", False)
                config.setdefault("current_microphone_gain_db", config["microphone_gain_db"])
                config.setdefault("current_microphone_reduce_rumble", config["microphone_reduce_rumble"])
            else:
                config.pop("microphone_gain_db", None)
                config.pop("microphone_reduce_rumble", None)
                config.pop("current_microphone_gain_db", None)
                config.pop("current_microphone_reduce_rumble", None)
            if self._profile() == "reterminal-sticky-interactive":
                config["auto_shutdown_timeout_seconds"] = config.get("auto_shutdown_timeout_seconds", 300)
            else:
                config.pop("auto_shutdown_timeout_seconds", None)
            if self._voice_notes_capable():
                config.setdefault("voice_notes_auto_process", False)
                for service in ("transcription", "llm"):
                    prefix = f"voice_notes_{service}_"
                    config.setdefault(prefix + "endpoint", "")
                    config.setdefault(prefix + "deployment", "")
                    config[prefix + "api_key_set"] = bool(config.get(prefix + "api_key"))
                    config[prefix + "api_key"] = ""
            else:
                for key in [key for key in config if key.startswith("voice_notes_")]:
                    config.pop(key, None)
            config["caps"]["ha_live"] = self._profile() == "esp32-p4-lcd4b"
            if self._profile() in ("esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive"):
                config.setdefault("external_data", [])
            else:
                config.pop("external_data", None)
            config.setdefault("mqtt_host", "broker.example.test" if self._mqtt_enabled() else "")
            config.setdefault("ha_url", "")
            config["ha_token"] = ""
            config.setdefault("ha_token_set", False)
            if self._selected_profile() in HA_API_PROFILES:
                config["ha_api_key"] = ""
                config.setdefault("ha_api_key_set", False)
                config["ha_api_status"] = "Mock connection: no Home Assistant session."
            else:
                config.pop("ha_api_key_set", None)
            if self._selected_profile() == "esp32-p4-lcd4b-sd":
                config.setdefault("ha_assist_transport", "direct")
                config["ha_assist_transport_active"] = "direct"
                config.setdefault("ha_satellite_allow_start_conversation", True)
                config["ha_satellite_allow_start_conversation_active"] = True
            else:
                for key in ("ha_assist_transport", "ha_satellite_allow_start_conversation"):
                    config.pop(key, None)
            display_available = self._profile() in (
                "esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive")
            config["caps"]["boot_appearance"] = display_available
            config["caps"]["boot_logo"] = display_available
            if display_available:
                config.setdefault("boot_appearance_font_size", 0)
                config.setdefault("boot_appearance_text_color", 4294967295)
                config.setdefault("boot_appearance_background_color", 4294967295)
                config.setdefault("boot_appearance_default_text_color", 0x646464)
                config.setdefault("boot_appearance_default_background_color",
                                  0xFFFFFF if self._profile() == "crowpanel-4.2-interactive" else 0)
                config.setdefault("boot_logo_slot", 255)
            else:
                for key in ("boot_appearance_font_size", "boot_appearance_text_color",
                            "boot_appearance_background_color", "boot_appearance_default_text_color",
                            "boot_appearance_default_background_color", "boot_logo_slot"):
                    config.pop(key, None)
            amplifier_control = self._profile() == "esp32-p4-lcd4b"
            config["caps"]["audio_amplifier_mute"] = amplifier_control
            if amplifier_control:
                for key, value in {"audio_volume": 70, "audio_idle_mute": True, "audio_wake_delay_ms": 120}.items():
                    config.setdefault(key, value)
                config["current_audio_volume"] = self.server.mock_config.get("current_audio_volume", config["audio_volume"])
            else:
                for key in ("audio_volume", "audio_idle_mute", "audio_wake_delay_ms"):
                    config.pop(key, None)
            if self._profile() == "esp32-p4-lcd4b":
                config["caps"].update(ble=False, ble_hid=False, display=True, touch=True, ha_history=True)
            elif self._profile() == "jc3248w535":
                config["caps"].update(ble=False, ble_hid=False, usb_hid=True, display=True, touch=True, ha_history=True)
            if self._profile() == "reterminal-sticky-interactive":
                config["caps"].update(ble=True, ble_hid=False, usb_hid=False, display=True, touch=True)
            config["caps"]["bthome_events"] = self._bthome_capable()
            config["caps"]["bluetooth_tx_power"] = self._bthome_capable()
            for key, value in BTHOME_EVENT_DEFAULTS.items():
                if self._bthome_capable():
                    config.setdefault(key, value)
                else:
                    config.pop(key, None)
            for key in ("bluetooth_tx_power_dbm", "bluetooth_active_tx_power_dbm"):
                if self._bthome_capable():
                    config.setdefault(key, 9)
                else:
                    config.pop(key, None)
            if self._profile() == "crowpanel-4.2-interactive":
                config["caps"].update(display=True, touch=False)
                for key, value in EPAPER_PRESENTATION_DEFAULTS.items():
                    config.setdefault(key, value)
            else:
                for key in EPAPER_PRESENTATION_DEFAULTS:
                    config.pop(key, None)
            config["screen_saver_backlight_only"] = False
            config.setdefault("timezone", "Europe/Brussels")
            config["screen_saver_keeps_panel_awake"] = self._profile() == "jc3248w535"
            self._serve_json(config)
        elif path == "/api/mqtt/inspect":
            if not self._mqtt_capable():
                self._serve_json({"error": "MQTT inspection unavailable"}, 404)
                return
            handle_text = query.get("handle", [""])[0]
            if not handle_text.isdecimal() or int(handle_text) <= 0:
                self._serve_json({"error": "invalid_handle"}, 400)
                return
            inspection = self.server.mock_mqtt_inspections.get(int(handle_text))
            if inspection is None:
                self._serve_json({"error": "unknown_handle"}, 404)
            elif inspection["status"] == "expired":
                self._serve_json({"handle": int(handle_text), "status": "expired",
                                  "error": "expired", "cleanup_failed": False}, 410)
            else:
                self._serve_json(copy.deepcopy(inspection))
        elif path == "/api/ha/lookup":
            if self._profile() != "esp32-p4-lcd4b":
                self._serve_json({"error": "HA lookup unavailable"}, 404)
                return
            if "job" in query:
                if query["job"][0] != str(self.server.mock_ha_lookup_job) or self.server.mock_ha_lookup_result is None:
                    self._serve_json({"error": "Lookup expired; retry the lookup."}, 404)
                else:
                    status, payload = self.server.mock_ha_lookup_result
                    self._serve_json(payload, status)
                return
            entity = query.get("entity", [""])[0]
            search = query.get("query", [""])[0]
            if bool(entity) == bool(search):
                self._serve_json({"error": "Supply either query or entity."}, 400)
                return
            if entity and not re.fullmatch(r"[a-z0-9_]+\.[a-z0-9_]+", entity) or not entity and not 3 <= len(search) <= 80:
                self._serve_json({"error": "Enter a valid entity ID, or a search of 3 to 80 characters."}, 400)
                return
            self.server.mock_ha_lookup_job += 1
            if self.server.scenario == "load-error":
                result = (503, {"error": "Home Assistant lookup timed out or could not connect."})
            elif search and search.lower() == "nonadmin":
                result = (403, {"error": "Entity search requires a Home Assistant administrator token. Enter an entity ID manually; HA bindings and binding generation still work."})
            elif entity:
                detail = HA_ENTITIES.get(entity)
                result = (200, {"entity_id": entity, "state": detail["state"], "unit": detail["unit"],
                                "paths": detail["paths"], "more": False}) if detail else (404, {"error": "Home Assistant entity not found."})
            else:
                matches = [{"entity_id": key, "name": value["name"]} for key, value in HA_ENTITIES.items()
                           if search.lower() in key.lower() or search.lower() in value["name"].lower()]
                result = (200, {"entities": matches[:20], "more": len(matches) > 20})
            self.server.mock_ha_lookup_result = result
            self._serve_json({"job": self.server.mock_ha_lookup_job}, 202)
        elif path == "/api/ha/live":
            if self._profile() != "esp32-p4-lcd4b":
                self._serve_json({"error": "HA live unavailable"}, 404)
                return
            if self.server.scenario == "load-error":
                self._serve_json({"error": "Mock HA live status failure"}, 503)
                return
            config = self.server.mock_config
            configured = bool(config.get("ha_url") and config.get("ha_token_set"))
            unsupported = configured and not config["ha_url"].startswith("http://")
            self._serve_json({
                "enabled": True, "configured": configured,
                "state": "error" if unsupported else "idle" if configured else "unconfigured",
                "entity_count": 0, "connected": False,
                "last_error": "Live HA requires an HTTP URL; HTTPS is not downgraded." if unsupported else "",
                "messages": 0, "reconnects": 0,
            })
        elif path == "/api/info":
            self._serve_json(self._device_info("catalog" in query))
        elif path == "/api/recipes/catalog":
            self._serve_json(self.server.mock_recipe_catalog)
        elif path == "/api/templates":
            if not self._template_catalog_available():
                self._serve_json({"success": False, "message": "Template catalog unavailable",
                                  "code": "catalog_unavailable"}, 404)
            elif self.server.scenario == "load-error":
                self._serve_json({"success": False, "message": "Mock template catalog read failure",
                                  "code": "catalog_unavailable"}, 503)
            else:
                self._serve_json(self.server.mock_template_catalog)
        elif path == "/api/component/timezone/catalog":
            source = (SCRIPT_DIR.parent / "src/app/time_service.cpp").read_text(encoding="utf-8")
            entries = re.findall(r'\{"([^"\n]+)", "([^"\n]+)"\}', source)
            self._serve_json({"cities": [{"name": name, "posix": posix} for name, posix in entries]})
        elif path == "/api/component/timezone/preview":
            timezone = query.get("timezone", [""])[0]
            if not timezone or len(timezone) > 63 or not re.fullmatch(r'[A-Za-z0-9_+<>/.,:\-]+', timezone):
                self._serve_json({"message": "Invalid timezone"}, 400)
                return
            environment = dict(os.environ, TZ=timezone)
            formatted = subprocess.run(["date", f"--date=@{MOCK_NOW_EPOCH}", "+%Y-%m-%d %H:%M:%S|%z"],
                                       env=environment, capture_output=True, text=True, check=True)
            local_time, offset = formatted.stdout.strip().split("|")
            self._serve_json({"epoch": MOCK_NOW_EPOCH, "local_time": local_time, "utc_offset": offset, "ready": True})
        elif path == "/api/pad/icon_context":
            page = self._page(query)
            if page is None:
                return
            if self.server.scenario == "load-error":
                self._serve_json({"error": "Mock icon dependency context failure"}, 503)
                return
            dependents = []
            for dependent, pad in sorted(self.server.mock_pads.items(), key=lambda entry: int(entry[0])):
                if dependent == page or pad.get("template_pad", -1) != int(page):
                    continue
                context = {field: copy.deepcopy(pad[field]) for field in
                           ("cols", "rows", "column_widths_px", "row_heights_px") if field in pad}
                context.update(page=int(dependent),
                               button_count=len(pad.get("buttons", [])) + len(pad.get("overlay_buttons", [])),
                               buttons=[{field: button[field] for field in ("col", "row", "col_span", "row_span")
                                         if field in button} for button in pad.get("buttons", [])])
                dependents.append(context)
            self._serve_json({"dependents": dependents})
        elif path == "/api/pad":
            page = self._page(query)
            if page is not None:
                if self.server.scenario == "load-error":
                    self._serve_json({"error": "Mock pad load failure"}, 503)
                elif page in self.server.mock_pads:
                    self._serve_json(self.server.mock_pads[page])
                else:
                    self._serve_json({"error": "Pad not found"}, 404)
        elif path == "/api/icons/source":
            source_id = query.get("id", [""])[0]
            if not source_id:
                self._serve_json({"error": "Missing source id parameter"}, 400)
            elif not self._valid_icon_source_id(source_id):
                self._serve_json({"error": "Invalid source id"}, 400)
            elif source_id not in self.server.mock_icon_sources:
                self._serve_json({"error": "Icon source not found"}, 404)
            else:
                source = self.server.mock_icon_sources[source_id]
                if source["media_type"] == "image/png":
                    self._serve_bytes(base64.b64decode(source["data"]), "image/png")
                else:
                    self._serve_json(copy.deepcopy(source))
        elif path == "/api/icons/installed":
            page_query = parse_qs(parsed.query, keep_blank_values=True)
            if "keys" in page_query:
                keys = page_query["keys"][0].split(",")
                if "pages" in page_query or len(keys) > 4 or any(not self._valid_icon_key(key) for key in keys):
                    self._serve_json({"error": "Invalid keys parameter"}, 400)
                    return
                pages = None
            elif "pages" not in page_query:
                self._serve_json({"icons": sorted(self.server.mock_icons), "cache_count": 0})
                return
            else:
                value = page_query["pages"][0]
                if (len(value) > 64 or not re.fullmatch(r"[0-9]+(?:,[0-9]+)*", value) or
                        any(int(page) >= 16 for page in value.split(","))):
                    self._serve_json({"error": "Invalid pages parameter"}, 400)
                    return
                pages = {int(page) for page in value.split(",")}
            artifacts = {}
            for key, metadata in sorted(self.server.mock_icon_metadata.items()):
                png = self.server.mock_icons.get(key, b"")
                if (((key in keys) if pages is None else (int(key.split("_")[1]) in pages)) and len(png) >= 24 and
                        png.startswith(b"\x89PNG\r\n\x1a\n") and
                        png[8:16] == b"\x00\x00\x00\rIHDR" and
                        int.from_bytes(png[16:20], "big") == metadata["width"] and
                        int.from_bytes(png[20:24], "big") == metadata["height"]):
                    artifacts[key] = copy.deepcopy(metadata)
            self._serve_json({"artifacts": artifacts, "cache_count": 0})
        elif path == "/api/component/named-colors/config":
            self._serve_json(self.server.mock_named_colors)
        elif path == "/api/component/image-library/config":
            if self._file_manager_descriptor("images") is None:
                self._serve_json({"success": False, "message": "Image library unavailable"}, 404)
            else:
                self._serve_json(self.server.mock_image_library_config)
        elif path in ("/api/component/button-defaults/config", "/api/component/pad-defaults/config",
                      "/api/component/fonts/config"):
            active = getattr(self.server, "mock_typography", {"default_font": "@builtin", "base_text_size": 0})
            saved = self.server.mock_defaults
            self._serve_json({**saved, "firmware_defaults": {**self._firmware_defaults(), "default_font": "@builtin", "base_text_size": 0},
                              "typography_status": {"active_font": active["default_font"], "active_base_text_size": active["base_text_size"],
                                                    "board_medium_size": 24, "ttf_supported": self._fonts_available(),
                                                    "reboot_required": active["default_font"] != saved.get("default_font", "@builtin") or
                                                    active["base_text_size"] != saved.get("base_text_size", 0)}})
        elif path in ("/api/component/alarms/config", "/api/component/alarms/status"):
            if not self._alarm_capable():
                self._serve_json({"error": "Alarm unavailable"}, 404)
            else:
                self._serve_json(self.server.mock_alarms if path.endswith("/config") else self.server.mock_alarm_status)
        elif path == "/api/component/boot-actions/config":
            if self._profile() not in ("esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive"):
                self._serve_json({"error": "Boot actions unavailable"}, 404)
            else:
                self._serve_json({"action_format_version": 1, "actions": self.server.mock_boot_actions})
        elif path == "/api/boot-logo":
            if self._profile() not in ("esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive"):
                self._serve_json({"error": "Startup logo unavailable"}, 404)
            else:
                active_slot = self.server.mock_config.get("boot_logo_slot", 255)
                slots = self.server.mock_boot_logo_slots
                self._serve_json({
                    "active_slot": active_slot,
                    "slot0_available": 0 in slots,
                    "slot1_available": 1 in slots,
                })
        elif path == "/api/boot-logo/thumbnail":
            slot_text = query.get("slot", [""])[0]
            if slot_text not in ("0", "1"):
                self._serve_json({"error": "Slot must be 0 or 1"}, 400)
            elif int(slot_text) not in self.server.mock_boot_logo_slots:
                self._serve_json({"error": "Logo preview is unavailable"}, 404)
            else:
                data, content_type = self.server.mock_boot_logo_slots[int(slot_text)]
                self._serve_bytes(data, content_type)
        elif path == "/api/bindings":
            schema = copy.deepcopy(self.server.pad_fixture["binding_schema"])
            # Generated by: build/host-tests/tests/test_binding_schema_full --emit-json
            docs = json.loads((MOCK_DIR / "binding-docs.json").read_text(encoding="utf-8"))
            schema["schemes"].append(next(scheme for scheme in docs["schemes"] if scheme["name"] == "color"))
            if self._voice_notes_capable():
                voice_keys = next(scheme["keys"] for scheme in docs["schemes"]
                                  if scheme["name"] == "voice_note")
                schema["schemes"].append({"name": "voice_note", "min_params": 1, "max_params": 1,
                    "widget_max_params": 1, "format_param": -1, "validation_mode": 0,
                    "free_form": False, "keys": voice_keys})
            if not self._mqtt_capable():
                schema["schemes"] = [scheme for scheme in schema["schemes"] if scheme["name"] != "mqtt"]
            if self._profile() != "esp32-p4-lcd4b":
                schema["schemes"] = [scheme for scheme in schema["schemes"] if scheme["name"] != "ha"]
            if self._profile() == "reterminal-e1003-frame":
                schema["schemes"] = [scheme for scheme in schema["schemes"] if scheme["name"] != "ext"]
            if "docs" in query:
                available = {scheme["name"] for scheme in schema["schemes"]}
                docs["schemes"] = [s for s in docs["schemes"] if s["name"] not in ("alarm", "ha", "ext", "voice_note") or s["name"] in available]
                mqtt_scheme = next((scheme for scheme in docs["schemes"] if scheme["name"] == "mqtt"), None)
                if mqtt_scheme:
                    if not self._mqtt_configured():
                        mqtt_scheme["status"] = "No MQTT broker configured"
                    else:
                        mqtt_scheme.pop("status", None)
                self._serve_json(docs)
            else:
                self._serve_json(schema)
        elif path == "/api/pad/blocks":
            self._serve_json(self.server.pad_fixture["blocks"])
        elif path == "/api/pad/button_sizes":
            try:
                cols = int(query.get("cols", ["0"])[0])
                rows = int(query.get("rows", ["0"])[0])
                if not 1 <= cols <= 10 or not 1 <= rows <= 10:
                    raise ValueError()
            except ValueError:
                self._serve_json({"error": "Invalid grid dimensions"}, 400)
                return
            defaults = self.server.mock_defaults
            gap = int(defaults.get("button_spacing_px", 6))
            margin = int(defaults.get("pixel_shift_distance_px", self._firmware_defaults()["pixel_shift_distance_px"]))
            width = 720 - 2 * margin - int(defaults.get("pad_inset_left_px", 0)) - int(defaults.get("pad_inset_right_px", 0))
            height = 720 - 2 * margin - int(defaults.get("pad_inset_top_px", 0)) - int(defaults.get("pad_inset_bottom_px", 0))
            self._serve_json({"display_w": 720, "display_h": 720,
                              "button_w": max(0, width - gap * (cols - 1)) // cols,
                              "button_h": max(0, height - gap * (rows - 1)) // rows,
                              "padding": 4, "gap": gap, "pixel_shift_margin": margin, "font_small_h": 18})
        elif path == "/api/extensions":
            self._serve_json(self.server.pad_fixture["extensions"])
        elif path == "/api/health":
            self._serve_json(self._health())
        elif path == "/api/health/history":
            self._serve_json(self._health_history())
        elif path == "/api/logs":
            self._serve_logs(query)
        elif path == "/api/logs/crash":
            self._serve_json({"available": True, "size": 1024, "partition_size": 65536,
                              "task": "loopTask", "pc": "0x40012345",
                              "panic_reason": "Mock panic: <script> & text",
                              "elf_sha256": "0123456789abcdef" * 4,
                              "architecture": "riscv", "exception_cause": 7, "trap_value": "0x500d2000",
                              "current_reset_reason": 3, "current_elf_sha256": "fedcba9876543210" * 4,
                              "registers": {"MEPC": "0x40012345", "RA": "0x400cfc8c", "SP": "0x4ff41350",
                                            "MSTATUS": "0x00001880", "MTVEC": "0x4ff00003",
                                            "MCAUSE": "0x00000007", "MTVAL": "0x500d2000",
                                            **{f"A{index}": "0x00000000" for index in range(8)}}})
        elif path == "/api/logs/crash/download":
            self._serve_bytes(bytes(range(256)) * 4, "application/octet-stream")
        elif path == "/api/component/epaper-status/status":
            self._serve_json(self._epaper_status())

        # Fragment API — production fragments take precedence.
        elif path.startswith("/api/component/voice-notes/"):
            if not self._voice_notes_capable():
                self._serve_json({"error": "Voice notes unavailable"}, 404)
            elif path.endswith("/status"):
                job = self.server.mock_voice_transcription
                if job["state"] == "preparing" and (self.server.mock_voice_automatic_active or
                        time.monotonic() - self.server.mock_voice_transcription_started >= 1):
                    if job["note_id"] in self.server.mock_voice_notes:
                        self.server.mock_voice_transcripts[job["note_id"]] = {
                            "text": "A sample transcript for local development.",
                            "model": self.server.mock_config.get("voice_notes_transcription_deployment", ""), "created_at": MOCK_NOW_EPOCH}
                    job["state"] = "ready"
                    if (self.server.mock_voice_chain and
                            all(self.server.mock_config.get("voice_notes_llm_" + key)
                                for key in ("endpoint", "deployment", "api_key")) and
                            job["note_id"] not in self.server.mock_voice_enrichments and
                            not self.server.mock_voice_recording):
                        self.server.mock_voice_enrichment = {
                            "state": "preparing", "note_id": job["note_id"], "error": ""}
                        self.server.mock_voice_transcription_started = time.monotonic()
                    self.server.mock_voice_chain = False
                    self.server.mock_voice_automatic_active = False
                config = self.server.mock_config
                configured = all(config.get("voice_notes_transcription_" + key)
                                 for key in ("endpoint", "deployment", "api_key"))
                llm_configured = all(config.get("voice_notes_llm_" + key)
                                     for key in ("endpoint", "deployment", "api_key"))
                enrichment = self.server.mock_voice_enrichment
                if enrichment["state"] == "preparing" and time.monotonic() - self.server.mock_voice_transcription_started >= 1:
                    note_id = enrichment["note_id"]
                    if note_id in self.server.mock_voice_notes:
                        self.server.mock_voice_enrichments[note_id] = {
                            "title": "Sample voice note", "summary": "A sample summary for local development.",
                            "model": config.get("voice_notes_llm_deployment", ""), "created_at": MOCK_NOW_EPOCH}
                    enrichment["state"] = "ready"
                pending = sorted((self.server.mock_voice_note_times[note_id], note_id,
                                  "transcription" if note_id not in self.server.mock_voice_transcripts else "enrichment")
                                 for note_id in self.server.mock_voice_notes
                                 if note_id not in self.server.mock_voice_transcripts or
                                 (llm_configured and note_id not in self.server.mock_voice_enrichments))
                processing = {"state": "idle", "reason": "none", "service": "none"}
                if job["state"] == "preparing" or enrichment["state"] == "preparing":
                    processing["state"] = "running"
                    processing["service"] = "transcription" if job["state"] == "preparing" else "enrichment"
                elif config.get("voice_notes_auto_process", False) and pending:
                    pending_service = pending[0][2]
                    if pending_service == "transcription" and not configured:
                        processing = {"state": "blocked", "reason": "configuration"}
                    elif self.server.mock_voice_recording:
                        processing = {"state": "waiting", "reason": "recording"}
                    elif not self.server.mock_voice_resource_available:
                        processing = {"state": "waiting", "reason": "update"}
                    elif not self.server.mock_voice_online:
                        processing = {"state": "waiting", "reason": "offline"}
                    elif self.server.mock_voice_retry or self.server.mock_voice_cooldown:
                        processing = {"state": "waiting", "reason": "retry"}
                    else:
                        if pending_service == "transcription":
                            job = {"state": "preparing", "note_id": pending[0][1], "error": ""}
                            self.server.mock_voice_transcription = job
                            self.server.mock_voice_automatic_active = True
                            self.server.mock_voice_chain = bool(llm_configured)
                        else:
                            enrichment = {"state": "preparing", "note_id": pending[0][1], "error": ""}
                            self.server.mock_voice_enrichment = enrichment
                            self.server.mock_voice_transcription_started = time.monotonic()
                        processing["state"] = "running"
                processing.setdefault("service", "transcription" if processing["state"] != "idle" else "none")
                self._serve_json({"recording": {"state": "idle", "session_active": self.server.mock_voice_recording, "duration_ms": 0, "scenario": None, "error": ""},
                                  "last_saved": {"id": ""}, "transcription": {**job, "retry_status": ""},
                                  "processing": processing, "transcription_configured": bool(configured),
                                  "enrichment": {**enrichment, "retry_status": ""}, "enrichment_configured": bool(llm_configured),
                                  "backend": "sd_spi" if self._profile() == "reterminal-sticky-interactive" else "sdmmc",
                                  "total_bytes": 4 * 1024 * 1024,
                                  "free_bytes": 3 * 1024 * 1024})
            elif path.endswith("/list"):
                self._serve_json({"entries": [
                    {"id": clip_id, "created_at": self.server.mock_voice_note_times[clip_id],
                     "size_bytes": len(data), "duration_ms": (len(data) - 44) // 32,
                     "sample_rate": 16000, "channels": 1,
                     "has_transcript": clip_id in self.server.mock_voice_transcripts,
                     "has_enrichment": clip_id in self.server.mock_voice_enrichments,
                     "title": self.server.mock_voice_enrichments.get(clip_id, {}).get("title"),
                     "enrichment_error": ""}
                    for clip_id, data in self.server.mock_voice_notes.items()]})
            elif path.endswith("/detail"):
                clip_id = query.get("id", [""])[0]
                if not re.fullmatch(r"[0-9a-f]{16}", clip_id):
                    self._serve_json({"message": "Invalid note ID"}, 400)
                elif clip_id not in self.server.mock_voice_notes:
                    self._serve_json({"message": "Note not found"}, 404)
                else:
                    data = self.server.mock_voice_notes[clip_id]
                    self._serve_json({"note": {"id": clip_id, "created_at": self.server.mock_voice_note_times[clip_id],
                        "size_bytes": len(data), "duration_ms": (len(data) - 44) // 32,
                        "sample_rate": 16000, "channels": 1},
                        "transcript": self.server.mock_voice_transcripts.get(clip_id),
                        "enrichment": self.server.mock_voice_enrichments.get(clip_id), "enrichment_error": ""})
            elif path.endswith("/file"):
                clip_id = query.get("id", [""])[0]
                if not re.fullmatch(r"[0-9a-f]{16}", clip_id):
                    self._serve_json({"message": "Invalid note ID"}, 400)
                elif clip_id not in self.server.mock_voice_notes:
                    self._serve_json({"message": "Note not found"}, 404)
                else:
                    data = self.server.mock_voice_notes[clip_id]
                    range_header = self.headers.get("Range")
                    headers = {"Accept-Ranges": "bytes", "X-Content-Type-Options": "nosniff"}
                    if "download" in query:
                        headers["Content-Disposition"] = f'attachment; filename="{clip_id}.wav"'
                    if range_header:
                        match = re.fullmatch(r"bytes=([0-9]*)-([0-9]*)", range_header)
                        first, last = match.groups() if match else ("", "")
                        valid = bool(match and (first or last) and
                                     all(not value or int(value) <= 0xffffffffffffffff for value in (first, last)))
                        if valid and not first:
                            length = int(last)
                            valid = length > 0
                            start, end = max(0, len(data) - length), len(data) - 1
                        elif valid:
                            start = int(first)
                            end = min(int(last), len(data) - 1) if last else len(data) - 1
                            valid = start < len(data) and start <= end
                        if not valid:
                            headers["Content-Range"] = f"bytes */{len(data)}"
                            self._serve_bytes(b"", "text/plain", 416, headers)
                        else:
                            headers["Content-Range"] = f"bytes {start}-{end}/{len(data)}"
                            self._serve_bytes(data[start:end + 1], "audio/wav", 206, headers)
                    else:
                        self._serve_bytes(data, "audio/wav", 200, headers)
            else:
                self._serve_json({"error": "Unknown voice notes action"}, 404)
        elif path == "/api/component/microphone/levels":
            if not self._microphone_capable():
                self._serve_json({"error": "Microphone unavailable"}, 404)
            elif not self.headers.get("X-Microphone-Test"):
                self._serve_json({"error": "Browser request required"}, 403)
            else:
                state = query.get("state", ["normal"])[0]
                gain = self.server.mock_config.get("current_microphone_gain_db",
                                                  self.server.mock_config.get("microphone_gain_db", 0))
                amplitude = 10 ** (gain / 20)
                payload = {"available": state != "unavailable", "ota": state == "ota", "sampled": True,
                           "in_use": state == "busy", "fresh": state not in ("stale", "unavailable", "ota"),
                           "rms": min(32768, round(7500 * amplitude)),
                           "peak": 32768 if state == "clipped" else min(32767, round(18000 * amplitude)),
                           "input_full_scale": state == "clipped",
                           "gain_clipped": state == "clipped" or 18000 * amplitude > 32767}
                self._serve_bytes(json.dumps(payload).encode("utf-8"), "application/json",
                                  headers={"Cache-Control": "no-store"})
        elif path == "/api/component/microphone/stream":
            self._serve_json({"error": "Live audio is unavailable in the development server"}, 503)
        elif path.startswith("/api/section/"):
            fragment = path[len("/api/section/"):]
            provider = {"music": "music", "sounds": "sounds", "camera-snapshots": "snapshots"}.get(fragment)
            if provider and self._file_manager_descriptor(provider) is None:
                self.send_error(404, "File provider unavailable")
                return
            if fragment == "microphone" and not self._microphone_capable():
                self.send_error(404, "Microphone unavailable")
                return
            if fragment in ("voice-notes", "voice-notes-settings") and not self._voice_notes_capable():
                self.send_error(404, "Voice notes unavailable")
                return
            if fragment == "bluetooth" and not self._bthome_capable():
                self.send_error(404, "BTHome events unavailable")
                return
            if fragment == "power-savings" and self._profile() != "reterminal-sticky-interactive":
                self._serve_json({"error": "Power savings is unavailable"}, 404)
                return
            if fragment == "external-data" and self._profile() not in ("esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive"):
                self.send_error(404, "External data unavailable")
                return
            if fragment in ("alarm-schedule", "alarm-behavior") and not self._alarm_capable():
                self.send_error(404, "Alarm unavailable")
                return
            if not all(c.isalnum() or c in "-_" for c in fragment) or not fragment:
                self.send_error(400, "Invalid section ID")
                return
            candidates = [
                EPAPER_WEB_DIR / f"{fragment}.fragment.html",
                APP_WEB_DIR / f"{fragment}.fragment.html",
                PROTO_DIR / "fragments" / f"{fragment}.fragment.html",
            ]
            for frag in candidates:
                if frag.is_file():
                    html = render(frag, APP_WEB_DIR, "esp32-macropad", "ESP32 Macropad (Local Mock)",
                                  "dev-mock", self._profile() != "esp32-p4-lcd4b",
                                  has_binding_help=False,
                                  widget_flags=self._portal_flags(),
                                  has_microphone_streaming=self._microphone_capable())
                    self._serve_bytes(html.encode("utf-8"), "text/html; charset=utf-8")
                    return
            self.send_error(404, f"Fragment not found: {fragment}")

        else:
            self.send_error(404, "Not found")

    def do_POST(self):
        parsed = urlparse(self.path)
        path = parsed.path
        query = parse_qs(parsed.query)
        if path.startswith("/api/files/"):
            self._file_manager_mutate(path, query, "POST")
            return
        length = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(length) if length else b""

        if path == "/api/sounds/play":
            descriptor = self._file_manager_descriptor("sounds")
            name = query.get("name", [""])[0]
            sound = "/sounds/" + name + ".mp3"
            if descriptor is None:
                self._serve_json({"success": False, "message": "Sounds unavailable"}, 404)
            elif not self._file_manager_path_valid(descriptor, sound, False):
                self._serve_json({"success": False, "message": "Invalid sound ID"}, 400)
            elif sound not in self.server.mock_file_data:
                self._serve_json({"success": False, "message": "Sound not found"}, 404)
            else:
                self._serve_json({"status": "ok"})
            return
        if path == "/api/templates":
            if not self._template_catalog_available():
                self._serve_json({"success": False, "message": "Template catalog unavailable",
                                  "code": "catalog_unavailable"}, 404)
                return
            if len(body) > 131072:
                self._serve_json({"success": False, "message": "Template catalog exceeds 128 KiB",
                                  "code": "input_limit"}, 413)
                return
            if self.server.scenario == "save-error":
                self._serve_json({"success": False, "message": "Mock template catalog save failure",
                                  "code": "storage_failed"}, 500)
                return
            try:
                catalog = json.loads(body.decode("utf-8"))
            except (UnicodeDecodeError, ValueError):
                self._serve_json({"success": False, "message": "Template catalog is not valid JSON",
                                  "code": "invalid_json"}, 400)
                return
            if (not isinstance(catalog, dict) or type(catalog.get("schema")) is not int or
                    catalog["schema"] != 2 or not isinstance(catalog.get("templates"), list)):
                self._serve_json({"success": False, "message": "Invalid template catalog envelope",
                                  "code": "invalid_schema"}, 400)
                return
            self.server.mock_template_catalog = catalog
            self.server.mock_template_generation += 1
            self._serve_json({"success": True, "generation": self.server.mock_template_generation})
            return

        if path in ("/api/component/voice-notes/process", "/api/component/voice-notes/retranscribe",
                    "/api/component/voice-notes/regenerate"):
            if not self._voice_notes_capable():
                self._serve_json({"message": "Voice Notes unavailable"}, 404)
                return
            clip_id = query.get("id", [""])[0]
            config = self.server.mock_config
            if not re.fullmatch(r"[0-9a-f]{16}", clip_id):
                self._serve_json({"message": "Invalid note ID"}, 400)
            elif clip_id not in self.server.mock_voice_notes:
                self._serve_json({"message": "Note not found"}, 404)
            elif (self.server.mock_voice_transcription["state"] == "preparing" or
                  self.server.mock_voice_enrichment["state"] == "preparing"):
                self._serve_json({"message": "Device is busy"}, 409)
            elif path.endswith("/retranscribe") and clip_id not in self.server.mock_voice_transcripts:
                self._serve_json({"message": "Required saved result is missing"}, 409)
            elif path.endswith("/regenerate") and (clip_id not in self.server.mock_voice_transcripts or
                                                    clip_id not in self.server.mock_voice_enrichments):
                self._serve_json({"message": "Required saved result is missing"}, 409)
            elif path.endswith("/process") and clip_id in self.server.mock_voice_transcripts and clip_id in self.server.mock_voice_enrichments:
                self._serve_json({"success": True, "note_id": clip_id, "state": "unchanged"})
            elif self.server.mock_voice_cooldown:
                self._serve_json({"message": "Rate limited. Please try again later."}, 429)
            elif not all(config.get("voice_notes_" + ("llm_" if path.endswith("/regenerate") or
                    (path.endswith("/process") and clip_id in self.server.mock_voice_transcripts) else "transcription_") + key)
                    for key in ("endpoint", "deployment", "api_key")):
                self._serve_json({"message": "Processing service is not configured"}, 400)
            elif self.server.mock_voice_recording or not self.server.mock_voice_resource_available:
                self._serve_json({"message": "Device is busy"}, 409)
            elif not self.server.mock_voice_online:
                self._serve_json({"message": "Wi-Fi disconnected"}, 503)
            else:
                if path.endswith("/regenerate") or (path.endswith("/process") and clip_id in self.server.mock_voice_transcripts):
                    self.server.mock_voice_enrichment = {"state": "preparing", "note_id": clip_id, "error": ""}
                else:
                    self.server.mock_voice_transcription = {"state": "preparing", "note_id": clip_id, "error": ""}
                    self.server.mock_voice_chain = path.endswith("/process")
                self.server.mock_voice_transcription_started = time.monotonic()
                self._serve_json({"success": True, "note_id": clip_id, "state": "accepted"}, 202)
            return

        if path == "/api/mqtt/inspect":
            if not self._mqtt_capable():
                self._serve_json({"error": "MQTT inspection unavailable"}, 404)
                return
            if not self._mqtt_configured():
                self._serve_json({"error": "broker_unconfigured"}, 503)
                return
            if len(body) > 826:
                self._serve_json({"error": "body_too_large"}, 400)
                return
            try:
                data = json.loads(body.decode("utf-8"))
            except (UnicodeDecodeError, json.JSONDecodeError):
                self._serve_json({"error": "invalid_topic_or_json"}, 400)
                return
            topic = data.get("topic") if isinstance(data, dict) and len(data) == 1 else None
            if not isinstance(topic, str):
                self._serve_json({"error": "invalid_topic_or_json"}, 400)
                return
            try:
                topic_bytes = topic.encode("utf-8")
            except UnicodeEncodeError:
                self._serve_json({"error": "invalid_topic_or_json"}, 400)
                return
            if (not 1 <= len(topic_bytes) <= 127 or "\0" in topic or
                    any(char in topic for char in "+#;[]|")):
                self._serve_json({"error": "invalid_topic_or_json"}, 400)
                return
            scenario = topic.rsplit("/", 1)[-1] if topic.startswith("mock/") else "received"
            if scenario == "disconnected":
                self._serve_json({"error": "broker_disconnected"}, 503)
                return
            if scenario == "capacity":
                self._serve_json({"error": "capacity_exhausted"}, 429)
                return

            handle = self.server.mock_mqtt_next_handle
            self.server.mock_mqtt_next_handle += 1
            inspection = {
                "handle": handle, "status": "waiting", "received": False,
                "truncated": False, "cached": False,
            }
            if scenario == "failed":
                inspection.update(status="failed", error="subscribe_failed")
            elif scenario == "expired":
                inspection.update(status="expired", error="expired")
            elif scenario == "empty":
                inspection.update(status="received", received=True, sample="")
            elif scenario == "zero":
                inspection.update(status="received", received=True, sample="0")
            elif scenario == "timeout":
                inspection.update(status="failed", error="timeout")
            elif scenario == "placeholder":
                inspection.update(status="received", received=True, sample="---")
            elif scenario == "error":
                inspection.update(status="received", received=True, sample="ERR:mock")
            elif scenario == "malformed":
                inspection.update(status="received", received=True, sample='{"temperature":')
            elif scenario == "truncated":
                inspection.update(status="received", received=True,
                                  truncated=True, sample="x" * 2047)
            elif scenario == "received":
                inspection.update(status="received", received=True,
                                  sample='{"temperature":21.37,"active":true,"nested":{"value":"ok"}}')
            elif scenario != "waiting":
                self._serve_json({"error": "invalid_topic_or_json"}, 400)
                return
            self.server.mock_mqtt_inspections[handle] = inspection
            self._serve_json({"handle": handle, "status": "queued"}, 202)
            return

        if path == "/api/icons/source":
            content_type = self.headers.get_content_type()
            maximum = 512 * 1024 if content_type == "image/png" else 64 * 1024
            if content_type not in ("image/png", "application/json"):
                self._serve_json({"error": "Expected image/png or application/json"}, 415)
                return
            if len(body) > maximum:
                self._serve_json({"error": "Icon source exceeds its size limit"}, 413)
                return
            if content_type == "image/png":
                if not self._valid_png_source(body):
                    self._serve_json({"error": "Invalid PNG source"}, 400)
                    return
                source = {"kind": "color", "media_type": "image/png", "data": base64.b64encode(body).decode("ascii")}
            else:
                try:
                    source = json.loads(body.decode("utf-8"))
                except (UnicodeDecodeError, json.JSONDecodeError):
                    self._serve_json({"error": "Invalid icon source"}, 400)
                    return
                if not isinstance(source, dict) or source.get("media_type") != "image/svg+xml":
                    self._serve_json({"error": "Expected catalog SVG JSON"}, 400)
                    return
            if not self._valid_icon_source(source):
                self._serve_json({"error": "Invalid icon source"}, 400)
                return
            source_id = f"s_{self.server.mock_icon_source_counter:024x}"
            self.server.mock_icon_source_counter += 1
            self.server.mock_icon_sources[source_id] = source
            self._serve_json({"id": source_id}, 201)
            return

        if path == "/api/component/boot-actions/config":
            if self._profile() not in ("esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive"):
                self._serve_json({"error": "Boot actions unavailable"}, 404)
                return
            try:
                data = json.loads(body.decode("utf-8")) if body else {}
                actions = data["actions"]
                if type(data.get("action_format_version")) is not int or data["action_format_version"] != 1:
                    raise ValueError()
                if (not isinstance(actions, list) or len(actions) > 3 or
                    not all(isinstance(action, dict) and isinstance(action.get("op"), str) and
                            action["op"] and isinstance(action.get("args"), dict) and "type" not in action
                            for action in actions)):
                    raise ValueError()
            except (UnicodeDecodeError, json.JSONDecodeError, KeyError, TypeError, ValueError):
                self._serve_json({"error": "Invalid boot actions"}, 400)
                return
            if self.server.scenario == "save-error":
                self._serve_json({"error": "Mock boot-action save failure"}, 503)
                return
            self.server.mock_boot_actions = copy.deepcopy(actions)
            self._serve_json({"success": True})
            return

        if path == "/api/boot-logo/upload":
            if self._profile() not in ("esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive"):
                self._serve_json({"error": "Startup logo unavailable"}, 404)
                return
            if not body or len(body) > 1024 * 1024:
                self._serve_json({"message": "Image is empty or exceeds 1 MiB"}, 413)
                return
            if body.startswith(b"\x89PNG\r\n\x1a\n"):
                content_type = "image/png"
            elif body.startswith(b"\xff\xd8") and body.endswith(b"\xff\xd9"):
                content_type = "image/jpeg"
            else:
                self._serve_json({"message": "Use PNG or baseline (non-progressive) JPEG, up to 1 MiB and 1,000,000 pixels"}, 400)
                return
            if self.server.scenario == "save-error":
                self._serve_json({"message": "Mock logo storage failure"}, 507)
                return
            active_slot = self.server.mock_config.get("boot_logo_slot", 255)
            slot = 1 if active_slot == 0 else 0
            self.server.mock_boot_logo_slots[slot] = (body, content_type)
            self._serve_json({"success": True, "slot": slot})
            return

        if path.startswith("/api/component/alarms/") or path == "/__mock/alarm":
            if not self._alarm_capable():
                self._serve_json({"error": "Alarm unavailable"}, 404)
                return
            try:
                data = json.loads(body.decode("utf-8")) if body else {}
                if not isinstance(data, dict):
                    raise ValueError()
            except (UnicodeDecodeError, ValueError):
                self._serve_json({"error": "Invalid JSON"}, 400)
                return
            if path in ("/api/component/alarms/config", "/api/component/alarms/schedule", "/api/component/alarms/behavior"):
                if not path.endswith("/config"):
                    section = path.rsplit("/", 1)[1]
                    fields = {"enabled", "hour", "minute", "weekdays"} if section == "schedule" else {
                        "action_format_version", "lateness_minutes", "snooze_minutes", "auto_dismiss_minutes", "on_ring", "on_stop"}
                    if set(data) != fields:
                        self._serve_json({"error": "Alarm section requires exactly its own fields"}, 400)
                        return
                    merged = json.loads(json.dumps(self.server.mock_alarms))
                    for key, value in data.items():
                        if key in ("action_format_version", "lateness_minutes"):
                            merged[key] = value
                        else:
                            merged["1"][key] = value
                    data = merged
                slot = data.get("1", {})
                catalog = self._device_info(include_catalog=True)["catalog"]
                if (set(data) not in ({"1", "lateness_minutes", "action_format_version"},
                                     {"1", "lateness_minutes", "action_format_version", "config_reset"})
                    or ("config_reset" in data and type(data["config_reset"]) is not bool)
                    or type(data.get("action_format_version")) is not int or data["action_format_version"] != 1
                    or type(data.get("lateness_minutes")) is not int
                    or not 0 <= data["lateness_minutes"] <= 10080 or type(slot.get("enabled")) is not bool
                        or any(type(slot.get(key)) is not int or not minimum <= slot[key] <= maximum for key, minimum, maximum in
                               (("hour", 0, 23), ("minute", 0, 59), ("weekdays", 0, 127), ("snooze_minutes", 1, 1440), ("auto_dismiss_minutes", 1, 1440)))
                        or any(not isinstance(slot.get(key), list) or len(slot[key]) > 3
                               or any(not valid_alarm_hook(action, catalog) for action in slot[key]) for key in ("on_ring", "on_stop"))):
                    self._serve_json({"error": "Invalid alarm config"}, 400)
                    return
                if self.server.scenario == "save-error":
                    self._serve_json({"error": "Mock alarm save failure"}, 503)
                    return
                if data != self.server.mock_alarms:
                    self.server.mock_alarm_status.update(active_id=0, state="idle", enabled=slot["enabled"], once_epoch=0, once_local="")
                    if slot["enabled"] and not slot["weekdays"]:
                        environment = dict(os.environ, TZ=self.server.mock_config.get("timezone", "Europe/Brussels"))
                        today = subprocess.run(["date", f"--date=@{MOCK_NOW_EPOCH}", "+%Y-%m-%d"], env=environment,
                                               capture_output=True, text=True, check=True).stdout.strip()
                        for offset in range(2):
                            day = date.fromisoformat(today) + timedelta(days=offset)
                            target = f"{day} {slot['hour']:02}:{slot['minute']:02}"
                            result = subprocess.run(["date", f"--date={target}", "+%s|%Y-%m-%d %H:%M"], env=environment,
                                                    capture_output=True, text=True, check=True).stdout.strip()
                            epoch, local = result.split("|")
                            if int(epoch) > MOCK_NOW_EPOCH:
                                self.server.mock_alarm_status.update(once_epoch=int(epoch), once_local=local)
                                break
                data["config_reset"] = False
                self.server.mock_alarms = data
                self.server.mock_alarm_status["lateness_minutes"] = data["lateness_minutes"]
            elif path == "/api/component/alarms/snooze":
                if self.server.mock_alarm_status["state"] == "ringing":
                    self.server.mock_alarm_status["state"] = "snoozed"
            elif path == "/api/component/alarms/cancel":
                self.server.mock_alarm_status.update(active_id=0, state="idle")
            elif path == "/__mock/alarm":
                self.server.mock_alarm_status.update(data)
                slot = self.server.mock_alarms["1"]
                if data.get("state") == "ringing" and slot["enabled"] and not slot["weekdays"]:
                    slot["enabled"] = False
                    self.server.mock_alarm_status.update(enabled=False, once_epoch=0, once_local="")
            else:
                self._serve_json({"error": "Unknown alarm operation"}, 404)
                return
            self._serve_json({"success": True})
            return

        if path in ("/api/pad", "/api/pad/resolve", "/api/component/button-defaults/config",
                    "/api/component/named-colors/config",
                    "/api/component/image-library/config",
                    "/api/component/pad-defaults/config", "/api/component/fonts/config",
                    "/api/component/dialog-appearance/test",
                    "/api/component/display/screen", "/api/recipes/catalog", "/__mock/reset"):
            try:
                data = json.loads(body.decode("utf-8")) if body else {}
                if not isinstance(data, dict):
                    raise ValueError()
            except (UnicodeDecodeError, ValueError):
                self._serve_json({"error": "Invalid JSON object"}, 400)
                return
            if path == "/api/component/named-colors/config":
                if len(data) > 32 or any(not re.fullmatch(r"[a-z0-9_-]{1,24}", name) or
                                         not isinstance(color, str) or not re.fullmatch(r"#[0-9a-fA-F]{6}", color)
                                         for name, color in data.items()):
                    self._serve_json({"error": "Invalid named colors"}, 400)
                    return
                self.server.mock_named_colors = data
            elif path == "/api/component/dialog-appearance/test":
                if data.get("type") not in {"notification", "confirmation"} or not isinstance(data.get("appearance"), dict):
                    self._serve_json({"error": "Invalid dialog appearance test"}, 400)
                    return
                if self.server.scenario == "save-error":
                    self._serve_json({"error": "Mock display unavailable"}, 503)
                    return
                self.server.mock_dialog_test = copy.deepcopy(data)
            elif path == "/api/recipes/catalog":
                if len(body) > 64 * 1024:
                    self._serve_json({"error": "Recipe catalog exceeds 64 KiB"}, 413)
                    return
                if type(data.get("schema")) is not int or data["schema"] != 1 or not isinstance(data.get("catalog_version"), str) or not data["catalog_version"] or not isinstance(data.get("recipes"), list):
                    self._serve_json({"error": "Invalid recipe catalog envelope"}, 400)
                    return
                self.server.mock_recipe_catalog = data
            elif path == "/__mock/reset":
                scenario = data.get("scenario", "normal")
                if scenario not in SCENARIOS:
                    self._serve_json({"error": "Unknown mock scenario"}, 400)
                    return
                reset_pad_fixtures(self.server, scenario)
            elif path == "/api/pad":
                page = self._page(query)
                if page is None:
                    return
                if self.server.scenario == "save-error":
                    self._serve_json({"error": "Mock pad save failure"}, 503)
                    return
                if not self._valid_pad(data):
                    self._serve_json({"error": "Invalid pad layout"}, 400)
                    return
                self.server.mock_pads[page] = data
            elif path == "/api/component/image-library/config":
                if self._file_manager_descriptor("images") is None:
                    self._serve_json({"success": False, "message": "Image library unavailable"}, 404)
                    return
                directory = data.get("directory", "/images")
                interval = data.get("interval_seconds", 10)
                if (not isinstance(directory, str) or len(directory.encode("utf-8")) > 191 or
                        not re.fullmatch(r"/images(?:/(?!\.\.?$)[^/\\\x00-\x1f\x7f]+)?", directory) or
                        type(interval) is not int or not 0 <= interval <= 3600):
                    self._serve_json({"success": False, "message": "Invalid slideshow configuration"}, 400)
                    return
                self.server.mock_image_library_config = {"directory": directory, "interval_seconds": interval}
            elif path in ("/api/component/button-defaults/config", "/api/component/pad-defaults/config",
                          "/api/component/fonts/config"):
                font = data.get("default_font", "@builtin")
                size = data.get("base_text_size", 0)
                if not isinstance(font, str) or (font != "@builtin" and not re.fullmatch(r"[a-z0-9_-]{1,31}", font)) or \
                        type(size) is not int or not 0 <= size <= 65535:
                    self._serve_json({"error": "Invalid typography settings"}, 400)
                    return
                pad_fields = {"default_pad_bg_color", "button_spacing_px", "pixel_shift_distance_px",
                              "pad_inset_top_px", "pad_inset_right_px", "pad_inset_bottom_px", "pad_inset_left_px"}
                button_fields = {"bg_color", "bg_opacity", "fg_color", "border_color", "border_width",
                                 "corner_radius", "content_pad", "icon_color", "icon_badge_color",
                                 "icon_badge_padding", "icon_position", "label_top_style", "label_center_style",
                                 "label_bottom_style", "button_shadow_enabled", "button_shadow_type",
                                 "button_shadow_color_mode", "button_shadow_color", "button_shadow_darken_pct",
                                 "button_shadow_offset_x_px", "button_shadow_offset_y_px", "button_shadow_drop_blur_px"}
                fields = (pad_fields if "/pad-defaults/" in path else
                          {"default_font", "base_text_size"} if "/fonts/" in path else button_fields)
                self.server.mock_defaults = {**{key: value for key, value in self.server.mock_defaults.items() if key not in fields},
                                             **{key: value for key, value in data.items() if key in fields}}
            elif path == "/api/component/display/screen":
                target = data.get("screen")
                if target not in {screen["id"] for screen in self._device_info()["available_screens"]}:
                    self._serve_json({"error": "Unknown screen"}, 400)
                    return
                self.server.mock_screen = target
            else:
                button = data.get("button", {})
                bindings = data.get("bindings", [])
                if not isinstance(bindings, list) or not all(isinstance(value, str) for value in bindings):
                    self._serve_json({"error": "Invalid bindings"}, 400)
                    return
                if not isinstance(button, dict) or not all(isinstance(value, str) for value in button.values()):
                    self._serve_json({"error": "Invalid button bindings"}, 400)
                    return
                page = str(data.get("screen", "pad_0")).removeprefix("pad_")
                values = self.server.pad_fixture["binding_values"]
                names = self.server.mock_pads.get(page, {}).get("bindings", {})

                def resolve_value(value):
                    source = names.get(value[5:-1], value) if value.startswith("[pad:") and value.endswith("]") else value
                    if re.fullmatch(r"\[color:[a-z0-9_-]{1,24}\]", source):
                        return self.server.mock_named_colors.get(source[7:-1], "#FF00FF")
                    if source.startswith("[ext:") and source.endswith("]"):
                        params, _, fallback = source[5:-1].partition("|")
                        parts = params.split(";")
                        configured = next((item for item in self.server.mock_config.get("external_data", [])
                                           if item["name"] == parts[0]), None)
                        if configured:
                            path = parts[1] if len(parts) > 1 else ""
                            if path == ".@state":
                                return configured["state"]
                            if parts[0] == "weather" and path == "current.temperature":
                                return "21.3"
                        return fallback or "---"
                    return values.get(source, "---" if "[" in source else source)

                self._serve_json({"resolved": [{"binding": value, "value": resolve_value(value)} for value in bindings],
                                  "button": {field: resolve_value(value) for field, value in button.items()}})
                return
            self._serve_json({"success": True})
            return

        if path == "/api/icons/install":
            key = query.get("id", [""])[0]
            source_id = query.get("source_id", [""])[0]
            kind = query.get("kind", [""])[0]
            render_key = query.get("render_key", [""])[0]
            source = self.server.mock_icon_sources.get(source_id)
            width = int.from_bytes(body[16:20], "big")
            height = int.from_bytes(body[20:24], "big")
            if (not self._valid_icon_key(key) or not self._valid_icon_source_id(source_id) or
                    not re.fullmatch(r"[0-9a-f]{8}", render_key) or render_key == "00000000" or
                    kind not in ("0", "1") or not body.startswith(b"\x89PNG\r\n\x1a\n") or
                    not 24 <= len(body) <= 512 * 1024 or body[8:16] != b"\x00\x00\x00\rIHDR" or
                    not 1 <= width <= 720 or not 1 <= height <= 720 or source is None or
                    source["kind"] != ("mono" if kind == "1" else "color")):
                self._serve_json({"error": "Invalid icon key, source, kind, render key, or PNG"}, 400)
                return
            self.server.mock_icons[key] = body
            self.server.mock_icon_metadata[key] = {"source_id": source_id, "kind": int(kind),
                                                  "width": width, "height": height, "render_key": render_key}
            self._serve_json({"success": True})
            return

        if path == "/api/component/power-savings/activity":
            if self._profile() != "reterminal-sticky-interactive":
                self._serve_json({"error": "Power savings is unavailable"}, 404)
                return
            self._serve_bytes(b"", "application/json", 204)
            return

        if path == "/api/config":
            try:
                update = json.loads(body.decode("utf-8"))
                if not isinstance(update, dict):
                    self._serve_json({"success": False, "message": "Configuration must be an object"}, 400)
                    return
                if "keyboard_layout" in update and update["keyboard_layout"] not in (
                    "us", "us-intl", "gb", "fr", "be", "de", "es", "it", "pt", "br",
                    "se", "fi", "no", "dk", "ch-de", "ch-fr", "pl", "cz", "tr", "hu",
                ):
                    self._serve_json({"success": False, "message": "Invalid keyboard layout"}, 400)
                    return
                try:
                    parse_microphone_settings(update)
                except ValueError:
                    self._serve_json({"success": False, "message": "Invalid microphone settings"}, 400)
                    return
                voice_keys = tuple("voice_notes_" + service + "_" + field for service in ("transcription", "llm")
                                   for field in ("endpoint", "api_key", "deployment"))
                auto_key = "voice_notes_auto_process"
                if auto_key in update:
                    if not self._voice_notes_capable():
                        update.pop(auto_key)
                    elif type(update[auto_key]) is not bool:
                        self._serve_json({"success": False, "message": "Invalid Voice Notes settings"}, 400)
                        return
                if any(key in update for key in voice_keys):
                    if not self._voice_notes_capable():
                        for key in voice_keys:
                            update.pop(key, None)
                    else:
                        for key, limit in zip(voice_keys, (512, 256, 128) * 2):
                            if key in update and (not isinstance(update[key], str) or
                                    len(update[key].encode("utf-8")) >= limit or
                                    "\0" in update[key] or
                                    (not key.endswith("_endpoint") and any(c in update[key] for c in "\r\n"))):
                                self._serve_json({"success": False, "message": "Invalid Voice Notes settings"}, 400)
                                return
                        for service in ("transcription", "llm"):
                            endpoint_key = f"voice_notes_{service}_endpoint"
                            key_key = f"voice_notes_{service}_api_key"
                            endpoint = update.get(endpoint_key, "")
                            if endpoint:
                                parts = urlparse(endpoint)
                                if (parts.scheme != "https" or not parts.netloc or parts.path not in ("", "/") or
                                        parts.username or parts.password or parts.query or parts.fragment or
                                        any(c.isspace() for c in endpoint)):
                                    self._serve_json({"success": False, "message": "Invalid Voice Notes settings"}, 400)
                                    return
                                update[endpoint_key] = endpoint.rstrip("/") + "/"
                            if not update.get(key_key):
                                update.pop(key_key, None)
                if "auto_shutdown_timeout_seconds" in update:
                    seconds = update["auto_shutdown_timeout_seconds"]
                    if isinstance(seconds, str) and re.fullmatch(r"[0-9]+", seconds):
                        seconds = int(seconds)
                    if (self._profile() != "reterminal-sticky-interactive" or
                            type(seconds) is not int or not 0 <= seconds <= 65535):
                        self._serve_json({"success": False, "message": "Invalid auto-shutdown timeout"}, 400)
                        return
                    update["auto_shutdown_timeout_seconds"] = seconds
                if "bluetooth_tx_power_dbm" in update:
                    power = update["bluetooth_tx_power_dbm"]
                    if isinstance(power, str) and re.fullmatch(r"-?[0-9]{1,10}", power):
                        power = int(power)
                    if (not self._bthome_capable() or type(power) is not int or
                            not -12 <= power <= 9 or power % 3 != 0):
                        self._serve_json({"success": False, "message": "Invalid Bluetooth transmit power"}, 400)
                        return
                    update["bluetooth_tx_power_dbm"] = power
                if any(key in update for key in BTHOME_EVENT_DEFAULTS):
                    if not self._bthome_capable():
                        self._serve_json({"success": False, "message": "BTHome events are unavailable on this firmware"}, 400)
                        return
                    candidate = {}
                    for key, default in BTHOME_EVENT_DEFAULTS.items():
                        value = update.get(key, self.server.mock_config.get(key, default))
                        if isinstance(value, str) and re.fullmatch(r"-?[0-9]{1,10}", value):
                            value = int(value)
                        if type(value) is not int:
                            self._serve_json({"success": False, "message": "BTHome event settings must be decimal integers"}, 400)
                            return
                        candidate[key] = value
                    burst = candidate["bthome_event_burst_ms"]
                    interval = candidate["bthome_event_adv_interval_ms"]
                    if not (100 <= burst <= 1000
                            and 20 <= interval <= 300 and burst >= 3 * interval):
                        self._serve_json({"success": False, "message": "Invalid BTHome event timing tuple"}, 400)
                        return
                    update.update(candidate)
                if self.server.scenario == "save-error":
                    self._serve_json({"success": False, "message": "Mock configuration save failed"}, 500)
                    return
                if "external_data" in update:
                    sources = update.pop("external_data")
                    if not isinstance(sources, list) or len(sources) > 4:
                        self._serve_json({"success": False, "message": "Invalid external data sources"}, 400)
                        return
                    saved, names = [], set()
                    for source in sources:
                        if not isinstance(source, dict):
                            self._serve_json({"success": False, "message": "Invalid external data sources"}, 400)
                            return
                        name = source.get("name")
                        if not isinstance(name, str):
                            self._serve_json({"success": False, "message": "Invalid external data sources"}, 400)
                            return
                        url = source.get("url")
                        interval = source.get("refresh_seconds", 1800)
                        if (not re.fullmatch(r"[A-Za-z0-9_-]{1,32}", name)
                                or name in names or not isinstance(url, str) or len(url) > 511
                                or not url.startswith(("http://", "https://"))
                                or type(interval) is not int or not 1 <= interval <= 86400):
                            self._serve_json({"success": False, "message": "Invalid external data sources"}, 400)
                            return
                        names.add(name)
                        saved.append({"name": name, "url": url, "refresh_seconds": interval,
                                      "state": "healthy" if name == "weather" else "waiting"})
                    update["external_data"] = saved
                api_keys = ("ha_api_key", "ha_api_key_clear")
                satellite_keys = ("ha_assist_transport", "ha_satellite_allow_start_conversation")
                voice_update = any(key in update for key in satellite_keys)
                if voice_update or any(key in update for key in api_keys):
                    profile = self._selected_profile()
                    if profile not in HA_API_PROFILES or (voice_update and profile != "esp32-p4-lcd4b-sd"):
                        self._serve_json({"success": False, "message": "Unsupported Home Assistant settings"}, 400)
                        return
                    mode = update.pop("ha_assist_transport", self.server.mock_config.get("ha_assist_transport", "direct"))
                    key = update.pop("ha_api_key", "")
                    clear = update.pop("ha_api_key_clear", False)
                    key_set = self.server.mock_config.get("ha_api_key_set", False)
                    allow_start = update.pop("ha_satellite_allow_start_conversation",
                                             self.server.mock_config.get("ha_satellite_allow_start_conversation", True))
                    if not isinstance(allow_start, bool):
                        self._serve_json({"success": False, "message": "ha_satellite_allow_start_conversation must be a boolean"}, 400)
                        return
                    if not isinstance(clear, bool) or not isinstance(key, str) or (clear and key):
                        self._serve_json({"success": False, "message": "Invalid encryption key settings"}, 400)
                        return
                    if clear:
                        key_set = False
                    if key:
                        if not re.fullmatch(r"[A-Za-z0-9+/]{42}[AEIMQUYcgkosw048]=", key):
                            self._serve_json({"success": False, "message": "ha_api_key must be a base64 encoded 32-byte key"}, 400)
                            return
                        key_set = True
                    if mode not in ("direct", "satellite"):
                        self._serve_json({"success": False, "message": "ha_assist_transport must be direct or satellite"}, 400)
                        return
                    if profile == "esp32-p4-lcd4b-sd" and mode == "satellite" and not key_set and (voice_update or clear):
                        self._serve_json({"success": False, "message": "Satellite mode needs an encryption key"}, 400)
                        return
                    self.server.mock_config["ha_api_key_set"] = key_set
                    if voice_update:
                        self.server.mock_config["ha_assist_transport"] = mode
                        self.server.mock_config["ha_satellite_allow_start_conversation"] = allow_start
                if update.pop("ha_token", ""):
                    self.server.mock_config["ha_token_set"] = True
                if update.pop("save_current_volume", False):
                    update["audio_volume"] = self.server.mock_config.get("current_audio_volume", 70)
                if update.pop("save_current_brightness", False):
                    update["backlight_brightness"] = self.server.mock_config["current_backlight_brightness"]
                if "audio_volume" in update and "current_audio_volume" not in update:
                    self.server.mock_config["current_audio_volume"] = update["audio_volume"]
                if "backlight_brightness" in update and "current_backlight_brightness" not in update:
                    self.server.mock_config["current_backlight_brightness"] = update["backlight_brightness"]
                self.server.mock_config.update(update)
                for field in ("microphone_gain_db", "microphone_reduce_rumble"):
                    if field in update:
                        self.server.mock_config["current_" + field] = update[field]
            except (UnicodeDecodeError, json.JSONDecodeError):
                self.send_error(400, "Invalid JSON")
                return
            self._serve_json({"success": True, "message": "Saved to local mock"})
        elif path == "/api/sleep":
            values = parse_qs(urlparse(self.path).query, keep_blank_values=True).get("seconds", [])
            value = (values[0] if values else "").lstrip("0") or "0"
            if not re.fullmatch(r"[0-9]{1,5}", value) or not 1 <= int(value) <= 65535:
                self._serve_json({"success": False, "message": "Sleep duration must be an integer from 1 to 65535 seconds"}, status=400)
                return
            self._serve_json({"success": True, "message": "Entering deep sleep"})
        elif path == "/api/reboot":
            self.server.mock_typography = {"default_font": self.server.mock_defaults.get("default_font", "@builtin"),
                                          "base_text_size": self.server.mock_defaults.get("base_text_size", 0)}
            self.server.mock_config["keyboard_active_transport"] = self.server.mock_config["keyboard_transport"]
            self.server.mock_config["keyboard_active_layout"] = self.server.mock_config["keyboard_layout"]
            self.server.mock_config["keyboard_status"] = "disabled" if self.server.mock_config["keyboard_transport"] == "none" else "ready"
            self.server.mock_config["current_backlight_brightness"] = self.server.mock_config["backlight_brightness"]
            self.server.mock_config["current_audio_volume"] = self.server.mock_config.get("audio_volume", 70)
            self.server.mock_config["bluetooth_active_tx_power_dbm"] = self.server.mock_config["bluetooth_tx_power_dbm"]
            self._serve_json({"success": True, "message": "Mock reboot complete"})
        elif path in (
            "/api/component/epaper-status/refresh",
            "/api/component/epaper-image/show-url",
            "/api/component/epaper-image/clear-sd-cache",
        ):
            self._serve_json({"success": True, "result": "updated", "elapsed_ms": 640})
        else:
            self.send_error(404, "Not found")

    def do_PUT(self):
        path = urlparse(self.path).path
        if path == "/api/component/microphone/settings":
            if self._profile() not in ("esp32-p4-lcd4b", "reterminal-sticky-interactive"):
                self._serve_json({"success": False, "message": "Microphone unavailable"}, 404)
                return
            try:
                data = parse_microphone_settings(json.loads(
                    self.rfile.read(int(self.headers.get("Content-Length", "0")))))
                if not any(field in data for field in ("microphone_gain_db", "microphone_reduce_rumble")):
                    raise ValueError()
            except ValueError:
                self._serve_json({"success": False, "message": "Invalid microphone settings"}, 400)
                return
            for field in ("microphone_gain_db", "microphone_reduce_rumble"):
                if field in data:
                    self.server.mock_config["current_" + field] = data[field]
            self._serve_json({"success": True})
            return
        if path not in ("/api/component/display/brightness", "/api/component/display/screen", "/api/component/volume/level"):
            self.send_error(404, "Not found")
            return
        try:
            data = json.loads(self.rfile.read(int(self.headers.get("Content-Length", "0"))))
            if path == "/api/component/display/screen":
                target = data["screen"]
                if target not in {screen["id"] for screen in self._device_info()["available_screens"]}:
                    raise ValueError()
                self.server.mock_screen = target
                self._serve_json({"success": True})
                return
            field = "volume" if path == "/api/component/volume/level" else "brightness"
            value = data[field]
            if type(value) is not int or not 0 <= value <= 100:
                raise ValueError()
        except (ValueError, KeyError, TypeError):
            self._serve_json({"error": "Invalid display setting"}, 400)
            return
        key = "current_audio_volume" if field == "volume" else "current_backlight_brightness"
        self.server.mock_config[key] = value
        self._serve_json({"success": True})

    def do_DELETE(self):
        parsed = urlparse(self.path)
        if parsed.path.startswith("/api/files/"):
            self._file_manager_mutate(parsed.path, parse_qs(parsed.query), "DELETE")
            return
        if parsed.path == "/api/component/voice-notes/delete":
            if not self._voice_notes_capable():
                self._serve_json({"error": "Voice notes unavailable"}, 404)
                return
            clip_id = parse_qs(parsed.query).get("id", [""])[0]
            if not re.fullmatch(r"[0-9a-f]{16}", clip_id):
                self._serve_json({"message": "Invalid note ID"}, 400)
            elif clip_id not in self.server.mock_voice_notes:
                self._serve_json({"message": "Note not found"}, 404)
            else:
                del self.server.mock_voice_notes[clip_id]
                del self.server.mock_voice_note_times[clip_id]
                self.server.mock_voice_transcripts.pop(clip_id, None)
                self.server.mock_voice_enrichments.pop(clip_id, None)
                self._serve_json({"success": True})
            return
        if parsed.path == "/api/mqtt/inspect":
            if not self._mqtt_capable():
                self._serve_json({"error": "MQTT inspection unavailable"}, 404)
                return
            handle_text = parse_qs(parsed.query).get("handle", [""])[0]
            if not handle_text.isdecimal() or int(handle_text) <= 0:
                self._serve_json({"error": "invalid_handle"}, 400)
                return
            handle = int(handle_text)
            inspection = self.server.mock_mqtt_inspections.get(handle)
            if inspection is None:
                self._serve_json({"error": "unknown_handle"}, 404)
                return
            inspection.update(status="released", received=False)
            inspection.pop("sample", None)
            self._serve_json({"handle": handle, "status": "released"}, 202)
            return
        if parsed.path == "/api/boot-logo":
            if self._profile() not in ("esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive"):
                self._serve_json({"message": "Boot logo unavailable"}, 404)
            elif self.server.mock_config.get("boot_logo_slot", 255) != 255:
                self._serve_json({"message": "Select the device logo before deleting uploaded logos"}, 409)
            elif self.server.scenario == "save-error":
                self._serve_json({"message": "Mock boot-logo deletion failure"}, 507)
            else:
                self.server.mock_boot_logo_slots.clear()
                self._serve_json({"success": True})
            return
        if parsed.path == "/api/icons/file":
            name = parse_qs(parsed.query).get("name", [""])[0]
            if not name or ".." in name or "/" in name or "\\" in name:
                self._serve_json({"error": "Invalid filename"}, 400)
                return
            if not name.endswith(".png"):
                self._serve_json({"error": "File not found"}, 404)
                return
            key = name[:-4]
            if key not in self.server.mock_icons:
                self._serve_json({"error": "File not found"}, 404)
                return
            del self.server.mock_icons[key]
            self.server.mock_icon_metadata.pop(key, None)
            self._serve_json({"success": True})
            return
        if parsed.path not in ("/api/pad", "/api/icons/page"):
            self.send_error(404, "Not found")
            return
        page = self._page(parse_qs(parsed.query))
        if page is None:
            return
        if parsed.path == "/api/pad":
            self.server.mock_pads.pop(page, None)
        else:
            self.server.mock_icons = {key: value for key, value in self.server.mock_icons.items()
                                      if not key.startswith("pad_" + page + "_")}
            self.server.mock_icon_metadata = {key: value for key, value in self.server.mock_icon_metadata.items()
                                              if not key.startswith("pad_" + page + "_")}
        self._serve_json({"success": True})

    @staticmethod
    def _valid_pad(data):
        cols, rows = data.get("cols"), data.get("rows")
        if type(cols) is not int or type(rows) is not int or not 1 <= cols <= 10 or not 1 <= rows <= 10:
            return False
        if not isinstance(data.get("buttons"), list):
            return False
        overlays = data.get("overlay_buttons", [])
        if not isinstance(overlays, list) or len(data["buttons"]) + len(overlays) > 64:
            return False
        occupied = set()
        for button in data["buttons"]:
            if not isinstance(button, dict):
                return False
            col, row = button.get("col"), button.get("row")
            width, height = button.get("col_span", 1), button.get("row_span", 1)
            if any(type(value) is not int for value in (col, row, width, height)):
                return False
            if min(col, row) < 0 or min(width, height) < 1 or col + width > cols or row + height > rows:
                return False
            positions = {(col + offset_col, row + offset_row)
                         for offset_col in range(width) for offset_row in range(height)}
            if occupied.intersection(positions):
                return False
            occupied.update(positions)
        return True

    def _serve_shell(self, query):
        profile = query.get("profile", [self.server.profile])[0]
        if profile not in PROFILES:
            self._serve_json({"error": "Unknown mock profile"}, 400)
            return
        self.profile_cookie = "portal_mock_profile=" + profile + "; Path=/; SameSite=Lax"
        profile = SD_PROFILE_BASES.get(profile, profile)
        shell = (APP_WEB_DIR / "shell.html").read_text(encoding="utf-8")
        replacements = {
            "{{PROJECT_DISPLAY_NAME}}": "ESP32 Macropad (Local Mock)",
            "{{FIRMWARE_VERSION}}": "dev-mock",
            "{{PORTAL_ASSET_BUILD_ID}}": "dev-mock",
            "{{HEALTH_WIDGET}}": (APP_WEB_DIR / "_health_widget.html").read_text(encoding="utf-8"),
            "{{REBOOT_OVERLAY}}": (APP_WEB_DIR / "_reboot_overlay.html").read_text(encoding="utf-8"),
            "{{BINDING_HELP}}": (APP_WEB_DIR / "_binding_help.html").read_text(encoding="utf-8")
                if profile in ("esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive") else "",
            "{{POWER_SAVINGS_SCRIPT}}":
                '<script src="/portal_power_savings.js?v=dev-mock"></script>'
                if profile == "reterminal-sticky-interactive" else "",
            "{{LIVE_MICROPHONE_SCRIPT}}":
                '<script src="/portal-live-microphone.js?v=dev-mock"></script>'
                if profile in ("esp32-p4-lcd4b", "reterminal-sticky-interactive") else "",
        }
        for marker, value in replacements.items():
            shell = shell.replace(marker, value)
        fragment = query.get("fragment", ["pad-editor" if profile == "esp32-p4-lcd4b" else "welcome"])[0]
        shell = shell.replace(
            '<script src="/portal.js?v=dev-mock"></script>',
            '<script>window.location.hash = ' + json.dumps("#" + fragment).replace("<", "\\u003c") + ';</script>\n'
            '<script src="/portal.js?v=dev-mock"></script>',
        )
        self._serve_bytes(shell.encode("utf-8"), "text/html; charset=utf-8")

    def _serve_production_bundle(self):
        self._serve_bundle("portal.js.bundle", "application/javascript; charset=utf-8")

    def _portal_flags(self):
        flags = {"HAS_DISPLAY", "HAS_STORAGE_BROWSER", "HAS_SOUND_PLAYER", "HAS_NATIVE_EXTENSIONS", "HAS_MQTT"} if self._profile() in ("esp32-p4-lcd4b", "jc3248w535") else {"IS_EPAPER_FRAME", "HAS_MQTT"}
        if self._profile() == "esp32-p4-lcd4b":
            flags.add("HAS_HA_LIVE")
        if self._ha_assist_capable():
            flags.add("HAS_HA_ASSIST")
        if self._selected_profile() in HA_API_PROFILES:
            flags.add("HAS_HA_NATIVE_API")
        if self._selected_profile() == "esp32-p4-lcd4b-sd":
            flags.add("HAS_HA_ASSIST_SATELLITE")
        if self._profile() == "crowpanel-4.2-interactive":
            flags = {"HAS_DISPLAY", "HAS_MQTT"}
        if self._profile() == "reterminal-sticky-interactive":
            flags = {"HAS_DISPLAY", "HAS_MQTT", "HAS_AUTO_SHUTDOWN"}
        flags.update(("HAS_FILESYSTEM", "HAS_STORAGE_BROWSER"))
        info = self._device_info()
        if info.get("has_camera"):
            flags.add("HAS_CAMERA")
        if self._fonts_available():
            flags.add("HAS_TTF_FONTS")
        if "HAS_DISPLAY" in flags:
            flags.update(("HAS_FACE_WIDGET", "HAS_PROGRESS_WIDGET"))
            if info.get("psram_size", 0) > 0:
                flags.add("HAS_PSRAM")
                flags.add("HAS_STATE_ICON_WIDGET")
            flags.update(gate for gate in ("HAS_TOUCH", "HAS_USB_HID", "HAS_BLE_HID", "HAS_IMAGE_LIBRARY")
                         if info.get(gate.lower()) is True)
        if self._profile() == "jc3248w535":
            flags.discard("HAS_SOUND_PLAYER")
        return flags

    def _template_catalog_available(self):
        return self._profile() in ("esp32-p4-lcd4b", "jc3248w535",
                                   "crowpanel-4.2-interactive", "reterminal-sticky-interactive")

    def _serve_bundle(self, manifest, content_type):
        files = []
        enabled = True
        flags = self._portal_flags()

        def condition(expression):
            expression = re.sub(r"\b[A-Z_][A-Z0-9_]*\b",
                                lambda match: str(match[0] in flags), expression)
            expression = expression.replace("&&", " and ").replace("||", " or ").replace("!", " not ")

            def evaluate(node):
                if isinstance(node, ast.Constant):
                    return bool(node.value)
                if isinstance(node, ast.BoolOp) and isinstance(node.op, (ast.And, ast.Or)):
                    values = [evaluate(value) for value in node.values]
                    return all(values) if isinstance(node.op, ast.And) else any(values)
                if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.Not):
                    return not evaluate(node.operand)
                raise ValueError("Invalid mock portal gate")

            return evaluate(ast.parse(expression.strip(), mode="eval").body)

        for line in expand_bundle(APP_WEB_DIR / manifest).splitlines():
            line = line.strip()
            if line.startswith("# [chunk:"):
                chunk = line.removeprefix("# [chunk:").removesuffix("]").split(maxsplit=1)
                enabled = condition(chunk[1]) if len(chunk) > 1 else True
            elif enabled and line and not line.startswith("#"):
                source = APP_WEB_DIR / line
                files.append(source if source.is_file() else EPAPER_WEB_DIR / line)
        bundle = "\n\n".join(path.read_text(encoding="utf-8") for path in files)
        self._serve_bytes(bundle.encode("utf-8"), content_type)

    def _serve_production_styles(self):
        self._serve_bundle("portal-all.css.bundle", "text/css; charset=utf-8")

    def _serve_logs(self, query):
        source = query.get("source", ["recent"])[0]
        try:
            limit = min(LOG_RESPONSE_RECORDS, max(1, int(query.get("limit", [str(LOG_RESPONSE_RECORDS)])[0])))
            after = int(query["after"][0]) if "after" in query else None
            if after is not None and not 0 <= after <= 0xffffffff:
                raise ValueError()
        except ValueError:
            self._serve_json({"error": "Invalid log cursor or limit"}, 400)
            return
        if source not in ("recent", "boot"):
            self._serve_json({"error": "Invalid log source"}, 400)
            return
        boot = source == "boot"
        newest = 8 if boot else 280 + int(time.monotonic() - self.server.logs_started)
        capacity = 128 if boot else 256
        oldest = max(1, newest - capacity + 1)
        reset = "boot_id" in query and query["boot_id"][0] != "123"
        missed = max(0, oldest - after - 1) if after is not None and not reset else 0
        start = oldest if after is None or reset else max(oldest, after + 1)
        records = [{"sequence": sequence,
                    "line": f"[{sequence * 100}ms] I {'SYS' if boot else 'Probe'}: " +
                            ("Boot diagnostic" if boot else "Recent diagnostic <script> & text") + "\n"}
                   for sequence in range(start, min(newest + 1, start + limit))]
        cursor = records[-1]["sequence"] if records else (after if after is not None else newest)
        self._serve_json({"available": True, "boot_id": 123, "capacity": capacity,
                          "oldest": oldest, "newest": newest, "next": cursor,
                          "missed": missed, "dropped": 0, "reset": reset,
                          "has_more": cursor < newest, "boot_complete": True,
                          "boot_truncated": False, "records": records})

    def _navigation(self, profile):
        nav = json.loads((MOCK_DIR / "nav.json").read_text(encoding="utf-8"))
        info = self._device_info()
        if self._alarm_capable():
            actions_index = next(index for index, category in enumerate(nav["categories"]) if category["id"] == "actions")
            nav["categories"].insert(actions_index + 1, {"id": "alarm", "display_name": "Alarm", "icon": "\u23f0", "items": [
                {"id": "alarm-schedule", "display_name": "Schedule", "portal_script": "/portal_alarms.js"},
                {"id": "alarm-behavior", "display_name": "Behavior", "portal_script": "/portal_alarms.js"}]})
        for category in nav["categories"]:
            if category["id"] == "device":
                category["items"].append({"id": "storage", "display_name": "Storage"})
            if category["id"] == "display" and profile in ("esp32-p4-lcd4b", "esp32-p4-lcd4b-sd"):
                category["items"].append({"id": "image-library", "display_name": "Image Library"})
            if category["id"] == "audio" and self._microphone_capable():
                category["items"].append({"id": "microphone", "display_name": "Microphone",
                                          "portal_script": "/portal-microphone.js"})
            if category["id"] == "audio":
                if info.get("has_sound_player"):
                    category["items"].append({"id": "music", "display_name": "Music Library"})
                else:
                    category["items"] = [item for item in category["items"] if item["id"] != "sounds"]
            if category["id"] == "pads":
                index = next(index for index, item in enumerate(category["items"]) if item["id"] == "button-defaults")
                category["items"][index]["display_name"] = "Button defaults"
                category["items"].insert(index, {"id": "pad-defaults", "display_name": "Pad defaults"})
                category["items"].insert(index + 2, {"id": "named-colors", "display_name": "Named colors"})
                if profile in ("esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive"):
                    next(item for item in category["items"] if item["id"] == "pad-editor")["portal_script"] = "/portal-external-data.js"
                category["items"].append({"id": "dialog-appearance", "display_name": "Dialog appearance"})
                if self._template_catalog_available():
                    category["items"].append({"id": "templates", "display_name": "Widget Templates",
                                              "portal_script": "/portal_templates.js"})
            if category["id"] == "connectivity" and profile in ("esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive"):
                category["items"].append({"id": "external-data", "display_name": "External Data",
                                          "portal_script": "/portal-external-data.js"})
            if category["id"] == "connectivity" and profile == "reterminal-sticky-interactive":
                category["items"].append({"id": "bluetooth", "display_name": "Bluetooth",
                                          "portal_script": "/portal-bluetooth.js"})
            if category["id"] == "display" and profile == "crowpanel-4.2-interactive":
                category["items"].append({"id": "epaper-refresh", "display_name": "E-paper Presentation",
                                          "portal_script": "/portal-epaper-refresh.js"})
            if category["id"] == "display":
                fonts = {"id": "fonts", "display_name": "Fonts and typography"}
                if self._fonts_available():
                    fonts["portal_script"] = "/portal_fonts.js"
                category["items"].append(fonts)
            if category["id"] == "pads" and profile in ("esp32-p4-lcd4b", "jc3248w535"):
                category["items"].extend([
                    {"id": "recipes", "display_name": "Recipes"},
                    {"id": "recipe-catalog", "display_name": "Recipe Catalog"},
                ])
            if category["id"] == "device":
                if profile == "reterminal-sticky-interactive":
                    category["items"].append({"id": "power-savings", "display_name": "Power Savings"})
                category["items"].append({"id": "timezone", "display_name": "Timezone"})
                category["items"].append({"id": "logs", "display_name": "Logs", "portal_script": "/portal-logs.js"})
            for item in category["items"]:
                if item["id"] == "ble":
                    item["id"] = "hid"
                    item["display_name"] = "Keyboard, Mouse & Gamepad"
        if info.get("has_camera"):
            nav["categories"].append({
                "id": "camera", "display_name": "Camera", "icon": "camera",
                "items": [{"id": "camera-snapshots", "display_name": "Snapshots",
                           "portal_script": "/portal-camera.js", "portal_style": "/portal-camera.css"}],
            })
        if self._voice_notes_capable():
            audio_index = next(index for index, category in enumerate(nav["categories"]) if category["id"] == "audio")
            nav["categories"].insert(audio_index, {"id": "voice-notes", "display_name": "Voice Notes", "icon": "voice",
                "items": [{"id": "voice-notes", "display_name": "Notes", "portal_script": "/portal-voice-notes.js"},
                          {"id": "voice-notes-settings", "display_name": "Settings", "portal_script": "/portal-voice-notes.js"}]})
        if profile in ("esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive", "reterminal-sticky-interactive"):
            nav["primary"] = {"fragment": "pad-editor", "label": "Pad Editor", "icon": ""}
            nav["categories"] = [category for category in nav["categories"] if category["id"] != "sensors"]
            return nav
        nav["primary"] = {"fragment": "epaper-image", "label": "E-paper Frame", "icon": "🖼️"}
        nav["categories"].insert(1, {
            "id": "e-paper",
            "display_name": "E-paper Frame",
            "icon": "🖼️",
            "items": [
                {"id": "epaper-status", "display_name": "Frame Status", "portal_script": "/epaper_init.js"},
                {"id": "epaper-image", "display_name": "Images & Schedule", "portal_script": "/epaper_init.js"},
                {"id": "epaper-overlay", "display_name": "Status Overlay", "portal_script": "/epaper_init.js"},
                {"id": "epaper-vcom", "display_name": "Panel VCOM", "portal_script": "/epaper_init.js"},
            ],
        })
        if profile != "reterminal-e1003-frame":
            nav["primary"]["label"] = profile
        return nav

    def _device_info(self, include_catalog=False):
        info = {"version": "1.14.0-dev", "device_name": "ESP32 Macropad (Local Mock)",
            "chip_model": "ESP32-P4", "chip_revision": 100, "chip_cores": 2,
            "cpu_freq": 360, "flash_chip_size": 16 * 1024 * 1024,
            "psram_size": 32 * 1024 * 1024, "device_class": "E-paper Frame",
            "ap_active": False, "has_mqtt": True, "has_alarm": False,
            "has_audio_amplifier_mute": self._profile() == "esp32-p4-lcd4b",
            "has_touch": True, "has_usb_hid": True, "has_ttf_fonts": self._fonts_available()}
        if self._profile() in ("esp32-p4-lcd4b", "jc3248w535", "crowpanel-4.2-interactive", "reterminal-sticky-interactive"):
            info.update(device_class="Macropad", board=self._selected_profile(), has_display=True,
                        has_backlight=True, has_audio=True, has_sound_player=True, has_alarm=True,
                        has_native_extensions=True, has_camera=False, has_image_fetch=True,
                        has_image_library=True, has_ble=False, has_ble_hid=False,
                        max_pads=16, configured_pads=sorted(int(page) for page in self.server.mock_pads),
                        max_pad_buttons=64, max_grid_cols=10, max_grid_rows=10,
                        icon_max_png_size=512 * 1024, icon_max_source_json_size=704 * 1024,
                        display_coord_width=720, display_coord_height=720, display_blank_on_save=True,
                        available_screens=[{"id": "pad_" + str(page), "name": self.server.mock_pads.get(str(page), {}).get("name", "Pad " + str(page + 1))}
                                           for page in range(16)] + [{"id": "info", "name": "Device Info"}])
            if self._profile() == "jc3248w535":
                info.update(chip_model="ESP32-S3", has_audio=False, has_sound_player=False,
                            has_alarm=False, has_image_fetch=False, has_image_library=False,
                            display_coord_width=480, display_coord_height=320)
            if self._selected_profile() in JC4880P433_PROFILES:
                info.update(has_camera=True, has_ble=True, has_ble_hid=True,
                            display_coord_width=480, display_coord_height=800)
            if self._profile() == "crowpanel-4.2-interactive":
                info.update(chip_model="ESP32-S3", has_touch=False, has_audio=False, has_sound_player=False,
                            has_backlight=False, has_usb_hid=False, has_native_extensions=False,
                            has_image_fetch=False, has_image_library=False,
                            display_coord_width=400, display_coord_height=300)
            if self._profile() == "reterminal-sticky-interactive":
                info.update(chip_model="ESP32-S3", has_ble=True, has_ble_hid=False, has_usb_hid=False,
                            has_audio=True, has_sound_player=False, has_backlight=False,
                            has_native_extensions=False, has_image_fetch=False, has_image_library=False,
                            display_coord_width=384, display_coord_height=472)
            if include_catalog:
                enabled = {
                    "ha_assist": self._ha_assist_capable(),
                    "alarm": info["has_alarm"], "alarm_tone": info["has_alarm"] and info["has_audio"],
                    "alarm_mp3": info["has_alarm"] and info["has_sound_player"],
                    "volume": info["has_audio"], "save_volume": info["has_audio"],
                    "sound_alert": info["has_audio"], "music": info["has_sound_player"],
                    "key": info["has_usb_hid"] or info["has_ble_hid"],
                    "mouse_button": info["has_usb_hid"] or info["has_ble_hid"],
                    "gamepad": info["has_usb_hid"] or info["has_ble_hid"],
                    "ble_pair": info["has_ble_hid"], "bthome": info["has_ble"] or info["has_ble_hid"],
                    "image_next": info["has_image_library"], "image_previous": info["has_image_library"],
                    "camera_capture": info["has_camera"],
                    "display_refresh": self._profile() in ("crowpanel-4.2-interactive",
                                                             "reterminal-sticky-interactive"),
                }
                info["catalog"] = [
                    copy.deepcopy(action) for action in self.server.pad_fixture["catalog"]
                    if enabled.get(action["type"], self._voice_notes_capable()
                                   if action["type"].startswith("vnote_") else True)
                ]
                for action in info["catalog"]:
                    if action["type"] == "vnote_record" and not (info["has_usb_hid"] or info["has_ble_hid"]):
                        for operation in action["operations"]:
                            for argument in operation["arguments"]:
                                if argument["name"] == "type_after_transcription":
                                    argument["control"] = "hidden"
                    if action["type"] == "sound_alert" and not info["has_sound_player"]:
                        action["operations"] = [op for op in action["operations"]
                                                if op["id"] != "audio.alert.mp3"]
                info["widget_catalog"] = [
                    widget for widget in self.server.pad_fixture["widget_catalog"]
                    if widget.get("type") != "slider" or info["has_touch"]
                    if widget.get("type") != "ha_assist" or self._ha_assist_capable()
                ]
                if self._template_catalog_available():
                    info["widget_catalog"].append({"type": "template", "name": "Template", "icon": "widgets"})
                info["list_sources"] = [
                    source for source in self.server.pad_fixture["list_sources"]
                    if source["token"] != "[voice_note:recent_notes]"
                    or self._voice_notes_capable()
                ]
        return info

    def _health(self):
        transport = self.server.mock_config["keyboard_active_transport"]
        return {"cpu_usage": 3, "free_heap": 251392, "free_psram": 29753344,
                "cpu_cores": 2, "uptime_seconds": 93752, "reset_reason": "Power-on",
            "cpu_temperature": 38.2, "flash_used": 41, "flash_total": 100,
                "filesystem_used": 18, "filesystem_total": 100, "ip_address": "127.0.0.1",
                "wifi_rssi": -42, "mqtt_connected": False, "mqtt_enabled": False,
                "keyboard_transport": transport, "keyboard_status": "disabled" if transport == "none" else "ready",
                "keyboard_layout": self.server.mock_config["keyboard_active_layout"],
                "keyboard_output_status": "idle", "keyboard_completed_bytes": 0, "keyboard_total_bytes": 0,
                "ble_status": "connected" if transport == "ble" else "disabled",
                "ble_name": self.server.mock_config["device_name"] + " BLE",
                "ble_bonded": transport == "ble", "ble_encrypted": transport == "ble"}

    @staticmethod
    def _health_history():
        return {"available": True, "period_ms": 5000,
            "cpu_usage": [2, 3, 4, 3, 3, 5, 3],
                "heap_internal_free": [251392, 251200, 251100, 251392],
                "psram_free": [29753344, 29750000, 29753344, 29752000]}

    @staticmethod
    def _epaper_status():
        return {"last_refresh_seconds_ago": 184, "refresh_count": 42,
                "last_result": "updated", "sidecar_http_status": 200,
                "battery_mv": 3920, "battery_pct": 76, "last_crc32": 305419896,
                "timing": {"wifi_rssi": -42, "total_active_ms": 8420,
                           "boot_to_wifi_ms": 2100, "crc_to_draw_ms": 3900,
                           "draw_to_mqtt_ms": 710}}

    def _serve_file(self, filepath: Path):
        try:
            data = filepath.read_bytes()
        except FileNotFoundError:
            self.send_error(404, f"File not found: {filepath.name}")
            return

        ext = filepath.suffix
        content_type = CONTENT_TYPES.get(ext, "application/octet-stream")

        self._serve_bytes(data, content_type)

    def _serve_json(self, payload, status=200):
        headers = {"Cache-Control": "no-store"} if self.path.startswith("/api/files/") else None
        self._serve_bytes(json.dumps(payload).encode("utf-8"), "application/json; charset=utf-8", status, headers)

    def _mqtt_enabled(self):
        return self._mqtt_capable() and self._mqtt_configured()

    def _mqtt_capable(self):
        available_profiles = {
            "esp32-p4-lcd4b", "jc3248w535", "reterminal-e1003-frame",
            "crowpanel-4.2-interactive"
        }
        config = getattr(self.server, "mock_config", {})
        caps = config.get("caps", {})
        return self._profile() in available_profiles and caps.get("mqtt") is True

    def _mqtt_configured(self):
        config = getattr(self.server, "mock_config", {})
        return isinstance(config.get("mqtt_host"), str) and bool(config["mqtt_host"].strip())

    def _serve_bytes(self, data, content_type, status=200, headers=None):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(data)))
        if not headers or "Cache-Control" not in headers:
            self.send_header("Cache-Control", "no-cache")
        for name, value in (headers or {}).items():
            self.send_header(name, value)
        if hasattr(self, "profile_cookie"):
            self.send_header("Set-Cookie", self.profile_cookie)
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, format, *args):
        # Colorize status codes for readability
        sys.stderr.write(f"[portal-dev] {args[0]} {args[1]}\n")


def main():
    parser = argparse.ArgumentParser(description="Portal UI prototype dev server")
    parser.add_argument("--port", type=int, default=8080, help="Port (default: 8080)")
    parser.add_argument("--profile", choices=PROFILES, default="esp32-p4-lcd4b")
    parser.add_argument("--scenario", choices=SCENARIOS, default="normal")
    args = parser.parse_args()

    # Verify prototype directory exists
    if not PROTO_DIR.is_dir():
        print(f"ERROR: Prototype directory not found: {PROTO_DIR}", file=sys.stderr)
        sys.exit(1)

    server = ThreadingHTTPServer(("127.0.0.1", args.port), PortalHandler)
    server.profile = args.profile
    server.logs_started = time.monotonic()
    reset_pad_fixtures(server, args.scenario)
    server.mock_config = {
        "dialog_appearance": {
            "notification": {**DIALOG_APPEARANCE_DEFAULTS, "position": 2},
            "confirmation": {
                **DIALOG_APPEARANCE_DEFAULTS,
                "button_width": 0, "button_height": 0,
                "approve_background": "#2563EB", "approve_color": "#FFFFFF",
                "cancel_background": "#5F6368", "cancel_color": "#FFFFFF",
            },
        },
        **SCREENSAVER_DEFAULTS,
        "device_name": "Kitchen Pad",
        "mqtt_host": "broker.example.test",
        "ha_url": "http://ha.example.test",
        "ha_token_set": True,
        "wifi_failure_mode": "ap",
        "ap_password": "",
        "backlight_brightness": 80,
        "current_backlight_brightness": 80,
        "operating_mode": "always_on",
        "duty_cycle_wake_seconds": 120,
        "ble_burst_count": 3,
        "ble_adv_interval_ms": 100,
        "bluetooth_tx_power_dbm": 9,
        "bluetooth_active_tx_power_dbm": 9,
        **BTHOME_EVENT_DEFAULTS,
        "caps": {"ble": True, "mqtt": True, "ble_hid": True, "usb_hid": True},
        "keyboard_transport": "none",
        "keyboard_layout": "us",
        "keyboard_active_layout": "us",
        "keyboard_active_transport": "none",
        "keyboard_status": "disabled",
        "epaper_frame_rotation": 1,
        "epaper_frame_service_supported": True,
        "epaper_frame_offline_queue_supported": True,
        "epaper_frame_source_mode": "service",
        "epaper_frame_service_url": "https://frame.example.test",
        "epaper_frame_service_token_set": True,
        "epaper_frame_service_interval_seconds": 900,
        "epaper_frame_offline_refreshes_between_syncs": 3,
        "epaper_frame_sd_cache_supported": True,
        "epaper_frame_sd_cache_enabled": True,
        "epaper_frame_wake_log_enabled": False,
        "epaper_frame_crc32_enabled": True,
        "epaper_frame_frontlight_brightness": 24,
        "epaper_frame_frontlight_duration_s": 30,
        "epaper_frame_wake_budget_ms": 26900,
        "epaper_frame_wake_wifi_target_ms": 4000,
        "epaper_frame_wake_wifi_budget_ms": 5500,
        "epaper_frame_wake_fetch_target_ms": 2000,
        "epaper_frame_wake_fetch_budget_ms": 3500,
        "epaper_frame_wake_mqtt_target_ms": 750,
        "epaper_frame_wake_mqtt_budget_ms": 1500,
        "epaper_frame_wake_cutoff_retry_seconds": 0,
        "ep_sch_hrs": (1 << 24) - 1,
        "ep_sch_tz": 0,
        "ep_c0_url": "https://images.example.test/frame-a.jpg",
        "ep_c0_int": 900,
        "ep_c1_url": "https://images.example.test/frame-b.jpg",
        "ep_c1_int": 1800,
        "ep_c2_url": "",
        "ep_c3_url": "",
        "ep_c4_url": "",
    }
    print(f"Portal dev server running at http://localhost:{args.port}")
    print(f"Serving production assets from: {APP_WEB_DIR}")
    base_profile = SD_PROFILE_BASES.get(args.profile, args.profile)
    fragment = "screensaver" if base_profile == "jc3248w535" else "pad-editor" if base_profile == "esp32-p4-lcd4b" else "epaper-image"
    print(f"Example: http://localhost:{args.port}/?profile={args.profile}&fragment={fragment}")
    print("Press Ctrl+C to stop.\n")

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nStopped.")
        server.server_close()


if __name__ == "__main__":
    main()
