//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/splat/file_io.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

namespace {

using grape::splat::normalize;
using grape::splat::Quat;
using grape::splat::Splat;
using grape::splat::Vec3;
using grape::splat::Vec3d;

static_assert(std::endian::native == std::endian::little,
              "File decoders assume a little-endian host");

/// Zeroth-order spherical harmonics basis constant: 1 / (2·sqrt(π))
constexpr auto SH_C0 = 0.28209479177387814F;
constexpr auto COLOR_MAX = 255.F;
constexpr auto COLOR_MAX_U8 = std::uint8_t{ 255 };
constexpr auto QUAT_SCALE = 128.F;

//-------------------------------------------------------------------------------------------------
template <typename T>
auto readAs(std::span<const std::byte> data, std::size_t offset) -> T {
  auto value = T{};
  std::memcpy(&value, data.subspan(offset, sizeof(T)).data(), sizeof(T));
  return value;
}

//-------------------------------------------------------------------------------------------------
template <typename T>
void writeAs(std::span<std::byte> data, std::size_t offset, const T& value) {
  std::memcpy(data.subspan(offset, sizeof(T)).data(), &value, sizeof(T));
}

//-------------------------------------------------------------------------------------------------
auto toUnorm8(float value) -> std::uint8_t {
  return static_cast<std::uint8_t>(std::clamp(std::round(value * COLOR_MAX), 0.F, COLOR_MAX));
}

//-------------------------------------------------------------------------------------------------
auto sigmoid(float value) -> float {
  return 1.F / (1.F + std::exp(-value));
}

//=================================================================================================
// .splat format
//=================================================================================================

constexpr auto SPLAT_POSITION_OFFSET = 0U;
constexpr auto SPLAT_SCALE_OFFSET = 12U;
constexpr auto SPLAT_COLOR_OFFSET = 24U;
constexpr auto SPLAT_ROTATION_OFFSET = 28U;

//-------------------------------------------------------------------------------------------------
auto decodeQuantisedQuat(std::array<std::uint8_t, 4> bytes) -> Quat {
  const auto unpack = [](std::uint8_t byte) {
    return (static_cast<float>(byte) - QUAT_SCALE) / QUAT_SCALE;
  };
  // the record stores components in w, x, y, z order
  return normalize(Quat{
      .x = unpack(bytes.at(1)),
      .y = unpack(bytes.at(2)),
      .z = unpack(bytes.at(3)),
      .w = unpack(bytes.at(0)),
  });
}

//-------------------------------------------------------------------------------------------------
auto encodeQuantisedQuat(const Quat& quat) -> std::array<std::uint8_t, 4> {
  const auto pack = [](float value) {
    return static_cast<std::uint8_t>(
        std::clamp(std::round((value * QUAT_SCALE) + QUAT_SCALE), 0.F, COLOR_MAX));
  };
  const auto qn = normalize(quat);
  return { pack(qn.w), pack(qn.x), pack(qn.y), pack(qn.z) };
}

//=================================================================================================
// PLY format
//=================================================================================================

//-------------------------------------------------------------------------------------------------
enum class PlyType : std::uint8_t { Int8, UInt8, Int16, UInt16, Int32, UInt32, Float32, Float64 };

//-------------------------------------------------------------------------------------------------
auto parsePlyType(std::string_view name) -> std::optional<PlyType> {
  static constexpr auto TYPES = std::to_array<std::pair<std::string_view, PlyType>>({
      { "char", PlyType::Int8 },
      { "int8", PlyType::Int8 },
      { "uchar", PlyType::UInt8 },
      { "uint8", PlyType::UInt8 },
      { "short", PlyType::Int16 },
      { "int16", PlyType::Int16 },
      { "ushort", PlyType::UInt16 },
      { "uint16", PlyType::UInt16 },
      { "int", PlyType::Int32 },
      { "int32", PlyType::Int32 },
      { "uint", PlyType::UInt32 },
      { "uint32", PlyType::UInt32 },
      { "float", PlyType::Float32 },
      { "float32", PlyType::Float32 },
      { "double", PlyType::Float64 },
      { "float64", PlyType::Float64 },
  });
  const auto* const it =
      std::ranges::find(TYPES, name, &std::pair<std::string_view, PlyType>::first);
  if (it == TYPES.end()) {
    return std::nullopt;
  }
  return it->second;
}

//-------------------------------------------------------------------------------------------------
constexpr auto sizeOf(PlyType type) -> std::size_t {
  switch (type) {
    case PlyType::Int8:
      return sizeof(std::int8_t);
    case PlyType::UInt8:
      return sizeof(std::uint8_t);
    case PlyType::Int16:
      return sizeof(std::int16_t);
    case PlyType::UInt16:
      return sizeof(std::uint16_t);
    case PlyType::Int32:
      return sizeof(std::int32_t);
    case PlyType::UInt32:
      return sizeof(std::uint32_t);
    case PlyType::Float32:
      return sizeof(float);
    case PlyType::Float64:
      return sizeof(double);
  }
  return 0;
}

//-------------------------------------------------------------------------------------------------
auto readPlyScalar(std::span<const std::byte> data, std::size_t offset, PlyType type) -> double {
  switch (type) {
    case PlyType::Int8:
      return readAs<std::int8_t>(data, offset);
    case PlyType::UInt8:
      return readAs<std::uint8_t>(data, offset);
    case PlyType::Int16:
      return readAs<std::int16_t>(data, offset);
    case PlyType::UInt16:
      return readAs<std::uint16_t>(data, offset);
    case PlyType::Int32:
      return readAs<std::int32_t>(data, offset);
    case PlyType::UInt32:
      return readAs<std::uint32_t>(data, offset);
    case PlyType::Float32:
      return static_cast<double>(readAs<float>(data, offset));
    case PlyType::Float64:
      return readAs<double>(data, offset);
  }
  return 0.;
}

//-------------------------------------------------------------------------------------------------
struct PlyProperty {
  std::string name;
  PlyType type{ PlyType::Float32 };
  std::size_t offset{ 0 };  //!< byte offset within the element record
};

//-------------------------------------------------------------------------------------------------
struct PlyElement {
  std::string name;
  std::size_t count{ 0 };
  std::size_t stride{ 0 };          //!< bytes per record
  bool has_list_property{ false };  //!< records are variable size
  std::vector<PlyProperty> properties;
};

//-------------------------------------------------------------------------------------------------
auto findPlyProperty(const PlyElement& element, std::string_view name) -> const PlyProperty* {
  const auto it = std::ranges::find(element.properties, name, &PlyProperty::name);
  return (it == element.properties.end()) ? nullptr : &(*it);
}

//-------------------------------------------------------------------------------------------------
template <std::size_t N>
auto optionalPlyProperties(const PlyElement& element, const std::array<std::string_view, N>& names)
    -> std::expected<std::optional<std::array<const PlyProperty*, N>>, std::string> {
  auto properties = std::array<const PlyProperty*, N>{};
  auto found = 0UZ;
  for (auto i = 0UZ; i < names.size(); ++i) {
    properties.at(i) = findPlyProperty(element, names.at(i));
    if (properties.at(i) != nullptr) {
      ++found;
    }
  }
  if (found == 0) {
    return std::nullopt;
  }
  if (found != properties.size()) {
    for (auto i = 0UZ; i < names.size(); ++i) {
      if (properties.at(i) == nullptr) {
        return std::unexpected(std::format("PLY: Missing vertex property '{}'", names.at(i)));
      }
    }
  }
  return properties;
}

//-------------------------------------------------------------------------------------------------
struct PlyHeader {
  std::size_t data_offset{ 0 };  //!< byte offset of the first element record
  std::vector<PlyElement> elements;
};

//-------------------------------------------------------------------------------------------------
/// Split a line into whitespace separated tokens
auto tokenize(std::string_view line) -> std::vector<std::string_view> {
  auto tokens = std::vector<std::string_view>{};
  auto pos = std::size_t{ 0 };
  while (pos < line.size()) {
    const auto start = line.find_first_not_of(" \t", pos);
    if (start == std::string_view::npos) {
      break;
    }
    const auto end = std::min(line.find_first_of(" \t", start), line.size());
    tokens.push_back(line.substr(start, end - start));
    pos = end;
  }
  return tokens;
}

//-------------------------------------------------------------------------------------------------
auto parsePlyElement(std::span<const std::string_view> tokens, unsigned line_number)
    -> std::expected<PlyElement, std::string> {
  if (tokens.size() != 3) {
    return std::unexpected(std::format("PLY: Malformed element at line {}", line_number));
  }
  auto count = std::size_t{ 0 };
  const auto count_str = tokens.at(2);
  const auto* const count_begin = std::to_address(count_str.begin());
  const auto* const count_end = std::to_address(count_str.end());
  const auto [ptr, ec] = std::from_chars(count_begin, count_end, count);
  if (ec != std::errc{} or ptr != count_end) {
    return std::unexpected(std::format("PLY: Invalid element count at line {}", line_number));
  }
  return PlyElement{
    .name = std::string(tokens.at(1)),
    .count = count,
    .stride = 0,
    .has_list_property = false,
    .properties = {},
  };
}

//-------------------------------------------------------------------------------------------------
auto parsePlyProperty(std::span<const std::string_view> tokens, unsigned line_number,
                      PlyElement& element) -> std::expected<void, std::string> {
  if (tokens.size() >= 2 and tokens.at(1) == "list") {
    element.has_list_property = true;
    return {};
  }
  if (tokens.size() != 3) {
    return std::unexpected(std::format("PLY: Malformed property at line {}", line_number));
  }
  const auto type = parsePlyType(tokens.at(1));
  if (not type) {
    return std::unexpected(
        std::format("PLY: Unknown type '{}' at line {}", tokens.at(1), line_number));
  }
  element.properties.push_back(
      { .name = std::string(tokens.at(2)), .type = *type, .offset = element.stride });
  element.stride += sizeOf(*type);
  return {};
}

//-------------------------------------------------------------------------------------------------
auto parsePlyHeader(std::span<const std::byte> data) -> std::expected<PlyHeader, std::string> {
  static constexpr auto END_HEADER = std::string_view{ "end_header" };
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  const auto text = std::string_view{ reinterpret_cast<const char*>(data.data()), data.size() };

  auto header = PlyHeader{};
  auto pos = std::size_t{ 0 };
  auto line_number = 0U;
  auto has_format = false;
  while (true) {
    const auto eol = text.find('\n', pos);
    if (eol == std::string_view::npos) {
      return std::unexpected("PLY: Missing 'end_header'");
    }
    auto line = text.substr(pos, eol - pos);
    pos = eol + 1;
    ++line_number;
    if (line.ends_with('\r')) {
      line.remove_suffix(1);
    }

    const auto tokens = tokenize(line);
    if (line_number == 1) {
      if (tokens.size() != 1 or tokens.at(0) != "ply") {
        return std::unexpected("PLY: Missing 'ply' signature");
      }
      continue;
    }
    if (tokens.empty() or tokens.at(0) == "comment" or tokens.at(0) == "obj_info") {
      continue;
    }
    if (tokens.at(0) == END_HEADER) {
      break;
    }
    if (tokens.at(0) == "format") {
      if (tokens.size() < 2 or tokens.at(1) != "binary_little_endian") {
        return std::unexpected("PLY: Only 'binary_little_endian' format is supported");
      }
      has_format = true;
    } else if (tokens.at(0) == "element") {
      auto element = parsePlyElement(tokens, line_number);
      if (not element) {
        return std::unexpected(element.error());
      }
      header.elements.push_back(std::move(*element));
    } else if (tokens.at(0) == "property") {
      if (header.elements.empty()) {
        return std::unexpected(std::format("PLY: Property before element at line {}", line_number));
      }
      const auto result = parsePlyProperty(tokens, line_number, header.elements.back());
      if (not result) {
        return std::unexpected(result.error());
      }
    } else {
      return std::unexpected(
          std::format("PLY: Unexpected keyword '{}' at line {}", tokens.at(0), line_number));
    }
  }
  if (not has_format) {
    return std::unexpected("PLY: Missing 'format'");
  }
  header.data_offset = pos;
  return header;
}

}  // namespace

