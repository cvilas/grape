# drake: requirements (draft outline)

Status: draft, 2026-12-14. Words are used as follows: **must** is required for v1, **should** is wanted for v1 but
can slip, **may** is a nice to have. Each requirement has an ID so tests can reference it (`// REQ: DRK-FMT-04`).
Open decisions are listed in [section 12](#12-open-decisions); requirements that depend on one say so.

## 1. Scope

drake records timestamped binary messages from many streams into local files on a Raspberry Pi 5 with an NVMe
drive, and reads them back, mostly on a workstation.

- **In scope:** file format, writer library (a pure C++ API), reader library, CLI tools.
- **Out of scope for v1:** an IPC layer (for example a recorder that subscribes to grape IPC topics), which can be
  added later on top of the writer API; playback (`DrakePlayer` in the README); image or video encoding; network
  streaming; encryption; writing on non-Linux platforms.

## 2. Reference workload and platform

| Streams | Rate | Message size | Data rate | Messages/s |
|---|---|---|---|---|
| 3 IMUs | 1 kHz | ~64 B | 0.2 MB/s | 3,000 |
| 2 lidars (Ouster-class) | 100 Hz | ~60 KB | 12 MB/s | 200 |
| ~50 other streams | 10–100 Hz | 50–500 B | ≤ 1 MB/s | ≤ 5,000 |
| 3 cameras, MJPEG 1080p from the camera | 60 Hz | ~300 KB | 54 MB/s | 180 |
| *or* 3 cameras, raw NV12 720p | 60 Hz | 1.38 MB | 249 MB/s | 180 |
| *or* 3 cameras, raw NV12 1080p | 60 Hz | 3.11 MB | 560 MB/s | 180 |

| Camera option | Total | Per hour | Total × 1.5 headroom |
|---|---|---|---|
| MJPEG 1080p | 67 MB/s | 0.24 TB | 101 MB/s |
| Raw 720p | 262 MB/s | 0.94 TB | 393 MB/s |
| Raw 1080p | 573 MB/s | 2.06 TB | 860 MB/s |

About 8,400 messages/s in every case.

**Platform:**
- Raspberry Pi 5: 4 × Cortex-A76, 2 MB of L3 shared by all cores, LPDDR4X.
- NVMe on PCIe x1. Gen 2 is the default, about 400–450 MB/s usable. Gen 3 (`dtparam=pciex1_gen=3`, not officially
  supported) gives about 800–900 MB/s usable.
- Up to two cores are isolated for real-time (RT) threads. The recorder shares the other cores with the OS and IPC.
- The Pi 5 has no hardware video encoder, and software encoding of 3 × 1080p60 doesn't fit on the free cores. Images
  therefore arrive compressed by the camera or not at all (D3).
- Raw 1080p exceeds the Gen 2 link and leaves less than 1.5× headroom on Gen 3. Consumer NVMe drives also slow down
  once their SLC cache fills, and throttle when hot.

**Small messages.** Robotics systems produce many messages of a few tens of bytes (states, flags, counters). MCAP
spends 47 B on each message: a 31 B record header, plus a 16 B index entry stored outside the compressed chunks. For
payloads this small, that overhead is larger than the data, and the index entries can't be compressed away. This
drives DRK-FMT-09.

## 3. Recording (REC)

- **DRK-REC-01** must record at least 1,000 channels into one recording.
- **DRK-REC-02** each message must carry: channel ID, `log_time` (ns, when the recorder received it), `publish_time`
  (ns, from the source), and payload bytes from 0 B up to at least 64 MiB.
- **DRK-REC-03** channels must be addable at any point during a recording. A channel's metadata (name, type name,
  schema reference, message encoding, user key/values) must be written before its first message.
- **DRK-REC-04** payloads must be opaque bytes. drake must not depend on any serialisation library. Schemas are stored
  as blobs of (name, encoding, bytes).
