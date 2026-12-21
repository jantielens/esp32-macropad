#!/usr/bin/env python3
"""Ensure every configured board fits its active portal registrations."""

from __future__ import annotations

import functools
import pathlib
import re
import subprocess
import sys


ROOT = pathlib.Path(__file__).resolve().parent.parent
APP = ROOT / "src/app"
AGGREGATORS = (APP / "portal_components.cpp", APP / "route_components.cpp")
REGISTRY_HEADER = APP / "component_registry.h"
REGISTRATION = re.compile(r"\bREGISTER_(?:NAV_)?COMPONENT(?:\s*\([^;]+\))?\s*\(")
NAV_REGISTRATION = re.compile(
    r'REGISTER_NAV_COMPONENT\(\w+,\s*"([^"]+)",\s*"([^"]+)",\s*"([^"]+)",'
    r'\s*\d+,\s*"([^"]+)"\)')
INCLUDE = re.compile(r'^\s*#include\s+"([^"]+\.cpp)"')
DIRECTIVE = re.compile(r"^\s*#(if|ifdef|ifndef|elif|else|endif)\b\s*(.*)$")
DEFINE = re.compile(r"^#define\s+(\w+)(?:\s+(.*))?$")


def portal_limit() -> int:
    match = re.search(r"^\s*#define\s+MAX_PORTAL_COMPONENTS\s+(\d+)",
                      REGISTRY_HEADER.read_text(), re.MULTILINE)
    if not match:
        raise RuntimeError("could not read MAX_PORTAL_COMPONENTS")
    return int(match.group(1))


def configured_boards() -> list[str]:
    config = (ROOT / "config.sh").read_text()
    block = re.search(r"declare -A FQBN_TARGETS=\((.*?)^\)", config,
                      re.MULTILINE | re.DOTALL)
    if not block:
        raise RuntimeError("could not read FQBN_TARGETS")
    return re.findall(r'\["([^"]+)"\]', block.group(1))


def board_macros(board: str) -> dict[str, str]:
    overrides = ROOT / "src/boards" / board
    source = '#include "board_config.h"\n'
    result = subprocess.run(
        ["g++", "-dM", "-E", "-x", "c++", "-DBOARD_HAS_OVERRIDE",
         "-DHAS_PSRAM=1", "-I", str(overrides), "-I", str(APP)]
        + (["-DCONFIG_IDF_TARGET_ESP32S3=1"] if board.startswith("reterminal-sticky-interactive") else [])
        + ["-"],
        input=source, text=True, capture_output=True,
    )
    if result.returncode:
        raise RuntimeError(result.stderr.strip())
    macros: dict[str, str] = {}
    for line in result.stdout.splitlines():
        match = DEFINE.match(line)
        if match:
            macros[match.group(1)] = match.group(2) or "1"
    return macros


@functools.lru_cache(maxsize=256)
def cpp_expression_is_true(value: str) -> bool:
    result = subprocess.run(
        ["g++", "-E", "-P", "-x", "c++", "-"],
        input=f"#if {value}\n1\n#else\n0\n#endif\n",
        text=True, capture_output=True,
    )
    if result.returncode:
        raise RuntimeError(result.stderr.strip())
    return result.stdout.strip() == "1"


def expression_is_true(expression: str, macros: dict[str, str]) -> bool:
    value = re.sub(r"defined\s*\(\s*([A-Za-z_]\w*)\s*\)",
                   lambda match: "1" if match.group(1) in macros else "0",
                   expression)
    for _ in range(16):
        updated = re.sub(
            r"\b[A-Za-z_]\w*\b",
            lambda match: match.group(0) if match.group(0) in {"true", "false"}
            else macros.get(match.group(0), "0"), value)
        if updated == value:
            break
        value = updated
    value = value.replace("true", "1").replace("false", "0")
    cpp_value = value
    value = value.replace("&&", " and ").replace("||", " or ")
    value = re.sub(r"!(?!=)", " not ", value)
    if not re.fullmatch(r"[\s0-9()andor!not]+", value):
        if not re.fullmatch(r"[\s0-9()<>=?:+*/%&|^~!\-]+", cpp_value):
            raise RuntimeError(f"unsupported preprocessor expression: {expression!r}")
        return cpp_expression_is_true(cpp_value)
    try:
        return bool(eval(value, {"__builtins__": {}}, {}))
    except (SyntaxError, TypeError) as error:
        raise RuntimeError(
            f"unsupported preprocessor expression {expression!r} expanded to {value!r}") from error