namespace grape::splat {

//-------------------------------------------------------------------------------------------------
auto decodeSplat(std::span<const std::byte> data)
    -> std::expected<std::vector<Splat>, std::string> {
  if (data.size() % SPLAT_RECORD_SIZE != 0) {
    return std::unexpected(std::format("SPLAT: Size ({} bytes) is not a multiple of {}",
                                       data.size(), SPLAT_RECORD_SIZE));
  }
  const auto count = data.size() / SPLAT_RECORD_SIZE;
  auto splats = std::vector<Splat>{};
  splats.reserve(count);
  for (auto i = 0UZ; i < count; ++i) {
    const auto record = data.subspan(i * SPLAT_RECORD_SIZE, SPLAT_RECORD_SIZE);
    const auto pos = readAs<std::array<float, 3>>(record, SPLAT_POSITION_OFFSET);
    const auto scale = readAs<std::array<float, 3>>(record, SPLAT_SCALE_OFFSET);
    const auto color = readAs<std::array<std::uint8_t, 4>>(record, SPLAT_COLOR_OFFSET);
    const auto rot = readAs<std::array<std::uint8_t, 4>>(record, SPLAT_ROTATION_OFFSET);
    splats.push_back({
        .position = Vec3{ pos.at(0), pos.at(1), pos.at(2) },
        .scale = Vec3{ scale.at(0), scale.at(1), scale.at(2) },
        .rotation = decodeQuantisedQuat(rot),
        .color = { .r = color.at(0), .g = color.at(1), .b = color.at(2), .a = color.at(3) },
    });
  }
  return splats;
}

//-------------------------------------------------------------------------------------------------
auto encodeSplat(std::span<const Splat> splats) -> std::vector<std::byte> {
  auto data = std::vector<std::byte>(splats.size() * SPLAT_RECORD_SIZE);
  const auto out = std::span{ data };
  for (auto i = 0UZ; i < splats.size(); ++i) {
    const auto& splat = splats.at(i);
    const auto record = out.subspan(i * SPLAT_RECORD_SIZE, SPLAT_RECORD_SIZE);
    writeAs(record, SPLAT_POSITION_OFFSET,
            std::array{ splat.position(0), splat.position(1), splat.position(2) });
    writeAs(record, SPLAT_SCALE_OFFSET,
            std::array{ splat.scale(0), splat.scale(1), splat.scale(2) });
    writeAs(record, SPLAT_COLOR_OFFSET,
            std::array{ splat.color.r, splat.color.g, splat.color.b, splat.color.a });
    writeAs(record, SPLAT_ROTATION_OFFSET, encodeQuantisedQuat(splat.rotation));
  }
  return data;
}

//-------------------------------------------------------------------------------------------------
auto decodePly(std::span<const std::byte> data) -> std::expected<Scene, std::string> {
  const auto header = parsePlyHeader(data);
  if (not header) {
    return std::unexpected(header.error());
  }

  // Locate the vertex element. Elements preceding it must have fixed size records.
  auto offset = header->data_offset;
  const PlyElement* vertex = nullptr;
  for (const auto& element : header->elements) {
    if (element.name == "vertex") {
      vertex = &element;
      break;
    }
    if (element.has_list_property) {
      return std::unexpected(std::format(
          "PLY: Unsupported list property in element '{}' before 'vertex'", element.name));
    }
    offset += element.count * element.stride;
  }
  if (vertex == nullptr) {
    return std::unexpected("PLY: Missing 'vertex' element");
  }
  if (vertex->has_list_property) {
    return std::unexpected("PLY: List properties in 'vertex' are not supported");
  }
  if (offset + (vertex->count * vertex->stride) > data.size()) {
    return std::unexpected("PLY: File is truncated");
  }

  static constexpr auto POSITION_ATTRIBUTES = std::array<std::string_view, 3>{ "x", "y", "z" };
  auto position_props = std::array<const PlyProperty*, POSITION_ATTRIBUTES.size()>{};
  for (auto i = 0UZ; i < POSITION_ATTRIBUTES.size(); ++i) {
    position_props.at(i) = findPlyProperty(*vertex, POSITION_ATTRIBUTES.at(i));
    if (position_props.at(i) == nullptr) {
      return std::unexpected(
          std::format("PLY: Missing vertex property '{}'", POSITION_ATTRIBUTES.at(i)));
    }
  }

  static constexpr auto GAUSSIAN_ATTRIBUTES = std::array<std::string_view, 11>{
    "f_dc_0",  "f_dc_1", "f_dc_2", "opacity", "scale_0", "scale_1",
    "scale_2", "rot_0",  "rot_1",  "rot_2",   "rot_3",
  };
  const auto gaussian_props = optionalPlyProperties(*vertex, GAUSSIAN_ATTRIBUTES);
  if (not gaussian_props) {
    return std::unexpected(gaussian_props.error());
  }
  const auto is_gaussian = gaussian_props->has_value();

  static constexpr auto COLOR_ATTRIBUTES =
      std::array<std::string_view, 3>{ "red", "green", "blue" };
  const auto color_props = optionalPlyProperties(*vertex, COLOR_ATTRIBUTES);
  if (not color_props) {
    return std::unexpected(color_props.error());
  }

  const auto read_color_channel = [&data](std::size_t record, const PlyProperty* prop) {
    const auto value = static_cast<float>(readPlyScalar(data, record + prop->offset, prop->type));
    return toUnorm8((prop->type == PlyType::Float32 or prop->type == PlyType::Float64) and
                            value >= 0.F and value <= 1.F ?
                        value :
                        value / COLOR_MAX);
  };

  const auto read_position = [&data, &position_props](std::size_t record) {
    const auto read = [&](std::size_t axis) {
      const auto* const prop = position_props.at(axis);
      return readPlyScalar(data, record + prop->offset, prop->type);
    };
    return Vec3d{ read(0), read(1), read(2) };
  };

  // Origin is the mean of finite positions, so positions relative to it are small enough for float
  auto sum = Vec3d{};
  auto num_finite = 0UZ;
  for (auto idx = 0UZ; idx < vertex->count; ++idx) {
    const auto pos = read_position(offset + (idx * vertex->stride));
    if (std::isfinite(pos(0)) and std::isfinite(pos(1)) and std::isfinite(pos(2))) {
      sum = sum + pos;
      ++num_finite;
    }
  }
  const auto origin = (num_finite == 0) ? Vec3d{} : sum / static_cast<double>(num_finite);

  auto splats = std::vector<Splat>{};
  splats.reserve(vertex->count);
  auto values = std::array<float, GAUSSIAN_ATTRIBUTES.size()>{};
  for (auto idx = 0UZ; idx < vertex->count; ++idx) {
    const auto record = offset + (idx * vertex->stride);
    const auto relative = read_position(record) - origin;
    const auto position = Vec3{ relative(0), relative(1), relative(2) };

    if (not is_gaussian) {
      const auto color = (not color_props->has_value()) ?
                             std::array<std::uint8_t, 3>{ 255, 255, 255 } :
                             std::array{
                               read_color_channel(record, color_props->value().at(0)),
                               read_color_channel(record, color_props->value().at(1)),
                               read_color_channel(record, color_props->value().at(2)),
                             };
      splats.push_back({
          .position = position,
          .scale = Vec3{},
          .rotation = Quat{},
          .color = { .r = color.at(0), .g = color.at(1), .b = color.at(2), .a = COLOR_MAX_U8 },
      });
      continue;
    }

    for (auto i = 0UZ; i < gaussian_props->value().size(); ++i) {
      const auto* const prop = gaussian_props->value().at(i);
      values.at(i) = static_cast<float>(readPlyScalar(data, record + prop->offset, prop->type));
    }
    // Training optimises unconstrained numbers. The PLY stores those raw values, and each one is
    // mapped into its valid range here, exactly as the training code does when rendering:
    // - scale: stored as log(σ), so σ = exp(value) is always positive
    // - opacity: stored as a logit, so α = sigmoid(value) is always in (0, 1)
    // - rotation: any non-zero quaternion, normalised to a unit quaternion
    // - colour: zeroth-order spherical harmonic coefficient. The view-independent colour is
    //   SH_C0·f_dc, offset by 0.5 so that a zero coefficient is mid-grey.
    // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
    splats.push_back({
        .position = position,
        .scale = Vec3{ std::exp(values[4]), std::exp(values[5]), std::exp(values[6]) },
        // the PLY stores quaternion components in w, x, y, z order
        .rotation =
            normalize(Quat{ .x = values[8], .y = values[9], .z = values[10], .w = values[7] }),
        .color = { .r = toUnorm8(0.5F + (SH_C0 * values[0])),
                   .g = toUnorm8(0.5F + (SH_C0 * values[1])),
                   .b = toUnorm8(0.5F + (SH_C0 * values[2])),
                   .a = toUnorm8(sigmoid(values[3])),
        },
    });
    // NOLINTEND(cppcoreguidelines-avoid-magic-numbers,cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
  }
  return Scene{ .origin = origin, .splats = std::move(splats) };
}

//-------------------------------------------------------------------------------------------------
auto load(const std::filesystem::path& path) -> std::expected<Scene, std::string> {
  auto ext = path.extension().string();
  std::ranges::transform(ext, ext.begin(), [](char ch) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  });
  if (ext != ".splat" and ext != ".ply") {
    return std::unexpected(std::format("Unsupported file extension '{}'", ext));
  }

  auto file = std::ifstream(path, std::ios::binary | std::ios::ate);
  if (not file) {
    return std::unexpected(std::format("Unable to open '{}'", path.string()));
  }
  const auto size = static_cast<std::size_t>(file.tellg());
  auto data = std::vector<std::byte>(size);
  file.seekg(0);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  if (not file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size))) {
    return std::unexpected(std::format("Unable to read '{}'", path.string()));
  }
  if (ext == ".ply") {
    return decodePly(data);
  }
  return decodeSplat(data).transform([](std::vector<Splat>&& splats) {
    return Scene{ .origin = {}, .splats = std::move(splats) };
  });
}

//-------------------------------------------------------------------------------------------------
auto save(const std::filesystem::path& path, std::span<const Splat> splats)
    -> std::expected<void, std::string> {
  const auto data = encodeSplat(splats);
  auto file = std::ofstream(path, std::ios::binary | std::ios::trunc);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  if (not file or not file.write(reinterpret_cast<const char*>(data.data()),
                                 static_cast<std::streamsize>(data.size()))) {
    return std::unexpected(std::format("Unable to write '{}'", path.string()));
  }
  return {};
}

}  // namespace grape::splat