- **DRK-REC-05** the writer must be a pure C++ API with no dependency on IPC or any transport, for example
  `write(channel, publish_time, std::span<const std::byte>)`. An IPC layer must be possible on top of it without
  changing it: thread-safe for many producer threads, with no assumptions about which threads call it.
- **DRK-REC-06** there must be a write API that RT threads can call: no allocation, no locks, no system calls,
  bounded execution time. It returns accepted or dropped.
- **DRK-REC-07** writing must never block a producer. When staging memory is full, the message is dropped.
- **DRK-REC-08** drops must be counted per channel, written to the file (count and time range), and visible while
  recording.
- **DRK-REC-09** should support settings per channel: compression (none or lz4), and priority under overload (for
  example, drop camera frames before IMU samples).
- **DRK-REC-10** must support start and stop, and starting a new file at a set size and/or duration, without losing or
  duplicating messages at the boundary.
- **DRK-REC-11** must store key/value metadata per recording and attachments (calibration, configuration files).
- **DRK-REC-12** may record gaps in a source's sequence numbers, where the transport provides them.

## 4. File format (FMT)

- **DRK-FMT-01** magic bytes and format version at the start and the end of every file.
- **DRK-FMT-02** every record must start with a type tag and a length, so readers can skip record types they don't
  know. New record types must not need a major version bump.
- **DRK-FMT-03** files must be self-describing: every schema, channel and piece of metadata needed to read the
  messages is inside the file.
- **DRK-FMT-04** messages must be grouped into chunks. Each chunk records its compression, compressed and
  uncompressed sizes, CRC, time range, and the channels it contains.
- **DRK-FMT-05** a chunk must be closed when it reaches a size limit (default 4 MiB) or an age limit (default 1 s),
  whichever comes first. The age limit bounds how much data a crash can lose. A message larger than the size limit is
  written as a chunk of its own.
- **DRK-FMT-06** messages must be in `log_time` order within a channel. They need not be in global time order on
  disk (D2).
- **DRK-FMT-07** files must end with a summary: schemas, channels, a chunk index (offset, time range, message count
  per channel), statistics, and drop records. A fixed-size footer points to the summary.
- **DRK-FMT-08** a file must be readable without its summary (by scanning from the start), so truncated files can be
  read and repaired.
- **DRK-FMT-09** per-message overhead must be at most 24 B before compression, and there must be no per-message
  index.
- **DRK-FMT-10** should place payloads at 8-byte alignment inside uncompressed chunk data, so readers can access
  plain data types without copying.
- **DRK-FMT-11** all fields must be little-endian with fixed widths. The format must be specified in a standalone,
  versioned document, and checked against golden files for each version.
- **DRK-FMT-12** either the format is a subset of MCAP, or the tools must convert recordings to MCAP without loss
  (D1).

## 5. Performance (PERF)

Measured on a Pi 5 with the target NVMe drive, running the reference workload, unless stated otherwise.

- **DRK-PERF-01** must record the MJPEG workload for at least 4 h with no drops.
- **DRK-PERF-02** must sustain 1.5 × the configured workload in the benchmark (DRK-TOOL-05). The headroom covers
  pauses while the drive runs garbage collection and while ext4 commits its journal.
- **DRK-PERF-03** should reach at least 80 % of the drive's measured sequential write speed with large messages
  (the raw camera case).
- **DRK-PERF-04** must use at most 50 % of one core for the MJPEG workload, not counting the producers' own work.
- **DRK-PERF-05** payload bytes must be copied at most once between the producer and the disk: into staging memory,
  then written from there.
- **DRK-PERF-06** staging memory must be fixed in size and allocated up front. By default it must absorb a 2 s stall
  in disk writes at the configured rate (about 150 MB for the MJPEG workload).
- **DRK-PERF-07** the RT write API (DRK-REC-06) must take at most 5 µs at p99.9 and 20 µs at worst for payloads up to
  4 KiB, on an isolated A76 core.
