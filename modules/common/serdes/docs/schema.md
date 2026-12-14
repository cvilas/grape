# serdes schema format, version 1 (draft)

Status: draft, 2026-12-14.

## 1. Purpose

serdes packs values with no tags and no field names (see the [README](../README.md)). That keeps it fast and small,
but bytes can only be decoded by code that has the C++ type compiled in. A **schema** is a compact, binary
description of a type's wire layout. It is generated at compile time from the C++ type, with no IDL. A schema lets:

- tools with no access to the C++ source decode values: Python, `drake cat`, plotting, MCAP export
- recordings stay decodable after the type changes, because drake stores the schema alongside the data
- serdes check types when deserialising, using a hash of the schema (the README's roadmap item, section 9)

This document specifies:
- the existing serdes wire format, which no document has described until now (section 3)
- the schema model and its encoding (sections 4–5)
- names and identity hashes (sections 6–7)
- how C++ types map to schemas (section 8)
- decoding with a schema (section 10)

**Non-goals for v1:** schema evolution (compatible changes to a type), compatibility with other schema languages, and
recursive types. serdes can't express recursive types anyway, because it has no pointers or optionals.

## 2. Conventions

- All integers are little-endian. serdes already requires a little-endian host (`static_assert` in `concepts.h`).
- `u8`, `u32`, `u64`, `i64` are fixed-width integers. `f32` and `f64` are IEEE 754 binary32 and binary64.
- `str` means `u64 length` followed by that many bytes, the same as a serdes `std::string`.
- **must**, **should** and **may** carry their usual specification meaning.

## 3. The serdes wire format (v1, as implemented)

A value is encoded by these rules, applied recursively. There is no padding, alignment, framing or tagging.

| C++ type | Bytes |
|---|---|
| `bool` | 1 byte: `0x00` or `0x01` |
| Other integers (`char`, `int8_t` … `uint64_t`) | `sizeof(T)` bytes, two's complement |
| `float`, `double` | 4 or 8 bytes, IEEE 754 |
| `enum` | the underlying type's encoding |
| `std::chrono::duration<Rep, Period>` | `count()`, encoded as `Rep` |
| `std::chrono::time_point<Clock, Duration>` | `time_since_epoch()`, encoded as `Duration` |
| `std::string` | `u64 size`, then `size` bytes (no terminator, encoding not checked) |
| `std::vector<T>`, with `T` an integer or floating-point type | `u64 count`, then `count` elements |
| `std::array<T, N>`, or `T[N]` as an aggregate member | `N` elements, no count |
| `std::variant<Ts...>` | `u64 index`, then the active alternative |
| Aggregate (public members, no bases with members) | its members in declaration order |

`std::size_t` is 8 bytes (asserted in `concepts.h`), so every size, count and variant index is a `u64`.

## 4. Schema model

A schema is a tree of **nodes**. Each node is identified by a `u8` kind.

| Kind | Value | Parameters | Wire (section 3) |
|---|---|---|---|
| `BOOL` | `0x01` | – | 1 byte |
| `CHAR` | `0x02` | – | 1 byte, intended as text |
| `I8`, `U8` | `0x03`, `0x04` | – | 1 byte |
| `I16`, `U16` | `0x05`, `0x06` | – | 2 bytes |
| `I32`, `U32` | `0x07`, `0x08` | – | 4 bytes |
| `I64`, `U64` | `0x09`, `0x0A` | – | 8 bytes |
| `F32`, `F64` | `0x0B`, `0x0C` | – | 4 or 8 bytes |
| `STRING` | `0x20` | – | `u64 size` + bytes |
| `VECTOR` | `0x21` | element node | `u64 count` + elements |
| `ARRAY` | `0x22` | `u64 N`, element node | `N` elements |
| `VARIANT` | `0x23` | `u32 n`, `n` alternative nodes | `u64 index` + alternative |
| `STRUCT` | `0x24` | `str name`, `u32 n`, `n` × (`str field_name`, node) | fields in order |
| `ENUM` | `0x25` | `str name`, underlying integer node, `u32 n`, `n` × (`str name`, `i64 value`) | underlying type |
| `DURATION` | `0x26` | `Rep` node (integer or float), `i64 num`, `i64 den` | `Rep` |
| `TIME_POINT` | `0x27` | `str clock`, `DURATION` node | the duration |

Kind values not listed are reserved:
- `0x0D`–`0x1F` for future primitive types, for example `f16`
- `0x28`–`0x7F` for future composite kinds, for example `OPTIONAL` and `MAP`
- `0x80`–`0xFF` for private extensions

Notes:
- `VECTOR`'s element may be any node in the schema, although serdes v1 only writes vectors of integers and floats.
  Decoders must accept any element type, so the schema format doesn't have to change when serdes grows.
- `num/den` is the duration's `Period`, which `std::ratio` always keeps in lowest terms. Seconds are `1/1`,
  nanoseconds `1/1000000000`.
- An enumerator's `i64 value` is the value cast to `int64_t`, so a `u64` underlying type is stored as its bit
  pattern.
- `ENUM`, `DURATION` and `TIME_POINT` have the same wire bytes as the node they wrap. They exist so decoders can show
  meaning (names, units, epoch), and so the hashes distinguish them (section 14, Q3).

## 5. Schema encoding

```
schema := u8 version (= 1) node
node   := u8 kind parameters          (parameters as in section 4, in the order listed, each node encoded recursively)
```

The encoding is a **pre-order** walk of the tree, with no lengths or offsets between nodes. A decoder parses it with
one recursive pass. A schema with trailing bytes, an unknown kind, or a version the decoder doesn't support must be
rejected.

## 6. Names

### 6.1 Requirements

- **N1.** Names must be generated automatically from the C++ type, with GCC and Clang, today. Neither compiler is
  required to support static reflection.
- **N2.** No macros. Users don't annotate their types. Overriding a name is optional, and done with an ordinary
  template specialisation.
- **N3.** Every way of obtaining a name must produce the same bytes for the same type, so `schema_hash` doesn't
  depend on the compiler, the standard library, or whether reflection is available.

Every name field (`STRUCT` name, field name, `ENUM` name and enumerator names, `TIME_POINT` clock) may still be empty
in an encoded schema. An empty name means "unknown", and decoders show the field's position instead, for example
`[0]`. A generator that follows this section only produces empty names for enumerators outside the scanned range
(6.3).

### 6.2 Sources, in order of precedence

1. **An explicit specialisation.** Optional, for overriding or completing a name:
   ```cpp
   template <> struct grape::serdes::TypeName<Pose>     { static constexpr std::string_view value = "robot::Pose"; };
   template <> struct grape::serdes::ClockName<MyClock> { static constexpr std::string_view value = "robot::MyClock"; };
   template <> struct grape::serdes::EnumRange<Flags>   { static constexpr std::int64_t min = 0, max = 4096; };
   ```
   grape specialises `ClockName` for `std::chrono::system_clock`, `std::chrono::steady_clock` and grape's own clocks.
2. **Static reflection**, when `__cpp_impl_reflection` is defined. It uses the same rules as source 3 (6.3), applied
   to `identifier_of`, `enumerators_of`, and the type's enclosing namespaces. In particular, it keeps only the first
   declared enumerator for each value, and skips namespaces that 6.3 removes.
3. **The compiler's function name.** This is the `__PRETTY_FUNCTION__` string of a `consteval` function template
   instantiated with the thing to be named. GCC and Clang both provide it, and it can be read at compile time.

Sources 2 and 3 must give identical results (see 6.4). Source 3 works everywhere, so it is the reference behaviour.

### 6.3 Rules for the function-name source

The string has the form `... [with auto P = <argument>; ...]` (GCC) or `... [P = <argument>]` (Clang). `<argument>`
is the text after `P = `, up to the next `;` or `]`.

**Field names.**
- The pointer comes from a stand-in object that is never constructed:
  `template <class T> union Storage { char none; T value; constexpr Storage() : none{} {} constexpr ~Storage() {} };`
  plus a `constexpr Storage<T>` variable.
- Field `I` of `T` is the `I`-th element of a structured-binding pack over its `value`.
- `template <auto P>` is instantiated with that field's address, and the field name is the identifier at the end of
  `<argument>`: the text after the last `.`, `:`, `>`, `&`, space or `(`, after removing trailing `)` and spaces.
- A declared-but-undefined `extern` object must not be used instead. Clang rejects it for types without linkage,
  such as types in anonymous namespaces.

**Enumerator names.**
- `template <auto V>` is instantiated with each value `V` of the enum in `[EnumRange<E>::min, EnumRange<E>::max]`.
  The default range is `[-128, 255]`, clipped to what the underlying type can hold.
- Each value is first checked with
  `requires { typename std::integral_constant<E, static_cast<E>(V)>; }`, and skipped if that fails. Without the
  check, Clang rejects the scan of any unscoped enum that has no fixed underlying type: casting a value outside such
  an enum's valid range (the smallest bit-field that holds its enumerators, `0..1` for `enum { Zero, One }`) isn't a
  constant expression. GCC accepts the cast either way.
- When `<argument>` starts with `(`, a digit or `-`, the value has no enumerator: compilers print a cast or a number.
  Otherwise, the enumerator name is the identifier at the end, as for fields.
- The schema lists **one enumerator per distinct value, in ascending value order**. Values outside the range get no
  name, and decoders show them as numbers.
- When several enumerators share a value (aliases), GCC and Clang both print the **first declared** one, so that is
  the name recorded. With `enum class Level { Low = -1, Normal = 0, Default = 0, High = 1, Max = 1 }` the schema
  lists `-1 = Low`, `0 = Normal`, `1 = High`.

**Type names** (`STRUCT` and `ENUM` names, and `TIME_POINT` clocks without a `ClockName`).
- Take `<argument>` from `template <class T>`, then normalise it:
  1. Remove the template argument list: everything from the first `<` onwards. `robot::Wrapper<std::array<int, 3>>`
     becomes `robot::Wrapper`. How compilers and standard libraries spell template arguments varies: GCC writes
     `> >` and Clang `>>`, libc++ adds `std::__1::`, and default arguments may or may not be shown. Different
     specialisations still get different `schema_hash` values through their field types. Use `TypeName` when the full
     name matters.
  2. Remove anonymous-namespace components: GCC writes `{anonymous}::`, Clang `(anonymous namespace)::`.
  3. Remove namespace components that are reserved identifiers: those starting with `__`, or with `_` followed by
     an uppercase letter. GCC prints inline namespaces and Clang doesn't, so GCC writes
     `std::chrono::_V2::system_clock` and `std::__cxx11::basic_string` where Clang writes `std::chrono::system_clock`
     and `std::basic_string`. The standard libraries' inline and internal namespaces (`_V2`, `__cxx11`, `__1`) all
     use reserved identifiers, so this removes them.
- What remains is `ns1::ns2::Name`, for example `robot::Sample`.
- **Types in user-defined inline namespaces need a `TypeName` specialisation.** GCC prints `lib::v1::Imu` and Clang
  prints `lib::Imu`, and nothing in the text shows that `v1` is inline, so no rule can make them agree. grape's own
  code has no inline namespaces; the only ones are in bundled third-party example code.

### 6.4 Verification

- serdes's tests must check golden names (fields, enumerators and types, including a template, a type in an
  anonymous namespace, and an enum with gaps in its values) on every supported combination of compiler and standard
  library. A change in a compiler's function-name format then fails the build, rather than silently changing hashes.
