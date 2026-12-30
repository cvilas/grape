//=================================================================================================
// Copyright (C) 2024 GRAPE Contributors
//=================================================================================================

#include <array>
#include <concepts>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

#include <benchmark/benchmark.h>
#include <fastcdr/Cdr.h>
#include <fastcdr/FastBuffer.h>
#include <fastcdr/FastCdr.h>
#include <flatbuffers/flexbuffers.h>
#include <msgpack.hpp>
#include <zpp_bits.h>

#include "bench.pb.h"
#include "bench_generated.h"
#include "grape/serdes/serdes.h"
#include "grape/serdes/stream.h"

namespace {

//-------------------------------------------------------------------------------------------------
// Data structures

struct Position {
  double x{};
  double y{};
  double z{};
  auto operator==(const Position&) const -> bool = default;
  MSGPACK_DEFINE(x, y, z)
};

struct Quaternion {
  double x{};
  double y{};
  double z{};
  double w{};
  auto operator==(const Quaternion&) const -> bool = default;
  MSGPACK_DEFINE(x, y, z, w)
};

struct Pose {
  std::int64_t nanoseconds{};
  Position position;
  Quaternion orientation;
  auto operator==(const Pose&) const -> bool = default;
  MSGPACK_DEFINE(nanoseconds, position, orientation)
};

struct Person {
  std::string name;
  std::int32_t id{};
  std::string email;
  std::vector<float> scores;
  auto operator==(const Person&) const -> bool = default;
  MSGPACK_DEFINE(name, id, email, scores)
};

struct Cloud {
  std::vector<float> points;
  auto operator==(const Cloud&) const -> bool = default;
  MSGPACK_DEFINE(points)
};

const auto POSE = Pose{ .nanoseconds = 123456789,
                        .position = { .x = 1.5, .y = 2.5, .z = 3.5 },
                        .orientation = { .x = 0.1, .y = 0.2, .z = 0.3, .w = 0.9 } };
const auto PERSON = Person{ .name = "John Doe",
                            .id = 25,
                            .email = "john.doe@example.com",
                            .scores = { 2.1F, 3.2F, 4.5F } };
const auto CLOUD = Cloud{ .points = std::vector<float>(10'000, 1.1F) };

constexpr auto BUFFER_SIZE = 1UZ << 17U;

// Calls func with the fields of a struct, for libraries that need them listed
template <typename T>
void visit(T& value, auto&& func) {
  auto& [... fields] = value;
  if constexpr (std::same_as<std::remove_const_t<T>, Pose>) {
    auto& [t, p, q] = value;
    func(t, p.x, p.y, p.z, q.x, q.y, q.z, q.w);
  } else {
    func(fields...);
  }
}

//-------------------------------------------------------------------------------------------------
// Every library packs into a buffer that it owns, and unpacks into an existing object

struct Grape {
  grape::serdes::OutStream<BUFFER_SIZE> out;

  auto pack(const auto& value) -> bool {
    out.reset();
    return grape::serdes::Serialiser(out).pack(value);
  }
  auto unpack(auto& value) -> bool {
    auto in = grape::serdes::InStream(out.data());
    return grape::serdes::Deserialiser(in).unpack(value);
  }
  [[nodiscard]] auto size() const -> std::size_t {
    return out.size();
  }
};

struct ZppBits {
  std::array<std::byte, BUFFER_SIZE> buffer{};
  std::size_t length{};

  auto pack(const auto& value) -> bool {
    auto out = zpp::bits::out(buffer);
    const auto result = out(value);
    length = out.position();
    return zpp::bits::success(result);
  }
  auto unpack(auto& value) -> bool {
    auto in = zpp::bits::in(std::span<const std::byte>(buffer).first(length));
    return zpp::bits::success(in(value));
  }
  [[nodiscard]] auto size() const -> std::size_t {
    return length;
  }
};

// Cdr is the standard encoding used by DDS and ROS 2. FastCdr leaves out its alignment padding.
template <typename Codec>
struct FastCdrLibrary {
  std::array<char, BUFFER_SIZE> data{};
  eprosima::fastcdr::FastBuffer buffer{ data.data(), data.size() };
  std::size_t length{};

  auto codec() -> Codec {
    if constexpr (std::same_as<Codec, eprosima::fastcdr::Cdr>) {
      return Codec(buffer, Codec::DEFAULT_ENDIAN, eprosima::fastcdr::CdrVersion::XCDRv1);
    } else {
      return Codec(buffer);
    }
  }
  auto pack(const auto& value) -> bool {
    auto cdr = codec();
    visit(value, [&cdr](const auto&... fields) { ((cdr << fields), ...); });
    length = cdr.get_serialized_data_length();
    return true;
  }
  auto unpack(auto& value) -> bool {
    auto cdr = codec();
    visit(value, [&cdr](auto&... fields) { ((cdr >> fields), ...); });
    return true;
  }
  [[nodiscard]] auto size() const -> std::size_t {
    return length;
  }
};

struct MessagePack {
  msgpack::sbuffer buffer{ BUFFER_SIZE };

  auto pack(const auto& value) -> bool {
    buffer.clear();
    msgpack::pack(buffer, value);
    return true;
  }
  auto unpack(auto& value) -> bool {
    msgpack::unpack(buffer.data(), buffer.size()).get().convert(value);
    return true;
  }
  [[nodiscard]] auto size() const -> std::size_t {
    return buffer.size();
  }
};

struct FlatBuffers {
  flatbuffers::FlatBufferBuilder builder{ BUFFER_SIZE };

  auto build(const Pose& value) {
    const auto& [t, p, q] = value;
    return flat::CreatePose(builder, t, p.x, p.y, p.z, q.x, q.y, q.z, q.w);
  }
  auto build(const Person& value) {
    const auto name = builder.CreateString(value.name);
    const auto email = builder.CreateString(value.email);
    const auto scores = builder.CreateVector(value.scores);
    return flat::CreatePerson(builder, name, value.id, email, scores);
  }
  auto build(const Cloud& value) {
    return flat::CreateCloud(builder, builder.CreateVector(value.points));
  }
  static void copy(const flat::Pose& from, Pose& to) {
    to = { .nanoseconds = from.nanoseconds(),
           .position = { .x = from.px(), .y = from.py(), .z = from.pz() },
           .orientation = { .x = from.qx(), .y = from.qy(), .z = from.qz(), .w = from.qw() } };
  }
  static void copy(const flat::Person& from, Person& to) {
    to.name.assign(from.name()->c_str(), from.name()->size());
    to.id = from.id();
    to.email.assign(from.email()->c_str(), from.email()->size());
    to.scores.assign(from.scores()->begin(), from.scores()->end());
  }
  static void copy(const flat::Cloud& from, Cloud& to) {
    to.points.resize(from.points()->size());
    std::memcpy(to.points.data(), from.points()->data(), to.points.size() * sizeof(float));
  }
  auto pack(const auto& value) -> bool {
    builder.Clear();
    builder.Finish(build(value));
    return true;
  }
  template <typename Table>
  auto unpackTable(auto& value) -> bool {
    auto verifier = flatbuffers::Verifier(builder.GetBufferPointer(), builder.GetSize());
    if (not verifier.VerifyBuffer<Table>()) {
      return false;
    }
    copy(*flatbuffers::GetRoot<Table>(builder.GetBufferPointer()), value);
    return true;
  }
  auto unpack(Pose& value) -> bool {
    return unpackTable<flat::Pose>(value);
  }
  auto unpack(Person& value) -> bool {
    return unpackTable<flat::Person>(value);
  }
  auto unpack(Cloud& value) -> bool {
    return unpackTable<flat::Cloud>(value);
  }
  [[nodiscard]] auto size() const -> std::size_t {
    return builder.GetSize();
  }
};

struct FlexBuffers {
  flexbuffers::Builder builder{ BUFFER_SIZE };

  static void read(flexbuffers::Reference from, auto& to) {
    to = from.As<std::remove_cvref_t<decltype(to)>>();
  }
  static void read(flexbuffers::Reference from, std::string& to) {
    to.assign(from.AsString().c_str(), from.AsString().size());
  }
  static void read(flexbuffers::Reference from, std::vector<float>& to) {
    const auto elements = from.AsTypedVector();
    to.resize(elements.size());
    for (auto i = 0UZ; i < to.size(); ++i) {
      to[i] = elements[i].AsFloat();
    }
  }
  auto pack(const auto& value) -> bool {
    builder.Clear();
    builder.Vector(
        [&] { visit(value, [this](const auto&... fields) { (builder.Add(fields), ...); }); });
    builder.Finish();
    return true;
  }
  auto unpack(auto& value) -> bool {
    const auto root = flexbuffers::GetRoot(builder.GetBuffer()).AsVector();
    visit(value, [&root, i = 0UZ](auto&... fields) mutable { (read(root[i++], fields), ...); });
    return true;
  }
  [[nodiscard]] auto size() const -> std::size_t {
    return builder.GetSize();
  }
};

// The generated classes are the data structures, so nothing is copied to or from native structs
struct Protobuf {
  std::array<char, BUFFER_SIZE> buffer{};
  std::size_t length{};

  auto pack(const auto& message) -> bool {
    length = message.ByteSizeLong();
    return message.SerializeToArray(buffer.data(), static_cast<int>(buffer.size()));
  }
  auto unpack(auto& message) -> bool {
    return message.ParseFromArray(buffer.data(), static_cast<int>(length));
  }
  [[nodiscard]] auto size() const -> std::size_t {
    return length;
  }
};

auto toProto(const Pose& value) -> proto::Pose {
  auto message = proto::Pose{};
  message.set_nanoseconds(value.nanoseconds);
  message.set_px(value.position.x);
  message.set_py(value.position.y);
  message.set_pz(value.position.z);
  message.set_qx(value.orientation.x);
  message.set_qy(value.orientation.y);
  message.set_qz(value.orientation.z);
  message.set_qw(value.orientation.w);
  return message;
}

auto toProto(const Person& value) -> proto::Person {
  auto message = proto::Person{};
  message.set_name(value.name);
  message.set_id(value.id);
  message.set_email(value.email);
  message.mutable_scores()->Add(value.scores.begin(), value.scores.end());
  return message;
}

auto toProto(const Cloud& value) -> proto::Cloud {
  auto message = proto::Cloud{};
  message.mutable_points()->Add(value.points.begin(), value.points.end());
  return message;
}

//-------------------------------------------------------------------------------------------------
template <typename Library, typename T>
void bmPack(benchmark::State& state, T value) {
  auto library = Library{};
  auto* const library_ptr = &library;
  auto* const value_ptr = &value;
  benchmark::DoNotOptimize(library_ptr);
  benchmark::DoNotOptimize(value_ptr);
  auto ok = true;
  for (auto _ : state) {
    ok &= library.pack(value);
    benchmark::ClobberMemory();
  }
  state.counters["bytes"] = static_cast<double>(library.size());
  if (not ok) {
    state.SkipWithError("Failed to pack");
  }
}

template <typename Library, typename T>
void bmUnpack(benchmark::State& state, const T& value) {
  auto library = Library{};
  auto result = T{};
  auto* const library_ptr = &library;
  auto* const result_ptr = &result;
  benchmark::DoNotOptimize(library_ptr);
  benchmark::DoNotOptimize(result_ptr);
  auto ok = library.pack(value);
  for (auto _ : state) {
    ok &= library.unpack(result);
    benchmark::ClobberMemory();
  }
  if constexpr (std::equality_comparable<T>) {
    ok &= (result == value);
  }
  if (not ok) {
    state.SkipWithError("Failed to unpack");
  }
}

template <typename Library>
void add(const std::string& library, const auto& pose, const auto& person, const auto& cloud) {
  const auto add_type = [&library]<typename T>(const std::string& type, const T& value) {
    benchmark::RegisterBenchmark(type + "/pack/" + library, bmPack<Library, T>, value);
    benchmark::RegisterBenchmark(type + "/unpack/" + library, bmUnpack<Library, T>, value);
  };
  add_type("pose", pose);
  add_type("person", person);
  add_type("cloud", cloud);
}

}  // namespace

//=================================================================================================
auto main(int argc, char* argv[]) -> int {
  add<Grape>("grape", POSE, PERSON, CLOUD);
  add<ZppBits>("zpp_bits", POSE, PERSON, CLOUD);
  add<FastCdrLibrary<eprosima::fastcdr::FastCdr>>("FastCDR", POSE, PERSON, CLOUD);
  add<FastCdrLibrary<eprosima::fastcdr::Cdr>>("CDR", POSE, PERSON, CLOUD);
  add<MessagePack>("MessagePack", POSE, PERSON, CLOUD);
  add<FlatBuffers>("FlatBuffers", POSE, PERSON, CLOUD);
  add<FlexBuffers>("FlexBuffers", POSE, PERSON, CLOUD);
  add<Protobuf>("Protobuf", toProto(POSE), toProto(PERSON), toProto(CLOUD));
  benchmark::Initialize(&argc, argv);
  benchmark::RunSpecifiedBenchmarks();
}
