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
#include <memory>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using grape::splat::normalize;
using grape::splat::Quat;
using grape::splat::Rgba;
using grape::splat::Scene;
using grape::splat::Splat;
using grape::splat::Vec3;
using grape::splat::Vec3d;

static_assert(std::endian::native == std::endian::little,
              "File decoders assume a little-endian host");

/// Zeroth-order spherical harmonics basis constant: 1 / (2·sqrt(π))
constexpr auto SH_C0 = 0.28209479177387814F;
constexpr auto COLOR_MAX = 255.F;
constexpr auto QUAT_SCALE = 128.F;

//-------------------------------------------------------------------------------------------------
template <typename T>
auto readAs(std::span<const std::byte> data, std::size_t offset,
            std::endian endian = std::endian::little) -> T {
  auto bytes = std::array<std::byte, sizeof(T)>{};
  std::memcpy(bytes.data(), data.subspan(offset, sizeof(T)).data(), sizeof(T));
  if (endian != std::endian::native) {
    std::ranges::reverse(bytes);
  }
  return std::bit_cast<T>(bytes);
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

//=================================================================================================
// PLY format
//=================================================================================================

//-------------------------------------------------------------------------------------------------
/// How to read a scalar type
struct PlyType {
  /// Reads one value per element of values, the first at offset and the rest stride bytes apart
  using Reader = void (*)(std::span<const std::byte> data, std::size_t offset, std::size_t stride,
                          std::endian endian, std::span<double> values);
  std::size_t size;
  bool is_float;
  Reader read;
};

template <typename T>
constexpr auto PLY_TYPE = PlyType{
  .size = sizeof(T),
  .is_float = std::is_floating_point_v<T>,
  .read =
      // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  [](std::span<const std::byte> data, std::size_t offset, std::size_t stride, std::endian endian,
     std::span<double> values) {
    for (auto& value : values) {
      value = static_cast<double>(readAs<T>(data, offset, endian));
      offset += stride;
    }
  },
};

/// Records decoded at a time. Reading a property for a run of records keeps the per-type dispatch
/// out of the per-value loop.
constexpr auto PLY_CHUNK = 256UZ;

/// Values of N properties for a run of records, one column per property
template <std::size_t N>
using PlyColumns = std::array<std::array<double, PLY_CHUNK>, N>;

//-------------------------------------------------------------------------------------------------
/// @return The type with the given name, or nullptr if there is none
constexpr auto findPlyType(std::string_view name) -> const PlyType* {
  constexpr auto TYPES = std::to_array<std::pair<std::string_view, const PlyType*>>({
      { "char", &PLY_TYPE<std::int8_t> },
      { "int8", &PLY_TYPE<std::int8_t> },
      { "uchar", &PLY_TYPE<std::uint8_t> },
      { "uint8", &PLY_TYPE<std::uint8_t> },
      { "short", &PLY_TYPE<std::int16_t> },
      { "int16", &PLY_TYPE<std::int16_t> },
      { "ushort", &PLY_TYPE<std::uint16_t> },
      { "uint16", &PLY_TYPE<std::uint16_t> },
      { "int", &PLY_TYPE<std::int32_t> },
      { "int32", &PLY_TYPE<std::int32_t> },
      { "uint", &PLY_TYPE<std::uint32_t> },
      { "uint32", &PLY_TYPE<std::uint32_t> },
      { "float", &PLY_TYPE<float> },
      { "float32", &PLY_TYPE<float> },
      { "double", &PLY_TYPE<double> },
      { "float64", &PLY_TYPE<double> },
  });
  for (const auto& [key, type] : TYPES) {
    if (key == name) {
      return type;
    }
  }
  return nullptr;
}