- Where reflection is available, the tests must also check that sources 2 and 3 produce byte-identical schemas.
- A prototype of source 3 was checked on GCC 16 with libstdc++ (and `-freflection`), Clang 23 with libstdc++, and
  Clang 23 with libc++.
  - All three gave identical field names, enumerators (including an enum with gaps, a signed enum, aliases, and an
    unscoped enum without a fixed underlying type) and normalised type names.
  - On GCC, `enumerators_of` reduced to the first declared name per value matched the scan.
  - The only differences found were the inline-namespace case above, and `std::string`, which prints as
    `std::basic_string<char>` with libstdc++ and `std::string` with libc++. The second doesn't matter, because strings
    are recorded with the `STRING` kind, not a type name.

### 6.5 Limits

- `__PRETTY_FUNCTION__`'s format isn't standardised. 6.4 detects changes, it doesn't prevent them.
- Bit-fields have no address, so they can't be named by source 3. serdes doesn't support them in practice anyway.
- Scanning an enum's range costs one template instantiation per value (384 by default).
- Types in user-defined inline namespaces need `TypeName` (6.3). So do template types marked
  `[[clang::preferred_name]]`, which Clang prints under the preferred name, the way libc++ prints `std::string`.

## 7. Identity

Two 64-bit hashes are defined, both using **FNV-1a 64**: offset basis `0xcbf29ce484222325`, prime `0x100000001b3`.

