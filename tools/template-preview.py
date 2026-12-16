#!/usr/bin/env python3
"""Render a Template catalog with the production host-LVGL test fixture."""

import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time
import zlib


ROOT = Path(__file__).resolve().parent.parent
RENDERER = Path(os.environ.get(
    "TEMPLATE_PREVIEW_RENDERER", ROOT / "build/host-tests/tests/test_template_widget"
))


def dimensions(text):
    try:
        width, height = (int(value) for value in text.lower().split("x"))
    except ValueError as error:
        raise argparse.ArgumentTypeError("size must be WIDTHxHEIGHT") from error
    if not (1 <= width <= 1024 and 1 <= height <= 1024):
        raise argparse.ArgumentTypeError("width and height must be between 1 and 1024")
    return width, height


def png_chunk(kind, data):
    return (struct.pack(">I", len(data)) + kind + data +
            struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))


def ppm_to_png(path, width, height):
    data = path.read_bytes()
    header = f"P6\n{width} {height}\n255\n".encode("ascii")
    pixels = data[len(header):]
    if not data.startswith(header) or len(pixels) != width * height * 3:
        raise ValueError("renderer produced an invalid PPM image")
    rows = b"".join(b"\0" + pixels[y * width * 3:(y + 1) * width * 3]
                    for y in range(height))
    return (b"\x89PNG\r\n\x1a\n" +
            png_chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            png_chunk(b"IDAT", zlib.compress(rows)) + png_chunk(b"IEND", b""))


def check_fixtures(path):
    data = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(data, dict):
        raise ValueError("fixtures must be a JSON object")
    allowed = {"variables", "values", "time", "collections", "external"}
    unknown = set(data) - allowed
    if unknown:
        raise ValueError(f"unknown fixture sections: {', '.join(sorted(unknown))}")
    for key in allowed:
        if key in data and not isinstance(data[key], dict):
            raise ValueError(f"fixtures.{key} must be an object")
    for section in ("variables", "values", "time"):
        for key, value in data.get(section, {}).items():
            if not isinstance(value, str):
                raise ValueError(f"fixtures.{section}.{key} must be a string")
    sources = {"[health:metrics]", "[pad:pads]", "[preview:groups]"}
    for key, value in data.get("collections", {}).items():
        if key not in sources:
            raise ValueError(f"unsupported fixture collection: {key}")
        is_items = isinstance(value, list) and all(isinstance(item, dict) for item in value)
        is_error = (isinstance(value, dict) and set(value) == {"error"} and
                    isinstance(value["error"], str) and bool(value["error"]))
        if not (is_items or is_error):
            raise ValueError(f"fixtures.collections.{key} must be an array of objects or an error")
    for key, value in data.get("external", {}).items():
        if not isinstance(value, dict):
            raise ValueError(f"fixtures.external.{key} must be an object")
    return any(isinstance(value, dict) for value in data.get("collections", {}).values())


def render(args):
    width, height = args.size
    if not RENDERER.is_file():
        raise ValueError("host renderer missing; build the test_template_widget target first")
    simulated_error = check_fixtures(args.fixtures)
    if args.output.resolve() in (args.catalog.resolve(), args.fixtures.resolve()):
        raise ValueError("output must not overwrite the catalog or fixtures")
    with tempfile.TemporaryDirectory(prefix="template-preview-") as directory:
        env = os.environ.copy()
        env.update({
            "TEMPLATE_PREVIEW_CATALOG": str(args.catalog.resolve()),
            "TEMPLATE_PREVIEW_FIXTURES": str(args.fixtures.resolve()),
            "TEMPLATE_PREVIEW_ID": args.id,
            "TEMPLATE_PREVIEW_WIDTH": str(width),
            "TEMPLATE_PREVIEW_HEIGHT": str(height),
            "TEMPLATE_WIDGET_PREVIEW_DIR": directory,
        })
        result = subprocess.run(
            [str(RENDERER), "--gtest_also_run_disabled_tests",
             "--gtest_filter=TemplateWidget.DISABLED_RenderAuthorPreview"],
            env=env, text=True, capture_output=True, check=False,
        )
        if result.returncode:
            raise ValueError(f"render failed:\n{result.stdout}{result.stderr}".rstrip())
        png = ppm_to_png(Path(directory) / f"preview-{width}x{height}.ppm", width, height)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=args.output.parent, suffix=".png", delete=False) as output:
            temporary = Path(output.name)
            output.write(png)
        temporary.replace(args.output)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)
    if simulated_error:
        print("Preview contains a simulated source error; inspect it for other source errors too.",
              file=sys.stderr, flush=True)


def fingerprint(paths):
    values = []
    for path in paths:
        try:
            values.append(path.read_bytes())
        except OSError as error:
            values.append((error.errno, str(error)))
    return tuple(values)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("catalog", type=Path)
    parser.add_argument("--id", required=True, help="template catalog ID")
    parser.add_argument("--size", type=dimensions, required=True, help="content size, e.g. 320x240")
    parser.add_argument("--fixtures", type=Path, required=True, help="offline fixture JSON")
    parser.add_argument("--output", type=Path, required=True, help="output PNG")
    parser.add_argument("--watch", action="store_true", help="rerender when inputs change")
    args = parser.parse_args()
    last_inputs = None
    while True:
        inputs = fingerprint((args.catalog, args.fixtures))
        if inputs != last_inputs:
            last_inputs = inputs
            try:
                render(args)
                print(f"Rendered {args.output}", flush=True)
            except (OSError, ValueError, subprocess.SubprocessError) as error:
                print(f"Preview failed; any existing PNG is stale: {error}", file=sys.stderr, flush=True)
                if not args.watch:
                    return 1
        if not args.watch:
            return 0
        try:
            time.sleep(0.5)
        except KeyboardInterrupt:
            return 0


if __name__ == "__main__":
    sys.exit(main())
