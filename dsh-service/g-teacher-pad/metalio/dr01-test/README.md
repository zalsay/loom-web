# Offline DR01 tests

From the workspace root, run:

```sh
python3 dsh-service/g-teacher-pad/metalio/dr01-test/run.py /absolute/path/to/firmware
```

The argument is the regular Pad firmware working tree after applying the client sources. The runner needs Python 3, `pkg-config` with `libcjson` and `mbedcrypto` available, and `clang++` with AddressSanitizer and UndefinedBehaviorSanitizer; set `CXX` to override the compiler. It compiles the actual DR01 source in a temporary directory and does not modify the firmware tree or its build directory. It does not require ESP-IDF, network access, credentials, or hardware.

- `frame_test.cc`: valid replies, size bounds, all truncations of a sample, trailing data, UTF-8 and text controls, no exposed continuation data, and 200,000 deterministic mutations.
- `transport_test.cc`: actual client logic linked to stub ESP APIs; verifies the HTTP request, previous-turn context and Opus upload, partial reads/writes, cancellation, error responses, out-of-memory, redirects, duplicate or invalid framing headers, overflow, trailing data and continuation rejection. The UUID test uses fake entropy; it does not test hardware randomness.

Use `--context-only` to run the focused context transport fixtures (role order, JSON escaping, and the message and byte limits).

These tests do not validate live TLS, backend configuration, time synchronization, microphone capture or playback.