//-------------------------------------------------------------------------------------------------
struct PlyProperty {
  std::string name;
  PlyType type;
  std::size_t offset;  //!< byte offset within the element record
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
/// @return true if element has a property with any of the names
auto hasAnyProperty(const PlyElement& element, std::span<const std::string_view> names) -> bool {
  return std::ranges::any_of(names, [&](std::string_view name) {
    return std::ranges::contains(element.properties, name, &PlyProperty::name);
  });
}

//-------------------------------------------------------------------------------------------------
/// @return The properties with the given names, or an error if any are missing
template <std::size_t N>
auto findProperties(const PlyElement& element, const std::array<std::string_view, N>& names)
    -> std::expected<std::array<PlyProperty, N>, std::string> {
  auto properties = std::array<PlyProperty, N>{};
  for (auto i = 0UZ; i < N; ++i) {
    const auto it = std::ranges::find(element.properties, names.at(i), &PlyProperty::name);
    if (it == element.properties.end()) {
      return std::unexpected(std::format("PLY: Missing vertex property '{}'", names.at(i)));
    }
    properties.at(i) = *it;
  }
  return properties;
}

//-------------------------------------------------------------------------------------------------
struct PlyHeader {
  std::endian endian{ std::endian::little };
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
  const auto* const type = findPlyType(tokens.at(1));
  if (type == nullptr) {
    return std::unexpected(
        std::format("PLY: Unknown type '{}' at line {}", tokens.at(1), line_number));
  }
  element.properties.push_back(
      { .name = std::string(tokens.at(2)), .type = *type, .offset = element.stride });
  element.stride += type->size;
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
      const auto format = (tokens.size() < 2) ? std::string_view{} : tokens.at(1);
      if (format == "binary_little_endian") {
        header.endian = std::endian::little;
      } else if (format == "binary_big_endian") {
        header.endian = std::endian::big;
      } else {
        return std::unexpected("PLY: Only binary formats are supported");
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

//-------------------------------------------------------------------------------------------------
/// Read-only memory map of a whole file. Pages are read from disk as they are accessed, without a
/// copy into the process heap.
class MappedFile {
public:
  /// @return Map of the file at path, or a description of the error
  static auto open(const std::filesystem::path& path) -> std::expected<MappedFile, std::string> {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
    const auto fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
      return std::unexpected(std::format("Unable to open '{}'", path.string()));
    }
    struct stat info{};
    const auto size = (::fstat(fd, &info) == 0) ? static_cast<std::size_t>(info.st_size) : 0UZ;
    void* addr = (size > 0) ? ::mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0) : nullptr;
    ::close(fd);
    if (addr == MAP_FAILED) {  // NOLINT(cppcoreguidelines-pro-type-cstyle-cast)
      return std::unexpected(std::format("Unable to read '{}'", path.string()));
    }
    auto file = MappedFile{};
    if (addr != nullptr) {
      ::madvise(addr, size, MADV_SEQUENTIAL);
      file.mapping_ = { static_cast<const std::byte*>(addr), size };
    }
    return file;
  }

  ~MappedFile() {
    if (not mapping_.empty()) {
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast)
      ::munmap(const_cast<std::byte*>(mapping_.data()), mapping_.size());
    }
  }
  MappedFile(MappedFile&& other) noexcept : mapping_(std::exchange(other.mapping_, {})) {
  }
  MappedFile(const MappedFile&) = delete;
  auto operator=(const MappedFile&) = delete;
  auto operator=(MappedFile&&) = delete;

  [[nodiscard]] auto data() const -> std::span<const std::byte> {
    return mapping_;
  }

private:
  MappedFile() = default;
  std::span<const std::byte> mapping_;
};

constexpr auto PLY_POSITION_ATTRIBUTES = std::array<std::string_view, 3>{ "x", "y", "z" };
constexpr auto PLY_COLOR_ATTRIBUTES = std::array<std::string_view, 3>{ "red", "green", "blue" };
constexpr auto PLY_GAUSSIAN_ATTRIBUTES = std::array<std::string_view, 11>{
  "f_dc_0",  "f_dc_1", "f_dc_2", "opacity", "scale_0", "scale_1",
  "scale_2", "rot_0",  "rot_1",  "rot_2",   "rot_3",
};

