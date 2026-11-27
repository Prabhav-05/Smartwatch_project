# Baseline and diagnostic tools

Run portable checks from the repository root:

```sh
python3 -m unittest discover -s tools/tests -v
make -C firmware/test test
make -C mac/test test  # macOS only
(cd android/SmartWatchCompanion && ./gradlew --no-daemon testDebugUnitTest assembleDebug)
```

On a Mac with an unconfigured full Xcode installation, select already licensed
Command Line Tools with `DEVELOPER_DIR=/Library/Developer/CommandLineTools`.
Android requires JDK 17 and SDK platform 34/build tools 34.0.0; the checked-in
wrapper selects Gradle 8.2, matching Android Gradle Plugin 8.2.0. CI explicitly
selects JDK 17, installs those SDK packages, and runs JVM tests plus the debug
APK build on Ubuntu 24.04. Normal online dependency resolution is enabled.
CI also runs the firmware/tool checks on Linux and Swift checks on macOS. Device
pairing, call sequences, sleep, charge inference and battery runtime still need
the physical acceptance matrix in `docs/PROJECT_REVIEW_AND_PLAN.md`.

`release.json` defines the release/protocol version. The owner has not selected
a first-party public license; existing dependency licenses remain their own.
The manifest records the exact source hashes, Git commit and dirty status,
explicit build-tool versions, and named artifact hashes without changing Git.
Its own output path is excluded from source hashing, including when replacing
a manifest inside a source directory.
Record the versions printed by the actual build environment:

```sh
python3 tools/release_manifest.py --output /tmp/watch-manifest.json \
  --tool-version 'swift=<swift --version output>' \
  --tool-version 'platformio=<pio --version output>' \
  --tool-version 'android-gradle-plugin=<version from app/build.gradle>' \
  --artifact firmware=firmware/.pio/build/xiao/firmware.bin \
  --artifact android=android/SmartWatchCompanion/app/build/outputs/apk/debug/app-debug.apk \
  --artifact mac=mac/build/SmartWatchMac.app/Contents/MacOS/SmartWatchMac
```

Use actual version strings and artifact paths. `--require-clean` rejects a
dirty or unavailable Git baseline; use it for a release after owner review.
The manifest establishes provenance, not bit-for-bit build reproducibility or
proof that an artifact was installed. Protocol 2's running firmware build ID
must also be checked after reboot. Do not commit unrelated existing work to
make this check pass.

`battery_test/battery_test.py` lazily requires `bleak` only for an actual run.
Its default workload reads power counters; `--simulate` explicitly enables
phone/wearer events on bench-enabled firmware and changes step counts. New
computers need physical owner pairing. Keep-awake support uses the host's
optional native mechanism and is released on exit. `analyze.py` loads the
voltage curve from `firmware/smartwatch/protocol_parse.h`, so it shares the
firmware calibration. Neither tool establishes a measured battery-life claim
until a real, documented discharge workload is complete.

`capture_debug_serial.py --help` works without `pyserial`. Real capture requires
it and either a unique USB serial device or explicit `--port`. Output stays
local in `diagnostics/` by default, with notification/caller/media fields
redacted. Only `--include-content` retains them; only explicit `--ingest URL`
forwards records. Review any diagnostic file before sharing it.

CAD generation and previews are documented in `case/README.md`. Failed geometry
or exports never publish over the last validated revision; the generator
retains the prior output directory and records geometry/output provenance.
