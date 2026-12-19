#!/usr/bin/env python3
"""Run host-side C and calibration generator tests without a board or SDK."""
import csv
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile


FIRMWARE = Path(__file__).resolve().parents[1]
APP = FIRMWARE / "project" / "main"


def test_c(root):
    binary = root / "test_flashduck"
    subprocess.run([
        *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
        "-pedantic", "-I", str(APP), str(FIRMWARE / "tests" / "host.c"),
        str(APP / "direct_motion.c"), str(APP / "direct_mode.c"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True)


def test_provisioning(root):
    def generate(name, left, center, right):
        return subprocess.run([
            sys.executable, str(FIRMWARE / "make-hotspot-provisioning.py"), str(root / name),
            "--left-us", str(left), "--center-us", str(center), "--right-us", str(right),
        ], capture_output=True, text=True)

    for name, left, right in (("normal", 1400, 1600), ("reversed", 1600, 1400)):
        result = generate(name, left, 1500, right)
        assert result.returncode == 0, result.stderr
        with (root / name / "neck.csv").open(newline="", encoding="utf-8") as f:
            assert list(csv.reader(f)) == [
                ["key", "type", "encoding", "value"], ["duck_direct", "namespace", "", ""],
                ["center_us", "data", "u16", "1500"], ["left_us", "data", "u16", str(left)],
                ["right_us", "data", "u16", str(right)],
            ]
        assert generate(name, right, 1500, left).returncode != 0
    for left, center, right in ((999, 1000, 1100), (1850, 1900, 2001), (1250, 1400, 1501),
                                (1450, 1450, 1600), (1450, 1601, 1600)):
        assert generate("invalid", left, center, right).returncode != 0
        assert not (root / "invalid").exists()


def test_agent_config(root):
    import runpy
    api = runpy.run_path(str(FIRMWARE / 'make-agent-config.py'))
    import base64, json, time
    def jwt(aud, exp=3600):
        enc = lambda x: base64.urlsafe_b64encode(json.dumps(x).encode()).decode().rstrip('=')
        return '.'.join((enc({'alg':'RS256'}), enc({'aud':aud,'exp':int(time.time())+exp}), 'testsig'))
    fields = ('Lab, wifi', 'example"password', jwt('edu-api'))
    values = api['validate'](*fields)
    private = root / 'agent-private'
    api['write_config'](private, values)
    assert private.stat().st_mode & 0o077 == 0
    file = private / 'agent.csv'
    assert file.stat().st_mode & 0o077 == 0
    with file.open(newline='') as fd:
        rows = list(csv.reader(fd))
    assert rows[:2] == [['key', 'type', 'encoding', 'value'], ['agent_cfg', 'namespace', '', '']]
    assert [row[3] for row in rows[2:]] == list(fields)
    assert [row[0] for row in rows[2:]] == ['ssid', 'psk', 'edu_token']
    assert api['validate'](*fields[:2]) == api['validate_wifi'](*fields[:2])
    assert api['validate'](*fields[:2], edu_token=fields[2])[-1] == ('edu_token', fields[2])
    help_text = subprocess.check_output([sys.executable, str(FIRMWARE / 'make-agent-config.py'), '--help'], text=True)
    assert 'omit the optional edu-api access token' in ' '.join(help_text.split())
    assert 'alias' not in help_text
    assert api['validate_wifi'](*fields[:2]) == [('ssid', fields[0]), ('psk', fields[1])]
    try:
        api['validate_wifi']('Lab', 'too-short'[:7])
    except ValueError:
        pass
    else:
        raise AssertionError('invalid pairing-only Wi-Fi credentials were accepted')
    try:
        api['write_config'](private, values)
    except FileExistsError:
        pass
    else:
        raise AssertionError('refused overwrite expected')
    for idx, invalid in ((0, '长' * 11), (1, 'short'), (2, 'legacy-api-key'), (2, jwt('edu-api', -60)), (2, jwt('model-request'))):
        args = list(fields); args[idx] = invalid
        try:
            api['validate'](*args)
        except ValueError:
            continue
        raise AssertionError('invalid Agent config was accepted')


def main():
    with tempfile.TemporaryDirectory(prefix="flashduck-test-") as temp:
        root = Path(temp)
        test_c(root)
        test_provisioning(root)
        test_agent_config(root)
    for name in ("test-dog-audio-play.py", "test-display.py", "test-remote-actions.py", "test-mic-cam.py", "test-voice.py", "test-mode-persistence.py"):
        subprocess.run([sys.executable, str(FIRMWARE / "tests" / name)], check=True)
    print("PASS: hotspot credentials, voice mode transitions, motion bounds, calibration, LCD and microphone tests")


if __name__ == "__main__":
    main()
