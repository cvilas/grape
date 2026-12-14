# drake: design

Status: draft, 2026-12-14. Requirements are in [REQUIREMENTS.md](REQUIREMENTS.md), and IDs such as DRK-REC-06 refer
to them. This document settles open decisions D1, D2 and D4 there. D3 (camera data) and D5 (clock) remain open.

## 1. Overview

drake writes timestamped byte messages from many producers into files on a Raspberry Pi, and reads them on a
workstation. The design rests on three choices:

1. **Each channel has one producer.** Every channel has its own staging memory with a single producer and a single
   consumer. The real-time write path is wait-free, makes no system calls, and a busy channel can never cause drops on
   another channel.
2. **Each chunk holds one channel, and channels are merged in the reader.** The Pi only appends. Putting messages into
   global time order happens on the workstation, where it is cheap.
3. **One writer thread does all file I/O**, in large writes taken straight from staging memory.

```
 producer threads (any core, including RT)        writer thread (non-RT core)              file
 ─────────────────────────────────────────        ───────────────────────────              ────
 imu0.write() ─► [ch 0 staging: buffer pool] ─┐
 imu1.write() ─► [ch 1 staging: buffer pool] ─┼─► every 5 ms: drain full buffers,  ─► pwritev ─► [chunk ch0][chunk ch2]...
 cam0.reserve()/commit() ─► [ch 2 staging]  ─┘    flush aged partial buffers,                    [Summary][Footer]
                                                  lz4 where configured, fdatasync every 1 s
 Writer::addChannel() ─► control queue (mutex) ─► (schema and channel records written before any data)
```

## 2. Concepts

| Term | Meaning |
|---|---|
| **Schema** | `(name, encoding, bytes)` describing a payload type. drake never interprets it (DRK-REC-04). |
| **Channel** | One stream of messages: `(topic, source, schema, message encoding, metadata)`, with a 16-bit ID. |
| **Message** | `(log_time, publish_time, sequence, payload)` on one channel. |
| **Chunk** | A run of consecutive messages from **one** channel, optionally lz4-compressed and CRC-checked. |
| **Recording** | A series of files (split by size and/or duration), each one readable on its own. |

### Topic and source

Several sources publishing on the same topic is a real case, for example two IMUs both publishing on `/imu`. It
doesn't need a second ID in every message, though:

- A channel is the pair `(topic, source)`. `source` is an optional string such as `"imu_left"` or a publisher ID.
  Both are stored once, in the channel record.
- Each message pays only for the channel ID, and since a chunk holds one channel, that ID sits in the chunk header,
  not in the message.
- The reader can select by topic, which returns every channel on that topic, or by `(topic, source)`.
- This fits the single-producer rule: different sources are different producers, so they get different channels.
- An IPC layer added later would map each `(topic, publisher entity ID)` to a channel the first time it sees it.

So the concept is worth keeping. A separate `source_id` in every message would have been the needless part.

## 3. Writer API

The API is plain C++, with no IPC or transport dependency (DRK-REC-05).

```cpp
namespace grape::drake {

using Timestamp = std::chrono::nanoseconds;                    // since the epoch of the clock set for the recording

enum class Compression : std::uint8_t { None, Lz4 };

struct WriterConfig {
  std::filesystem::path directory;
  std::string file_prefix;                                     // files are <prefix>_<NNNN>.drake
  std::uint64_t split_bytes = 0;                               // 0 = never split
  std::chrono::seconds split_duration{ 0 };
  std::chrono::milliseconds poll_period{ 5 };
  std::chrono::milliseconds sync_period{ 1000 };
  std::vector<unsigned> writer_cpus;                           // affinity of the writer thread (DRK-RT-01)
  ClockId clock = ClockId::Monotonic;                          // D5
};

struct ChannelConfig {
  std::string topic;
  std::string source;                                          // optional
  SchemaId schema;
  std::string message_encoding;
  std::vector<std::pair<std::string, std::string>> metadata;
  Compression compression = Compression::None;
  std::size_t buffer_bytes = 64 * 1024;                        // must hold at least one record of the largest message
  std::size_t buffer_count = 4;                                // staging = buffer_bytes × buffer_count
  std::chrono::milliseconds max_chunk_age{ 1000 };             // DRK-FMT-05
};

/// Control plane. Thread-safe. Not real-time safe: may lock and allocate.
class Writer {
public:
  [[nodiscard]] static auto create(WriterConfig config) -> std::expected<Writer, Error>;
  [[nodiscard]] auto addSchema(std::string_view name, std::string_view encoding,
                               std::span<const std::byte> data) -> std::expected<SchemaId, Error>;
  [[nodiscard]] auto addChannel(const ChannelConfig& config) -> std::expected<Channel, Error>;
  [[nodiscard]] auto addMetadata(std::string_view name, const KeyValues& values) -> std::expected<void, Error>;
  [[nodiscard]] auto addAttachment(std::string_view name, std::string_view media_type,
                                   std::span<const std::byte> data) -> std::expected<void, Error>;
  [[nodiscard]] auto stats() const -> WriterStats;             // per channel: written, dropped, bytes (DRK-REC-08)
  [[nodiscard]] auto close() -> std::expected<void, Error>;    // flush, write the summary, close. The destructor calls this
};

/// Data plane. Move-only. ONE producer thread at a time. Wait-free and real-time safe (DRK-REC-06).
class Channel {
public:
  /// Copy a payload in. Returns false if it was dropped (staging full, or larger than a buffer).
  auto write(Timestamp publish_time, std::span<const std::byte> payload) noexcept -> bool;
  auto write(Timestamp log_time, Timestamp publish_time, std::span<const std::byte> payload) noexcept -> bool;

  /// Zero-copy alternative: serialise straight into staging, then commit. An empty span means dropped.
  auto reserve(std::size_t max_bytes) noexcept -> std::span<std::byte>;
  void commit(Timestamp publish_time, std::size_t used_bytes) noexcept;

  [[nodiscard]] auto id() const noexcept -> ChannelId;
};
}
```