| Hash | Computed over | Depends on | Used for |
|---|---|---|---|
| `structure_hash` | the schema encoded with **every name empty and every enumerator list empty** (`n = 0`) | the wire layout and the kinds only | type checks in serdes (section 9). Gives the same result on every compiler, with or without reflection |
| `schema_hash` | the full schema encoding | layout and names | schema identity in drake. Two types laid out the same but with different names (`Position{x,y,z}` and `Velocity{vx,vy,vz}`) differ here but not in `structure_hash` |

FNV-1a is simple to compute in a `consteval` function. It isn't cryptographic: the hashes catch mistakes and won't
resist deliberate collisions. With a few thousand types, the chance of an accidental collision is about n²/2⁶⁵, so
negligible.

## 8. Mapping C++ types to schemas

| C++ type | Node |
|---|---|
| `bool` | `BOOL` |
| `char`, `char8_t` | `CHAR` |
| `signed char`, `int8_t` / `unsigned char`, `uint8_t` | `I8` / `U8` |
| `char16_t` | `U16` |
| `char32_t`, `wchar_t` (4 bytes on Linux) | `U32` |
| Other integer types | `I` or `U` followed by `8 × sizeof(T)`, so `long` and `long long` both map to `I64` |
| `float`, `double` | `F32`, `F64` |
| `long double` | rejected (its size differs between platforms) |
| `enum` (including `std::byte`) | `ENUM` with its underlying type |
| `std::chrono::duration<R, P>` | `DURATION(R, P::num, P::den)` |
| `std::chrono::time_point<C, D>` | `TIME_POINT(ClockName<C>, D)` |
| `std::string` | `STRING` |
| `std::vector<T>` | `VECTOR(T)` |
| `std::array<T, N>`, `T[N]` | `ARRAY(N, T)` |
| `std::variant<Ts...>` | `VARIANT(Ts...)` |
| Aggregate that serdes can serialise | `STRUCT` with its fields in declaration order |
| Anything serdes can't serialise | a compile-time error, with the same constraints as serdes |

