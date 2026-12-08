#!/usr/bin/env python3
"""Build the actual DR01 source with host sanitizers and run offline fixtures."""

import argparse
import base64
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent


def decode_request(path):
    head, body = path.read_bytes().split(b"\r\n\r\n", 1)
    first, *lines = head.decode("ascii").split("\r\n")
    headers = {}
    for line in lines:
        key, value = line.split(": ", 1)
        assert key.lower() not in headers, f"Repeated header: {key}"
        headers[key.lower()] = value
    assert first == "POST /model-request/v1/responses HTTP/1.1"
    assert int(headers["content-length"]) == len(body)
    assert headers["host"] == "pie.meetlife.com.cn"
    assert headers["accept"] == "application/octet-stream"
    assert headers["content-type"] == "application/json"
    assert headers["authorization"] == "FlashDuck " + "0123456789abcdef" * 4
    assert headers["connection"] == "close"
    assert "content-encoding" not in headers and "transfer-encoding" not in headers
    assert re.fullmatch(r"[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}",
                        headers["idempotency-key"])
    return json.loads(body)


def check_audio(data, expected):
    assert base64.b64decode(data, validate=True) == expected
    assert data == base64.b64encode(expected).decode("ascii")


def check_wire(out):
    request = decode_request(out / "request")
    audio = request.pop("audio")
    instructions = request.pop("instructions")
    assert "G 老师" in instructions and "不要调用任何工具" in instructions
    assert request == {
        "audio_model": "test_pad-17",
        "audio_format": "opus",
        "input": [],
        "tools": [
            {
                "type": "function",
                "name": "device_status",
                "description": "读取设备当前模式和开机时间，无参数，无副作用。",
                "parameters": {"type": "object", "properties": {}, "additionalProperties": False},
            },
        ],
        "stream": False,
        "store": False,
        "max_output_tokens": 384,
        "parallel_tool_calls": False,
        "include": ["reasoning.encrypted_content"],
    }
    def packets(frames):
        return b"".join(b"\x00\x5a" + bytes((i * 17 + frame) % 256 for i in range(90))
                        for frame in range(frames))

    check_audio(audio, packets(1))
    for frames in (21, 22, 23, 134):
        msg = decode_request(out / f"request-{frames}")
        assert msg["audio_format"] == "opus"
        check_audio(msg["audio"], packets(frames))
    print("DR01 transport: exact Opus HTTP/JSON and Base64, eight-second upload and mocked failures passed")


def check_context(out):
    empty = decode_request(out / "request")
    assert empty["input"] == []
    request = decode_request(out / "request-context")
    assert request.pop("input") == [
        {"role": "user", "content": '第一轮"引号"'},
        {"role": "assistant", "content": "回答一\n下一行"},
        {"role": "user", "content": "第二轮\\反斜线"},
        {"role": "assistant", "content": "回答二\t制表符"},
        {"role": "user", "content": "第三轮"},
        {"role": "assistant", "content": "回答三"},
    ]
    assert request == {key: value for key, value in empty.items() if key != "input"}
    max_path = out / "request-context-max"
    limit = decode_request(max_path)
    assert limit["input"] == [
        {"role": "user", "content": "\n" * 512},
        {"role": "assistant", "content": "\\" * 2048},
    ] * 3
    assert len(max_path.read_bytes().split(b"\r\n\r\n", 1)[1]) - len(limit["audio"]) <= 24 * 1024
    print("PASS: DR01 empty and three-turn requests, exact text escaping, role order and body limit")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path, help="Firmware root containing main/display/screen/home_screen")
    parser.add_argument("--context-only", action="store_true", help="Run only request-context cases")
    args = parser.parse_args()
    src = args.firmware.resolve() / "main/display/screen/home_screen"
    if not all((src / name).is_file() for name in ("g_teacher_dr01.h", "g_teacher_dr01.cc")):
        parser.error(f"DR01 client sources not found under {src}")

    compiler = shlex.split(os.environ.get("CXX", "clang++"))
    common = [*compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-pedantic", "-g",
              "-fsanitize=address,undefined", "-I", str(src), str(src / "g_teacher_dr01.cc")]
    cjson = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "--libs", "libcjson"], text=True))
    mbedcrypto = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "--libs", "mbedcrypto"], text=True))
    with tempfile.TemporaryDirectory(prefix="dr01-test-") as work:
        out = Path(work)
        for name, flags in (("frame_test", []), ("transport_test", ["-DESP_PLATFORM", "-I", str(HERE / "stubs")])):
            if args.context_only and name != "transport_test":
                continue
            exe = out / name
            subprocess.run([*common, *flags, str(HERE / f"{name}.cc"), *cjson, *(mbedcrypto if flags else []), "-o", str(exe)], check=True)
            transport_args = [work, *(["--context-only"] if args.context_only else [])]
            subprocess.run([str(exe), *(transport_args if name == "transport_test" else [])], check=True)
        check_context(out)
        if not args.context_only:
            check_wire(out)


if __name__ == "__main__":
    main()