- **DRK-PERF-08** the reader on a workstation should scan at least 2 GB/s for large-message files and 10 M messages/s
  for small-message files. Opening a 100 GB file with a summary should take at most 100 ms.
- **DRK-PERF-09** for messages of 1 KiB or more, the file should be at most 5 % larger than the sum of the payloads.

## 6. Coexisting with real-time threads (RT)

- **DRK-RT-01** recorder threads (writing, compression) must run only on configured cores. By default those are the
  cores not used for RT.
- **DRK-RT-02** recording must not degrade RT loops. Test: a 1 kHz RT loop on an isolated core, measured with the
  recorder idle and then at 1.5 × workload. Wake-up jitter at p99.99 may grow by at most 10 µs (threshold to be
  confirmed).
- **DRK-RT-03** the deployment guide must cover:
  - CPU isolation (`isolcpus`, `nohz_full`)
  - routing NVMe and other interrupts to cores not used for RT
  - the CPU mask for writeback worker threads
  - Gen 3 PCIe configuration
  - the file system (ext4 or XFS, `noatime`)
  - thermal management for the drive
- **DRK-RT-04** recording must not let dirty page-cache memory grow without bound. Use `O_DIRECT`, or
  `sync_file_range` plus `posix_fadvise`, kept under a configured limit (D4).
- **DRK-RT-05** buffers used by the RT write path must be locked in memory and touched in advance, so they never
  page-fault.

## 7. Robustness (ROB)

- **DRK-ROB-01** after a power cut, at most the last 2 s of data (configurable) may be lost. Everything older must be
  readable.
- **DRK-ROB-02** a corrupted chunk must not stop the rest of the file from being read. Use the CRC to detect it, then
  find the next chunk.
- **DRK-ROB-03** a recover tool must rebuild the summary of a truncated file.
- **DRK-ROB-04** when the disk is full, recording must stop cleanly, close the file with a valid summary, and report
  the problem. It must warn when free space crosses configured thresholds.
- **DRK-ROB-05** I/O errors must be reported and must never crash the host process.
- **DRK-ROB-06** the reader must be safe on arbitrary input: no crashes, no undefined behaviour, and bounded memory
  allocation (fuzz-tested).

## 8. Reading (READ)

- **DRK-READ-01** must iterate messages in `log_time` order across channels, filtered by channel and time range.
- **DRK-READ-02** must iterate one channel efficiently, skipping chunks that don't contain it (using the chunk index).
- **DRK-READ-03** must give payloads without copying them: a span into the memory-mapped file or into the
  decompressed chunk.
- **DRK-READ-04** should seek to a timestamp, at chunk granularity, using the summary.
- **DRK-READ-05** should be usable from Python (nanobind), returning `bytes` objects or NumPy views.
- **DRK-READ-06** must run on Linux x86-64 and aarch64. Reading may trade memory and threads for speed, for example
  by decompressing chunks in parallel.

## 9. Tools (TOOL)

- **DRK-TOOL-01** `drake info`: channels, message counts, rates, sizes, time range and drops.
- **DRK-TOOL-02** `drake cat`: print messages filtered by channel and time (metadata, with an optional hex dump).
- **DRK-TOOL-03** `drake recover`: repair truncated files (DRK-ROB-03).
- **DRK-TOOL-04** `drake export --mcap`, needed only if the format is not MCAP (D1).
- **DRK-TOOL-05** `drake bench` should generate the reference workload synthetically, with configurable rates and
  sizes. It is the load generator for the PERF and RT tests.
- **DRK-TOOL-06** may provide `split`, `merge`, `trim`, and offline recompression with zstd.

## 10. Implementation (IMPL)

- **DRK-IMPL-01** C++26. Must build with grape's GCC and Clang toolchains, including the aarch64 cross-compilers.
- **DRK-IMPL-02** the core library depends only on the standard library and lz4, which grape already has. zstd is
  allowed in offline tools only.