**Generating the encoding:**
- The encoding is produced at compile time as a `std::array<std::byte, N>`, in two `consteval` passes: one to work
  out the size, one to fill the bytes.
- Field types are found without constructing a `T`: a function deduces a list of types from a structured-binding pack
  over `std::declval<T&>()`, and is called only in an unevaluated context. This works on both compilers today.
- Names follow section 6, so generation works on GCC and Clang without reflection.

The generated encoding is canonical: the same type and the same names always produce the same bytes.

**Proposed API:**

```cpp
namespace grape::serdes {
template <typename T> inline constexpr auto schema          = /* std::array<std::byte, N>, full schema */;
template <typename T> inline constexpr auto structure       = /* std::array<std::byte, M>, names omitted */;
template <typename T> inline constexpr std::uint64_t schema_hash    = fnv1a64(schema<T>);
template <typename T> inline constexpr std::uint64_t structure_hash = fnv1a64(structure<T>);
}
```

## 9. Type-checked streams (optional)

`Serialiser::packTagged(value)` writes `u64 structure_hash<T>` before the value. `Deserialiser::unpackTagged(value)`
reads the hash, compares it with `structure_hash<T>`, and on a mismatch returns `false` without consuming anything.

The cost is 8 bytes per value and one comparison. This catches decoding into the wrong layout. It doesn't catch
decoding into a different type with the same layout, such as `Position` read as `Velocity`. If both ends get names
from the same source, they can compare `schema_hash` instead.

Inside drake, tagging isn't needed: each channel's schema already identifies the type of all its messages.

## 10. Decoding with a schema

A generic decoder parses the schema once, then walks the tree for each value, following section 3. Untrusted input
must be bounded:

- Reject schemas nested deeper than 64 levels.
- Before allocating for a `VECTOR` or `STRING`, check `count × minimum element size ≤ remaining bytes`. The minimum
  size is 8 for `STRING`, `VECTOR` and `VARIANT`, `N ×` the element's minimum for `ARRAY`, and the sum of the fields
  for `STRUCT`.
- Reject a `VARIANT` index that is out of range.
- Reject leftover bytes after the value, when the payload is known to hold exactly one value (as in a drake message).

Decoders should present the result as nested maps and lists, using field names where they are known, enumerator
names where they are known, and raw numbers for durations and time points along with their unit and clock.

A reference encoder and decoder in Python, about 150 lines, was checked against bytes written by serdes (GCC 16)
for every kind in section 4.

## 11. Text form (informative)

For people (`drake info`, error messages). It is not used for hashing.

```
struct PoseStamped {
  timestamp: time_point<std::chrono::system_clock, duration<i64, 1/1000000000>>
  position: struct Position {
    x: f64
    y: f64
    z: f64
  }
  orientation: struct Quaternion { ... }
}
```

Unknown names are shown as `?` for types and `[i]` for fields.

## 12. Worked example