def active_lines(path: pathlib.Path, macros: dict[str, str]):
    stack: list[tuple[bool, bool]] = []  # parent active, a preceding branch matched
    active = True
    for line in path.read_text().splitlines():
        directive = DIRECTIVE.match(line)
        if not directive:
            if active:
                yield line
            continue
        kind, arg = directive.groups()
        if kind == "if":
            condition = expression_is_true(arg, macros)
            stack.append((active, condition))
            active = active and condition
        elif kind == "ifdef":
            condition = arg.strip() in macros
            stack.append((active, condition))
            active = active and condition
        elif kind == "ifndef":
            condition = arg.strip() not in macros
            stack.append((active, condition))
            active = active and condition
        elif kind == "elif":
            parent, matched = stack[-1]
            condition = not matched and expression_is_true(arg, macros)
            stack[-1] = (parent, matched or condition)
            active = parent and condition
        elif kind == "else":
            parent, matched = stack[-1]
            condition = not matched
            stack[-1] = (parent, True)
            active = parent and condition
        else:
            parent, _ = stack.pop()
            active = parent
    if stack:
        raise RuntimeError(f"unclosed conditional in {path}")


def registrations_in(path: pathlib.Path, macros: dict[str, str]) -> int:
    return sum(len(REGISTRATION.findall(line)) for line in active_lines(path, macros))


def board_component_count(board: str) -> int:
    macros = board_macros(board)
    count = 0
    ha_navigation = []
    for aggregator in AGGREGATORS:
        for line in active_lines(aggregator, macros):
            include = INCLUDE.match(line)
            if not include:
                continue
            component = (APP / include.group(1)).resolve()
            if not component.is_file():
                raise RuntimeError(f"missing included component: {component}")
            count += registrations_in(component, macros)
            for entry in active_lines(component, macros):
                nav = NAV_REGISTRATION.search(entry)
                if nav and (nav[2] == "home-assistant" or nav[1] == "ha-discovery"):
                    ha_navigation.append(nav.groups())
    expected = []
    if expression_is_true("HAS_HA_NATIVE_API", macros):
        expected = [
            ("ha-overview", "home-assistant", "Overview", "ha-overview"),
            ("ha-connection", "home-assistant", "Connections", "ha-connection"),
        ]
        if expression_is_true("HAS_HA_ASSIST_SATELLITE", macros):
            expected.append(("ha-voice", "home-assistant", "Voice Assistant", "ha-voice"))
        if expression_is_true("HAS_CAMERA", macros):
            expected.append(("ha-camera", "home-assistant", "Camera", "ha-camera"))
        categories = "\n".join(active_lines(APP / "web_portal_component_api.cpp", macros))
        if not re.search(r'\{"home-assistant",\s*"Home Assistant",', categories):
            raise RuntimeError("Home Assistant navigation category is not emitted")
    elif expression_is_true("HAS_HA_LIVE || HAS_DISPLAY || HAS_BUTTON", macros):
        expected = [("ha-discovery", "connectivity", "Home Assistant", "ha-discovery")]
    if ha_navigation != expected:
        raise RuntimeError(f"Home Assistant navigation {ha_navigation!r}, expected {expected!r}")
    return count


def main() -> int:
    macros = {"ENABLED": "1", "DISABLED": "0", "CAPACITY": "(ENABLED ? 32 : 0)"}
    assert expression_is_true("CAPACITY > 0 && !DISABLED", macros)
    assert not expression_is_true("CAPACITY == 0 || DISABLED", macros)
    assert expression_is_true("DISABLED || (CAPACITY > 0 && ENABLED)", macros)
    cached = cpp_expression_is_true.cache_info()
    assert expression_is_true("CAPACITY > 0 && !DISABLED", macros)
    repeated = cpp_expression_is_true.cache_info()
    assert repeated.hits == cached.hits + 1 and repeated.misses == cached.misses
    limit = portal_limit()
    print(f"=== Portal component capacity matrix (limit: {limit}) ===")
    failed = False
    for board in configured_boards():
        try:
            count = board_component_count(board)
        except RuntimeError as error:
            print(f"FAIL: {board}: {error}", file=sys.stderr)
            failed = True
            continue
        if count > limit:
            print(f"FAIL: {board} registers {count} portal components (limit: {limit})",
                  file=sys.stderr)
            failed = True
        else:
            print(f"PASS: {board} registers {count}/{limit} portal components")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())