- **DRK-IMPL-03** the core (format, writer, reader) should stay under about 2,500 lines, not counting tests and tools.
- **DRK-IMPL-04** errors are returned as `std::expected`. No exceptions on the write path.
- **DRK-IMPL-05** use C++26 features where they make the code simpler, but only those that work on all of grape's
  toolchains: GCC with libstdc++, and Clang with libstdc++ and with libc++. Features supported by only some of
  them, such as contracts, `std::inplace_vector` and static reflection as of 2026-12, are not used until all of them
  support it (see DESIGN.md, section 10).
- **DRK-IMPL-06** follow grape's module conventions: `gbs`, README, examples, tests.

## 11. Verification (VER)

- **DRK-VER-01** round-trip unit tests for every record type, plus golden files for each format version.
- **DRK-VER-02** fuzz the reader with libFuzzer (DRK-ROB-06).
- **DRK-VER-03** crash tests: `kill -9` in CI, and real power cuts on the Pi (DRK-ROB-01).
- **DRK-VER-04** a 4 h soak test on a Pi 5 with the target drive at the reference workload. Pass means zero drops.
  Log drive temperature and throttling.
- **DRK-VER-05** the RT interference test from DRK-RT-02.
- **DRK-VER-06** ASan, UBSan and TSan in CI, and RTSan on the RT write API.

## 12. Open decisions

- **D1 Own format or an MCAP subset.**
  - A hand-written writer for a subset of MCAP gets Foxglove and the `mcap` CLI and libraries for free, with no
    export tool and no spec to write. It can use chunk indexes only, since MCAP's message indexes are optional.
  - Its costs: a 31 B message header (DRK-FMT-09 would need to become 31 B), no payload alignment, and CRC32 rather
    than CRC32C. The A76 has hardware instructions for both CRCs.
  - With one channel per chunk (D2), an own format can move the channel ID into the chunk header. That leaves 24 B
    per message (`log_time`, `publish_time`, size, and a sequence number that makes drops visible), with
    8-byte-aligned payloads and padding records for `O_DIRECT`. A converter to MCAP on the workstation is about 200 lines using the official library.
  - **Recommendation:** an own minimal format plus `drake export --mcap`. Check whether Foxglove plays MCAP files
    that have chunk indexes but no message indexes well before relying on that.
- **D2 Global time order on disk, or merging in the reader.**
  - The README plans a k-way merge in the writer. That makes the Pi hold every source's data back until the slowest
    source catches up.
  - Chunks per channel (or channel group) with the merge done in the reader keep the Pi's work to appending. They
    also allow different compression per chunk and suit reading on a workstation.
  - The cost is that a crash can lose up to the chunk age limit (DRK-FMT-05).
  - **Recommendation:** merge in the reader.
- **D3 Camera data.** Compressed by the camera, or raw. This decides whether the target is about 70 MB/s or about
  575 MB/s, whether Gen 3 PCIe and a TLC drive with high sustained writes are needed, and whether storage is 0.24 TB/h
  or 2 TB/h.
- **D4 Write path.** Buffered writes with `sync_file_range`, `O_DIRECT` with aligned buffers, or `io_uring`.
  **Recommendation:** start with one writer thread doing buffered `pwritev`, which writes a chunk header and its data
  from separate buffers without copying them together. Follow it with `sync_file_range` and
  `posix_fadvise(DONTNEED)` to keep the page cache bounded. Move to `O_DIRECT` (removing the kernel's copy, which
  matters for raw cameras) or to `io_uring` only if the benchmark shows a need.
- **D5 Clock for `log_time`.** Which clock (grape's clock module, simulated time), and how it is recorded in the
  file's metadata.
- **D6 Compression.** lz4 only on the Pi: lidar compresses about 2.4× at about 760 MB/s per core on a desktop (not yet
  measured on an A76). zstd is used only when recompressing offline.