These are the types from `examples/advanced_example.cpp`. `grape::WallClock::TimePoint` is
`time_point<system_clock, duration<int64_t, nano>>`.

```cpp
struct Position    { double x, y, z; };
struct Quaternion  { double x, y, z, w; };
struct PoseStamped { grape::WallClock::TimePoint timestamp; Position position; Quaternion orientation; };
```

The schema is 243 bytes. It is shown below with a comment after each piece; the hex is continuous in the actual
encoding.

```
01                                            version 1
24 0b00000000000000 "PoseStamped" 03000000    STRUCT, name, 3 fields
  0900000000000000 "timestamp"                field name
    27 1900000000000000 "std::chrono::system_clock"           TIME_POINT, clock
      26 09 0100000000000000 00ca9a3b00000000                 DURATION, I64, 1/1000000000
  0800000000000000 "position"
    24 0800000000000000 "Position" 03000000                   STRUCT, 3 fields
      0100000000000000 "x" 0c   0100000000000000 "y" 0c   0100000000000000 "z" 0c
  0b00000000000000 "orientation"
    24 0a00000000000000 "Quaternion" 04000000                 STRUCT, 4 fields
      ... "x" 0c  "y" 0c  "z" 0c  "w" 0c
```

```
schema_hash    = 0x2bc9742f85c5c7d7   (243 bytes)
structure_hash = 0xea4bf8ef2d3e5ae0   (154 bytes, every name empty)
```

Decoding the 64-byte payload that serdes writes for
`{1765700000123456789 ns, {0.01, 2, 10}, {0.01, 0.03, 0.1, 1}}` gives:

```json
{"timestamp": 1765700000123456789, "position": {"x": 0.01, "y": 2.0, "z": 10.0},
 "orientation": {"x": 0.01, "y": 0.03, "z": 0.1, "w": 1.0}}
```

## 13. Issues found in serdes while writing this (both now fixed)

1. **`bool` is written as 2 bytes, always `01 01`, so the value is lost.**
   - The cause: `pack(const T&)` builds `std::span<const T>{ &value, 1U }`. C++26 gave `std::span<const T>` an
     `initializer_list` constructor (P2447). For `T = bool`, the pointer converts to `bool`, so the braces create a
     two-element span `{true, true}`.
   - `unpack` reads 1 byte, so every field after a `bool` is misread.
   - It depends on the standard library. libstdc++ implements the new constructor: GCC 16 compiles the code
     silently, and both compilers reject it with `-Werror` (narrowing). libc++ doesn't implement it yet, so Clang
     with libc++ was unaffected.
   - `std::array<bool, N>` was affected the same way.
   - Fixed by constructing every `std::span` in `serdes.h` with parentheses, with a regression test (`Serialise bool`)
     that round-trips `false`, `true`, a struct with a field after a `bool`, and `std::array<bool, 3>`. Commit
     `5f07de6` on branch `fix/serdes/bool_span`.
2. **`examples/deserialize_example.py` read string and vector lengths as `u32`, but serdes writes `u64`**
   (`size_t`), so `State` decoded as garbage. Fixed to read `u64`, in the same commit. Once schemas exist, a generic decoder can replace
   that example.

## 14. Open questions

- **Q1. String lengths in the schema are `u64`,** consistent with serdes but costing 8 bytes per name. `u16` would
  roughly halve schema size. Schemas are stored once per channel, so I'd keep `u64`.
- **Q2. A nested type used several times is repeated** (for example `Position` appearing twice). Add a table of types
  only if schemas become large.
- **Q3. Should `ENUM`, `DURATION` and `TIME_POINT` count in `structure_hash`?** At the moment, changing `int64_t t`
  to `nanoseconds t` changes `structure_hash` even though the bytes are the same. This is deliberate, because the
  meaning changed, but it makes the type check stricter than layout alone requires.
- **Q4. Decoding `BOOL`:** reject values other than 0 and 1, or treat any non-zero value as `true`? The draft leaves
  it lenient.
- **Q5. Future kinds:** `OPTIONAL`, `MAP`, and vectors of structs, as serdes grows. These would increase the schema
  version byte, and decoders reject versions they don't know.
- **Q6. Type names lose information when normalised (6.3).** Anonymous-namespace types in different files can
  share a name, and every specialisation of a template shares the template's name. `schema_hash` still tells
  them apart whenever their fields differ. Accept that, or require `TypeName` for such types when they are
  recorded?
- **Q7. Enumerator aliases. Resolved:** GCC and Clang both print the first declared enumerator, and reflection is
  reduced to the same choice (6.3).
