# Choosing a serialisation scheme

For POD types and data structures based on them, the following may be the simplest way to serialise and deserialise; just remap the data as a stream of characters:

```c++
struct MyCustomObject {/* fields */};

auto out = grape::serdes::OutStream<256>{};
auto ser = grape::serdes::Serialiser(out);
ser.pack(MyCustomObject{});

auto in = grape::serdes::InStream(out.data());
auto des = grape::serdes::Deserialiser(in);
auto obj = MyCustomObject{};
des.unpack(obj);
```

This is not portable across architectures and compilers due to potential differences in memory alignment (padding), endianness, etc. It is also not suitable for complex structures containing pointers or dynamic memory (eg: `std::vector`). Therefore, we want a scheme built on top of a _specification_ defining rules for encoding and decoding data-types. Interoperability is a side-effect of such specification; if it is simple and well documented, its easy to implement encoders and decoders in any programming language.

The requirements stated in the [README](../../README.md) narrowed down third-party options to the following:

- [FlexBuffers](https://flatbuffers.dev/flexbuffers.html) (Schemaless extension to FlatBuffers)
- [MessagePack](https://msgpack.org/)
- [FastCDR](https://github.com/eProsima/Fast-CDR)
- [zenoh::Bytes](https://zenoh-cpp.readthedocs.io/en/latest/serialization_deserialization.html)

The main advantage With `zenoh::Bytes` is convenience, as it comes with Zenoh IPC. However, Zettascale advises against using it in performance-critical use-cases (as of Oct 2024). Also, we would like something that is standalone, as serialisation is used not just with IPC. Therefore it was eliminated as an option.

## Benchmarks

[bench.cpp](./bench.cpp) compares them, along with [zpp_bits](https://github.com/eyalz800/zpp_bits), and the schema-based [FlatBuffers](https://flatbuffers.dev) and [Protobuf](https://protobuf.dev), on

- `Pose`: a timestamp and 7 `double`s in nested structs
- `Person`: 2 short strings, an integer and a vector of 3 `float`s
- `Cloud`: a vector of 10,000 `float`s

Median CPU time as gcc 16 / clang 23, on ARM64 (Apple M1 Pro, Linux):

| | Pose pack (ns) | unpack (ns) | bytes | Person pack (ns) | unpack (ns) | bytes | Cloud pack (µs) | unpack (µs) |
|---|---|---|---|---|---|---|---|---|
| grape | 0.8 / 0.8 | 0.8 / 0.7 | 64 | 6.7 / 6.9 | 7.6 / 7.3 | 68 | 0.86 / 0.81 | 0.83 / 0.52 |
| zpp_bits | 1.4 / 0.8 | 0.8 / 0.8 | 64 | 5.6 / 5.9 | 7.3 / 7.9 | 56 | 0.88 / 0.81 | 0.83 / 0.87 |
| FastCDR | 5.7 / 7.2 | 4.1 / 5.1 | 64 | 18 / 20 | 15 / 21 | 58 | 0.86 / 0.85 | 0.85 / 0.85 |
| CDR | 39 / 31 | 36 / 25 | 64 | 53 / 34 | 34 / 59 | 64 | 0.86 / 0.89 | 0.86 / 0.84 |
| MessagePack | 16 / 19 | 175 / 143 | 71 | 25 / 18 | 180 / 152 | 48 | 22 / 23 | 108 / 72 |
| FlatBuffers | 36 / 38 | 15 / 13 | 96 | 39 / 44 | 20 / 24 | 96 | 0.54 / 0.55 | 0.54 / 0.55 |
| FlexBuffers | 76 / 112 | 16 / 22 | 83 | 85 / 116 | 23 / 25 | 60 | 22 / 46 | 16 / 23 |
| Protobuf | 52 / 48 | 95 / 93 | 72 | 89 / 87 | 152 / 151 | 48 | 0.86 / 0.86 | 0.86 / 0.89 |

- CDR is the standard encoding in DDS and ROS 2. FastCDR is the same without alignment padding. Both are from the FastCDR library.
- Data is unpacked into an existing object. Creating strings and vectors costs an allocation each.
- FlatBuffers and FlexBuffers can also read fields in place, without unpacking. This isn't measured.
- Protobuf uses its generated classes. Copying to and from native structs isn't measured.
- `Cloud` times below 1 µs are the cost of a `memcpy`, which itself measured between 0.5 and 0.9 µs. Differences between them aren't significant.

Scheme          | C++/Python interop | API simplicity | Documentation
----------------|--------------------|----------------|---------------
Grape (custom)  | ===                | ====           | ====
FastCDR/FastCDR | -                  | ====           | =
FastCDR/CDR     | =                  | ====           | ==
Messagepack     | ====               | ===            | ====
Flexbuffers     | ====               | ==             | ===

- grape and zpp_bits are the fastest, as they copy structs without padding as a block. FastCDR is next. All three simply pack bytes.
- CDR is slower, but its specification is straightforward and well documented (see chapter 10 of the [DDS interoperability wire protocol](https://www.omg.org/spec/DDSI-RTPS/)).
- MessagePack wins on interoperability, extensible API, documentation and size of small messages. It encodes each number separately, so large arrays are slow.
- FlexBuffers decodes small messages quickly, but encodes slowly.
- FlatBuffers and Protobuf let message definitions evolve. grape doesn't, and assumes that both ends have the same endianness.

## How to run the benchmarks

This is a standalone project, not part of the GRAPE build. It downloads the libraries, except Protobuf, which must be installed.

```bash
cmake -S modules/common/serdes/docs/benchmarking -B build/serdes_comparison
cmake --build build/serdes_comparison --target bench
build/serdes_comparison/bench
```