//-------------------------------------------------------------------------------------------------
/// @return Values of one record, gathered from columns
template <std::size_t N>
auto rowOf(const PlyColumns<N>& columns, std::size_t row) -> std::array<double, N> {
  auto values = std::array<double, N>{};
  for (auto i = 0UZ; i < N; ++i) {
    values.at(i) = columns.at(i).at(row);
  }
  return values;
}

//-------------------------------------------------------------------------------------------------
/// @return Colour channel from an integer in [0, 255], or a float in [0, 1]
auto colorChannel(double channel, const PlyType& type) -> std::uint8_t {
  const auto value = static_cast<float>(channel);
  const auto is_normalised = type.is_float and value >= 0.F and value <= 1.F;
  return toUnorm8(is_normalised ? value : value / COLOR_MAX);
}

//-------------------------------------------------------------------------------------------------
/// @return Splat from the values of PLY_GAUSSIAN_ATTRIBUTES
auto gaussianSplat(const Vec3& position,
                   const std::array<double, PLY_GAUSSIAN_ATTRIBUTES.size()>& values) -> Splat {
  const auto value = [&values](std::size_t index) { return static_cast<float>(values.at(index)); };
  // Training optimises unconstrained numbers. The PLY stores those raw values, and each one is
  // mapped into its valid range here, exactly as the training code does when rendering:
  // - scale: stored as log(σ), so σ = exp(value) is always positive
  // - opacity: stored as a logit, so α = sigmoid(value) is always in (0, 1)
  // - rotation: any non-zero quaternion, normalised to a unit quaternion
  // - colour: zeroth-order spherical harmonic coefficient. The view-independent colour is
  //   SH_C0·f_dc, offset by 0.5 so that a zero coefficient is mid-grey.
  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)
  return {
    .position = position,
    .scale = Vec3{ std::exp(value(4)), std::exp(value(5)), std::exp(value(6)) },
    // the PLY stores quaternion components in w, x, y, z order
    .rotation = normalize(Quat{ .x = value(8), .y = value(9), .z = value(10), .w = value(7) }),
    .color = { .r = toUnorm8(0.5F + (SH_C0 * value(0))),
               .g = toUnorm8(0.5F + (SH_C0 * value(1))),
               .b = toUnorm8(0.5F + (SH_C0 * value(2))),
               .a = toUnorm8(sigmoid(value(3))),
    },
  };
  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers)
}