- **Producers:** each channel must have a single producer. Debug builds check this with `assert`, by recording the
  producer's thread ID. Write from as many threads as you like, as long as each thread uses its own channels.
- **Lifetime:** a `Channel` holds a reference to state owned by the `Writer`. Using a channel after `close()` is a
  precondition violation, checked with `assert` in debug builds, as grape's real-time queues do.
- **`log_time`:** when the caller doesn't pass it, `write()` reads the configured clock through vDSO
  (`clock_gettime`, about 30 ns, no system call).

## 4. Staging and the writer thread

### 4.1 Staging for each channel

```
Channel state
  producer-owned:  Buffer* current; std::size_t pos; std::uint32_t next_sequence;
  shared:          std::atomic<Buffer*> open;                 // buffer being filled, so the writer can flush aged data
                   SpscQueue<Buffer*> full;                   // producer → writer
                   SpscQueue<Buffer*> free;                   // writer → producer
                   std::atomic<std::uint64_t> dropped, oversize;
Buffer
  std::byte* data (4 KiB-aligned, locked in memory, touched in advance); std::size_t capacity;
  std::atomic<std::size_t> committed;                         // bytes [0, committed) are complete and immutable
  std::size_t flushed;                                        // writer-owned: bytes [0, flushed) are already on disk
  Timestamp first_log_time;                                   // set on the first record, used for the age check
```

**`write()`, on the producer:**
1. Set `sequence = next_sequence++`. Dropped messages use up a sequence number too, so the gaps on disk are exactly
   the drops.
2. Compute `need = 24 + pad8(payload.size())`. If `need` is larger than `capacity`, increment `oversize` and return
   `false`.
3. If `current` has fewer than `need` bytes left:
   - Push `current` onto `full`.
   - Pop a buffer from `free`. If there is none, set `current = nullptr`, increment `dropped`, and return `false`.
   - Otherwise set `pos = 0` and `open.store(current, release)`.
4. Write the record header and copy the payload in at `pos`, then advance `pos`.
5. `current->committed.store(pos, release)`.

That is a few loads and stores, one `memcpy` and no system calls. `reserve()`/`commit()` split step 4 so the caller
writes the payload itself.

**The writer, for each channel on each pass:**
1. `B = open.load(acquire)`.
2. Pop every buffer from `full`, in order. For each one, write `[flushed, committed)` as a chunk, reset it, and push
   it onto `free`.
3. If `B` wasn't among the buffers just popped, and `B->first_log_time` is older than `max_chunk_age`, write
   `[B->flushed, B->committed.load(acquire))` as a chunk and advance `B->flushed`. The producer keeps appending after
   `committed` while this happens. Bytes before `committed` never change, so no handshake is needed.

The order of these steps keeps each channel's chunks in time order on disk. Any buffer sealed after step 1 is either
`B` itself (handled in step 2) or newer than `B` (handled on the next pass). A buffer goes back to `free` only after
it has been fully written, so the producer never overwrites data that hasn't reached the disk.

The writer finds each chunk's record count and first and last `log_time` by stepping through the record headers in
the range, which also validates them. This costs about 1,000 headers a second for a 1 kHz channel.

