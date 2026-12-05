# G Teacher offline host tests

From the repository root, point the runner at the **patched firmware tree** containing the voice controller. For the local test checkout:

```sh
FW="${TMPDIR:?}loom-pad-check.4FhCHw/firmware"
bash dsh-service/g-teacher-pad/metalio/test/run_voice_test.sh "$FW" --with-page
```

Omit `--with-page` to run only the controller tests. Use `CXX=clang++` or another C++17 compiler with AddressSanitizer and UndefinedBehaviorSanitizer support if the default `c++` does not provide them. The runner does not write to the firmware checkout or require ESP-IDF tools at runtime.

- **Controller:** The runner stages a verbatim copy of the production `g_teacher_voice.cc` so nearby application/ESP headers can be shadowed; it uses the production controller, audio wrapper, DR01 and BOOT interfaces. The test manually drains application and worker queues, fakes read-only NVS with obviously synthetic credentials, and replaces the DR01 transport with an in-memory function. It checks release-before-start and stale holds, short and maximum captures, one submission only after release, the exact WAV header and every PCM sample, cancellation before/during/after the worker, playback completion and stop, unconfigured and factory-busy gating, and representative failures.
- **Page:** The production `g_teacher_screen.cc` is compiled against a lightweight LVGL test double and a fake voice snapshot. It checks Chinese/English navigation, physical AI key routing, suppression during overlays and across load epochs, transcript/status updates, and cancellation/timer teardown on exit. It is not a pixel-layout test.

To test only the new header navigation on all eight pages (Chinese and English), without running voice or other page scenarios:

```sh
bash dsh-service/g-teacher-pad/metalio/test/run_voice_test.sh "$FW" --header-nav-only
```

No live transport, time delays, audio hardware, NVS, or Pad is used. The scheduled ordering is deterministic; these tests do not certify thread timing, ESP audio/DMA behavior, TLS/server integration, or physical screen/keys.