//-------------------------------------------------------------------------------------------------
/// @return Scene from the records of vertex, which start at offset in data
auto decodePlyVertices(std::span<const std::byte> data, std::size_t offset,
                       const PlyElement& vertex, std::endian endian)
    -> std::expected<Scene, std::string> {
  const auto has_color = hasAnyProperty(vertex, PLY_COLOR_ATTRIBUTES);
  const auto is_gaussian = hasAnyProperty(vertex, PLY_GAUSSIAN_ATTRIBUTES);
  const auto position_props = findProperties(vertex, PLY_POSITION_ATTRIBUTES);
  const auto color_props = findProperties(vertex, PLY_COLOR_ATTRIBUTES);
  const auto gaussian_props = findProperties(vertex, PLY_GAUSSIAN_ATTRIBUTES);
  if (not position_props) {
    return std::unexpected(position_props.error());
  }
  if (is_gaussian and not gaussian_props) {
    return std::unexpected(gaussian_props.error());
  }
  if (has_color and not color_props) {
    return std::unexpected(color_props.error());
  }

  auto positions = PlyColumns<3>{};
  // Reads the properties of count records, starting at record first, into columns
  const auto read_columns = [&data, offset, stride = vertex.stride, endian]<std::size_t N>(
                                std::size_t first, std::size_t count,
                                const std::array<PlyProperty, N>& props, PlyColumns<N>& columns) {
    for (auto i = 0UZ; i < N; ++i) {
      const auto& prop = props.at(i);
      prop.type.read(data, offset + (first * stride) + prop.offset, stride, endian,
                     std::span{ columns.at(i) }.first(count));
    }
  };
  const auto position_at = [&positions](std::size_t row) {
    return Vec3d{ positions.at(0).at(row), positions.at(1).at(row), positions.at(2).at(row) };
  };

  // Origin is the mean of finite positions, so positions relative to it are small enough for float
  auto sum = Vec3d{};
  auto num_finite = 0UZ;
  for (auto first = 0UZ; first < vertex.count; first += PLY_CHUNK) {
    const auto count = std::min(PLY_CHUNK, vertex.count - first);
    read_columns(first, count, *position_props, positions);
    for (auto row = 0UZ; row < count; ++row) {
      const auto pos = position_at(row);
      if (std::isfinite(pos(0)) and std::isfinite(pos(1)) and std::isfinite(pos(2))) {
        sum = sum + pos;
        ++num_finite;
      }
    }
  }
  const auto origin = (num_finite == 0) ? Vec3d{} : sum / static_cast<double>(num_finite);

  auto splats = std::vector<Splat>{};
  splats.reserve(vertex.count);
  auto colors = PlyColumns<3>{};
  auto gaussians = PlyColumns<PLY_GAUSSIAN_ATTRIBUTES.size()>{};
  for (auto first = 0UZ; first < vertex.count; first += PLY_CHUNK) {
    const auto count = std::min(PLY_CHUNK, vertex.count - first);
    read_columns(first, count, *position_props, positions);
    if (is_gaussian) {
      read_columns(first, count, *gaussian_props, gaussians);
    } else if (has_color) {
      read_columns(first, count, *color_props, colors);
    }
    for (auto row = 0UZ; row < count; ++row) {
      const auto relative = position_at(row) - origin;
      const auto position = Vec3{ relative(0), relative(1), relative(2) };
      if (is_gaussian) {
        splats.push_back(gaussianSplat(position, rowOf(gaussians, row)));
        continue;
      }
      auto color = Rgba{ .r = 255, .g = 255, .b = 255, .a = 255 };  // NOLINT
      if (has_color) {
        const auto rgb = rowOf(colors, row);
        color.r = colorChannel(rgb.at(0), color_props->at(0).type);
        color.g = colorChannel(rgb.at(1), color_props->at(1).type);
        color.b = colorChannel(rgb.at(2), color_props->at(2).type);
      }
      splats.push_back({ .position = position, .scale = {}, .rotation = {}, .color = color });
    }
  }
  return Scene{ .origin = origin, .splats = std::move(splats) };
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
auto decodePly(std::span<const std::byte> data) -> std::expected<Scene, std::string> {
  const auto header = parsePlyHeader(data);
  if (not header) {
    return std::unexpected(header.error());
  }

  // Locate the vertex element. Elements preceding it must have fixed size records.
  const auto fits = [&data](const PlyElement& element, std::size_t start) {
    return element.stride == 0 or element.count <= (data.size() - start) / element.stride;
  };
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
    if (not fits(element, offset)) {
      return std::unexpected("PLY: File is truncated");
    }
    offset += element.count * element.stride;
  }
  if (vertex == nullptr) {
    return std::unexpected("PLY: Missing 'vertex' element");
  }
  if (vertex->has_list_property) {
    return std::unexpected("PLY: List properties in 'vertex' are not supported");
  }
  if (not fits(*vertex, offset)) {
    return std::unexpected("PLY: File is truncated");
  }

  return decodePlyVertices(data, offset, *vertex, header->endian);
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

  const auto file = MappedFile::open(path);
  if (not file) {
    return std::unexpected(file.error());
  }
  if (ext == ".ply") {
    return decodePly(file->data());
  }
  return decodeSplat(file->data()).transform([](std::vector<Splat>&& splats) {
    return Scene{ .origin = {}, .splats = std::move(splats) };
  });
}

}  // namespace grape::splat