### 4.2 The writer thread

A single `std::jthread`, pinned to `writer_cpus` with `grape::realtime::setCpuAffinity` and run at normal
(`SCHED_OTHER`) priority. Producers can't wake it without a system call, so it polls. Each pass, every
`poll_period`:

1. Handle the control queue (new schemas, channels, metadata, attachments), so their records always come before any
   data that depends on them.
2. Do the channel passes from 4.1, compressing chunks of lz4 channels into a scratch buffer owned by the writer.
3. Every `sync_period`, run the durability step (section 5).
4. Split to a new file if a size or duration limit has been reached (section 6.5).

If benchmarks show one thread can't keep up with compression, add worker threads for compression only. File writes
stay on one thread.

### 4.3 Sizing staging

Rule: `buffer_bytes × (buffer_count − 1)` must hold at least 2 s of data at the channel's peak rate (DRK-PERF-06).
Starting points for the reference workload:

| Channel | `buffer_bytes` | `buffer_count` | Staging |
|---|---|---|---|
| IMU, 1 kHz × 64 B | 64 KiB | 4 | 256 KiB |
| Other, ≤ 100 Hz | 64 KiB | 3 | 192 KiB |
| Lidar, 100 Hz × 60 KB | 4 MiB | 4 | 16 MiB |
| Camera, MJPEG ~300 KB at 60 Hz | 8 MiB | 6 | 48 MiB |
| Camera, raw 1080p 3.1 MB at 60 Hz | 16 MiB | 10 | 160 MiB |

## 5. Disk I/O (D4)

- **Opening a file:** `open(O_CREAT | O_EXCL | O_CLOEXEC)`, then `fallocate` in 256 MiB steps to limit
  fragmentation. Keep 16 MiB in reserve at all times so the summary can still be written when the disk is full
  (DRK-ROB-04). On close, `ftruncate` to the actual size.
- **Writing:** `pwritev(fd, {chunk header, staging range}, offset)` writes straight from staging with no copy in user
  space. Top-level records are padded to 8 bytes.
- **Durability, every `sync_period`:**
  - `sync_file_range(SYNC_FILE_RANGE_WRITE)` on the range written since the last pass
  - `fdatasync` once a second
  - then `posix_fadvise(POSIX_FADV_DONTNEED)` on ranges already synced, so the page cache doesn't grow without bound
    (DRK-RT-04)

  The most a power cut can lose is about `max_chunk_age + sync_period`, 2 s by default (DRK-ROB-01).
- **Later, only if the benchmark calls for it:** `O_DIRECT`. Staging is already 4 KiB-aligned, and padding records
  can align chunk ends. This removes the copy into the page cache, which matters for raw cameras. Move to `io_uring`
  if system call overhead shows up.
- **Errors:** `ENOSPC` stops writing data, writes the summary into the reserve, and from then on reports every
  message as dropped. Other I/O errors are recorded in `stats()` and the writer stops cleanly (DRK-ROB-05).

## 6. File format (D1: an own format, with MCAP export)

Everything is little-endian. Top-level records start at 8-byte offsets, and payloads inside uncompressed chunk data
are 8-byte aligned. Strings are a `u32` length followed by bytes.

### 6.1 Layout

```
"\x89DRK\r\n\x1a\n"  u32 version_major  u32 version_minor          ← 16-byte header
Record*                                                           ← Schema, Channel, Chunk, Metadata, Attachment, Padding
Summary record
Footer record
"\x89DRK\r\n\x1a\n"                                                ← closing magic
```

### 6.2 Top-level records

Every record starts with `u32 type | u32 crc32c(body) | u64 body_length` (16 B), then the body, padded to 8 bytes.
Readers skip types they don't know (DRK-FMT-02). A CRC of 0 means none was computed.

| Type | Body |
|---|---|
| `Schema` | `u16 id`, `name`, `encoding`, `bytes data` |
| `Channel` | `u16 id`, `u16 schema_id`, `topic`, `source`, `message_encoding`, `kv metadata` |
| `Chunk` | `u16 channel_id`, `u8 compression`, `u8 reserved`, `u32 record_count`, `u64 first_log_time`, `u64 last_log_time`, `u64 uncompressed_size`, then the data (compressed or not) |
| `Metadata` | `name`, `kv values` |
| `Attachment` | `u64 log_time`, `name`, `media_type`, `bytes data` |
| `Summary` | every Schema and Channel record again; a chunk index (`u64 offset, u16 channel, u64 first and last log_time, u32 count, u64 sizes` per chunk); statistics per channel (written, dropped, oversize, bytes); the offsets of Metadata and Attachment records |
| `Footer` | `u64 summary_offset`, `u64 summary_length` |
| `Padding` | ignored, used for alignment |

