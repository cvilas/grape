# Realtime tests

## RealtimeSanitizer probe

`rtsan_probe.cpp` verifies that RealtimeSanitizer is active rather than merely enabled in the build.

The probe deliberately allocates memory inside a `[[clang::nonblocking]]` function. RTSan must
terminate the process with an `unsafe-library-call` report, so CTest requires that report in the
process output. The target disables optimization to ensure the deliberately unsafe allocation
cannot be eliminated.

The probe is built only by the `llvm-rtsan` preset. It is not part of the normal test build and must
not be treated as an application error or changed to pass without a sanitizer report.
