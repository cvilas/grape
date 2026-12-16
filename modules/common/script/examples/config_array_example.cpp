//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include <print>
#include <ranges>
#include <string>
#include <vector>

#include "grape/exception.h"
#include "grape/script/script.h"

//=================================================================================================
// Example demonstrates
// - configuring fields in complex custom data structures from a script
// - using lua built-in libraries (e.g. math) within the script
// - configuring C++ arrays from lua arrays
//=================================================================================================

namespace {
// defines a 3 d.o.f position on a plane
struct Pose {
  static auto fromConfig(const grape::script::ConfigTable& table) -> Pose;
  float x{};
  float y{};
  float rz{};
};

// defines a mobile robot
struct Robot {
  static auto fromConfig(const grape::script::ConfigTable& table) -> Robot;
  std::string name;
  Pose pose;
};

// defines a cluster of mobile robots
struct RobotCluster {
  static auto fromConfig(const grape::script::ConfigTable& table) -> RobotCluster;
  std::string name;
  std::vector<Robot> members;
};
}  // namespace

// configuration for a cluster of robots (standard Lua script)
static constexpr std::string_view CONFIG = R"(
  cluster_name = "Test Cluster"    
  members = {
    { name = "robot_1", pose = { x = 0.0, y =  0.1, rz = 0.0     } },
    { name = "robot_2", pose = { x = 0.0, y = -0.1, rz = math.pi } }    
  }
)";

//=================================================================================================
auto main(int argc, const char* argv[]) -> int {
  (void)argc;
  (void)argv;
  try {
    const auto script = grape::script::ConfigScript(std::string(CONFIG));
    const auto robot_cluster = RobotCluster::fromConfig(script.table());
    std::println("Cluster '{}' has following robots:", robot_cluster.name);
    for (const auto& robot : robot_cluster.members) {
      const auto pose = robot.pose;
      std::println(" '{}' at ({}, {}, {})", robot.name, pose.x, pose.y, pose.rz);
    }
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}

//-------------------------------------------------------------------------------------------------
auto Pose::fromConfig(const grape::script::ConfigTable& table) -> Pose {
  return {
    .x = table.readOrThrow<float>("x"),
    .y = table.readOrThrow<float>("y"),
    .rz = table.readOrThrow<float>("rz"),
  };
}

//-------------------------------------------------------------------------------------------------
auto Robot::fromConfig(const grape::script::ConfigTable& table) -> Robot {
  return {
    .name = table.readOrThrow<std::string>("name"),
    .pose = Pose::fromConfig(table.readOrThrow<grape::script::ConfigTable>("pose")),
  };
}

//-------------------------------------------------------------------------------------------------
auto RobotCluster::fromConfig(const grape::script::ConfigTable& table) -> RobotCluster {
  using grape::script::ConfigTable;
  const auto members_table = table.readOrThrow<ConfigTable>("members");
  const auto read_robot = [&members_table](auto index) {
    return Robot::fromConfig(members_table.readOrThrow<ConfigTable>(index));
  };
  return {
    .name = table.readOrThrow<std::string>("cluster_name"),
    .members = std::views::iota(0UZ, members_table.size()) | std::views::transform(read_robot) |
               std::ranges::to<std::vector<Robot>>(),
  };
}