### 6.3 Message records (inside chunk data)

```
u64 log_time | u64 publish_time | u32 payload_size | u32 sequence | payload | pad to 8      ← 24 B + padding
```

`sequence` counts every write attempt on the channel, so a gap means a drop (DRK-REC-08, DRK-REC-12). It wraps after
2³² writes, which is 49 days at 1 kHz.

### 6.4 Invariants

- A channel's Schema and Channel records come before its first chunk.
- Within a channel, chunks don't overlap and are in `log_time` order. Within a chunk, records are in `log_time` order.
- Across channels, nothing about order is promised (D2).
- Each file can be read on its own (section 6.5).

### 6.5 Splitting into several files

When the size or duration limit is reached, the writer finishes the current pass, writes the summary and footer,
opens `<prefix>_<NNNN+1>.drake`, and writes every Schema and Channel record again. Chunks are never split across
files, so nothing is lost or duplicated at the boundary (DRK-REC-10).

### 6.6 MCAP export

`drake export --mcap` runs on the workstation and uses the official MCAP library. Each drake channel becomes an MCAP
channel (with `source` in its metadata), and each schema becomes an MCAP schema. The sequence number and both
timestamps map one to one.

## 7. Reader

```cpp
struct MessageView {
  const ChannelInfo* channel;
  Timestamp log_time, publish_time;
  std::uint32_t sequence;
  std::span<const std::byte> data;    // valid until the iterator moves on (it may point into a decompressed chunk)
};

struct Query {
  std::vector<std::string> topics;                   // empty = all
  std::vector<ChannelId> channels;                   // empty = all
  Timestamp start = Timestamp::min(), end = Timestamp::max();
};

class Reader {
public:
  [[nodiscard]] static auto open(const std::filesystem::path& file) -> std::expected<Reader, Error>;
  [[nodiscard]] auto schemas() const -> std::span<const SchemaInfo>;
  [[nodiscard]] auto channels() const -> std::span<const ChannelInfo>;
  [[nodiscard]] auto stats() const -> const RecordingStats&;
  [[nodiscard]] auto metadata() const -> ...;  auto attachments() const -> ...;
  [[nodiscard]] auto messages(Query query = {}) const -> MessageRange;   // input range in (log_time, channel_id) order
  [[nodiscard]] auto problems() const -> std::span<const Problem>;       // corrupt chunks skipped, truncation
};
```

- **Opening:**
  - `mmap` the file read-only and check the magic.
  - If the footer and summary are valid, take the index from the summary: about 1 ms for a 100 GB file
    (DRK-PERF-08).
  - Otherwise, build the index by hopping from one top-level header to the next. That reads only headers, about 1 MB
    of reads for a 10 GB file. Stop at the first truncated record (DRK-FMT-08). `drake recover` writes this index back
    as a summary.
- **Iterating:**
  - Keep one cursor per selected channel, holding that channel's chunk list.
  - Merge the cursors with a min-heap keyed on `(log_time, channel_id)`; the channel ID is the deterministic tie-break.
  - Chunks wholly outside `[start, end]` are skipped using the index. That gives seeking for free, at chunk
    granularity (DRK-READ-04).
- **Payloads:**
  - Uncompressed chunks give spans straight into the mapping, 8-byte aligned.
  - Compressed chunks are decompressed into aligned buffers owned by the cursor.
  - A small thread pool decompresses the next chunk of each cursor ahead of time (DRK-READ-06).
- **Corruption:** a chunk whose CRC doesn't match is skipped and reported in `problems()`, and the cursor moves to the
  channel's next chunk (DRK-ROB-02).
- **Recordings split over several files:** `Recording::open(directory or files)` merges the per-file readers in
  order. This is a thin layer added later.
- **Python** (DRK-READ-05): nanobind over `Reader`, returning `memoryview`/NumPy views of payloads.

A future player (playback) builds on `Reader::messages()`.

## 8. Real-time considerations

- **The write path:** no allocation, locks, system calls or page faults. Staging is allocated up front, locked with
  `grape::realtime::lockMemory`, and touched in advance. Cost is O(payload) for the `memcpy`; the rest is constant.
  Run RTSan on `write`, `reserve` and `commit` in CI (DRK-VER-06).
- **Avoid false sharing:** each channel's producer-owned and writer-owned fields sit on separate cache lines
  (`alignas(std::hardware_destructive_interference_size)`).
- **Interference recording causes for RT cores** (shared L3 cache, memory bandwidth, interrupts) can't be removed in
  code. It is limited through deployment settings (DRK-RT-03) and measured with the jitter test (DRK-VER-05). Copying
  a 3 MB raw frame takes about 0.5 ms, and should happen on a camera thread, not an RT core.

## 9. Code layout

```
modules/experimental/drake/
  include/grape/drake/   types.h  writer.h  channel.h  reader.h
  src/                   format.h (record layouts shared by writer and reader)  staging.h  writer.cpp
                         file_sink.cpp (pwritev, fallocate, sync)  reader.cpp  crc32c.cpp  lz4_codec.cpp
  apps/                  drake_info.cpp  drake_cat.cpp  drake_recover.cpp  drake_bench.cpp  drake_export_mcap.cpp
  tests/                 round trip, golden files (#embed), staging stress tests, fuzzing, crash tests
  docs/FORMAT.md         the byte-level format specification (DRK-FMT-11)
```

`format.h` holds the shared core: plain structs and encode/decode functions. The writer and reader depend on it, not
on each other. CRC32C uses the ARMv8 `crc32c` instructions on aarch64 and SSE4.2 on x86-64, with a portable fallback.

## 10. C++26 features used

drake must build with GCC and Clang, so it only uses features that work on all three of grape's toolchains: GCC 16
with libstdc++, Clang 23 with libstdc++, and Clang 23 with libc++. Each feature below was checked on all three.

- **`#embed`:** golden test files.
- **Structured-binding packs** (`auto& [... fields] = value`), through serdes. A typed `TypedChannel<T>` serialises
  `T` with serdes and takes its schema from serdes's compile-time schema generation (`docs/schema.md`), which needs no
  reflection. It sits on top of the core, which deals only in bytes.
- **Also used** (from earlier standards): `std::expected` throughout, `std::span` for every byte buffer,
  `std::jthread` with `std::stop_token` for the writer thread, `std::hardware_destructive_interference_size` for
  cache-line separation, and ranges for `MessageRange`.

**Not used yet**, and what to use instead:

| Feature | Status, 2026-12 | Instead |
|---|---|---|
| Contracts (`pre`, `post`, `contract_assert`) | GCC 16 implements them (`__cpp_contracts = 202502`), but the default `enforce` semantic needs `-lstdc++exp` for its violation handler. Clang 23 doesn't parse them | `assert` for preconditions and invariants, matching grape's real-time queues, and `grape::panic` for fatal errors |
| `std::inplace_vector` | In libstdc++, missing from libc++ | Buffer pools are a `std::vector` (or `std::array`) sized when the channel is created. Allocation is allowed then, because `addChannel` isn't on the real-time path; nothing is allocated afterwards |
| Static reflection | GCC 16 with `-freflection` only | Names come from the compiler's function name (serdes `docs/schema.md`, section 6) |

Move to contracts once Clang supports them, by replacing `assert`s with `pre`, `post` and `contract_assert`.

## 11. Alternatives considered

| Alternative | Why not |
|---|---|
| One staging ring shared by all producers (the README sketch) | A producer pre-empted after reserving space blocks everything reserved after it, and one busy channel can cause drops on all the others |
| Global time order on disk, merged in the writer | Slow or stalled sources hold back every other source, memory grows, and the Pi does work the workstation could do |
| Writing MCAP directly | A 31 B header per message including the channel ID, no payload alignment, and you don't control padding for `O_DIRECT`. Export gives the same tool support |
| An index entry per message | 16 B per message, stored uncompressed. For messages of a few tens of bytes, that is comparable to the payload itself, and seeking at chunk granularity is enough |
| `O_DIRECT` or `io_uring` from the start | More complexity before there's evidence it's needed. The layout keeps the option open |
| Channels with many producers | Contention or locks on the real-time path. Use one channel per producer, or serialise in the IPC layer |

## 12. Milestones

1. **Characterise the Pi:** `fio` on the target drive (sustained writes after the cache fills, Gen 2 against Gen 3,
   temperature over 30 minutes, latency spikes). Settles D3. About 1 day.
2. **Core:** `format.h`, `FORMAT.md`, a writer that uses a mutex in place of lock-free staging, the reader (scan and
   summary), `drake info`, and golden files.
3. **Staging:** lock-free staging per channel, RT API, `drake bench`, stress tests under TSan, RTSan.
4. **Pi:** durability policy, splitting into several files, running out of disk, the 4 h soak test, the jitter test.
5. **Tools:** `cat`, `recover`, `export --mcap`, Python bindings, fuzzing, power-cut tests.
