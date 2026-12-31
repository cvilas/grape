//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include <nanobind/nanobind.h>
#include <nanobind/stl/chrono.h>
#include <nanobind/stl/function.h>
#include <nanobind/stl/string.h>

#include "grape/ipc/config.h"
#include "grape/ipc/match.h"
#include "grape/ipc/qos.h"
#include "grape/ipc/raw_publisher.h"
#include "grape/ipc/raw_subscriber.h"
#include "grape/ipc/session.h"
#include "grape/ipc/topic.h"
#include "grape/utils/enums.h"

namespace nb = nanobind;

namespace grape::ipc {
namespace {

//=================================================================================================
/// Owns a publisher or subscriber. Creating, using and destroying one can wait for a callback in
/// progress, which in turn waits for the GIL. Therefore, the GIL is released meanwhile.
template <typename T>
struct Endpoint {
  explicit Endpoint(auto&&... args) {
    const auto unlocked = nb::gil_scoped_release{};
    impl.emplace(std::forward<decltype(args)>(args)...);
  }
  ~Endpoint() {
    const auto unlocked = nb::gil_scoped_release{};
    impl.reset();
  }
  Endpoint(const Endpoint&) = delete;
  Endpoint(Endpoint&&) = delete;
  auto operator=(const Endpoint&) = delete;
  auto operator=(Endpoint&&) = delete;

  std::optional<T> impl;
};

using Publisher = Endpoint<RawPublisher>;
using Subscriber = Endpoint<RawSubscriber>;

}  // namespace

//-------------------------------------------------------------------------------------------------
NB_MODULE(grape_ipc_py, module) {
  module.doc() = "Python bindings for grape::ipc";

  nb::enum_<Config::Scope>(module, "Scope")
      .value("Host", Config::Scope::Host)
      .value("Network", Config::Scope::Network)
      .export_values();

  nb::class_<Config>(module, "Config")
      .def(nb::init<>())
      .def_rw("name", &Config::name)
      .def_rw("scope", &Config::scope)
      .def("__repr__", [](const Config& config) {
        return std::format("Config(name='{}', scope={})", config.name, enums::name(config.scope));
      });

  module.def("init", &init, "Initialize IPC session for the process", nb::arg("config"));
  module.def("ok", &ok, "Check if session state is nominal and error-free");

  nb::enum_<QoS>(module, "QoS")
      .value("BestEffort", QoS::BestEffort)
      .value("Reliable", QoS::Reliable)
      .export_values();

  nb::class_<Topic>(module, "Topic")
      .def(nb::init<>())
      .def_rw("name", &Topic::name)
      .def_rw("type_name", &Topic::type_name);

  nb::class_<EntityId>(module, "EntityId")
      .def(nb::init<>())
      .def_rw("host", &EntityId::host)
      .def_rw("id", &EntityId::id);

  nb::enum_<Match::Status>(module, "MatchStatus")
      .value("Unmatched", Match::Status::Unmatched)
      .value("Matched", Match::Status::Matched)
      .export_values();

  nb::class_<Match>(module, "Match")
      .def(nb::init<>())
      .def_rw("status", &Match::status)
      .def_rw("remote_entity", &Match::remote_entity);

  nb::class_<SampleInfo>(module, "SampleInfo")
      .def_ro("publish_time", &SampleInfo::publish_time, "Publication timestamp")
      .def_ro("publisher", &SampleInfo::publisher, "Publisher ID")
      .def_ro("type_name", &SampleInfo::type_name, "Data type name");

  nb::class_<Sample>(module, "Sample")
      .def(
          "data",
          [](const Sample& sample) { return nb::bytes(sample.data.data(), sample.data.size()); },
          "The data received by the subscriber")
      .def_ro("info", &Sample::info, "Meta information about the sample");

  nb::class_<Publisher>(module, "RawPublisher")
      .def(nb::init<Topic, MatchCallback>(), nb::arg("topic"), nb::arg("match_cb") = nullptr,
           "Create a RawPublisher with the specified topic and optional match callback.")
      .def(
          "get_subscriber_count",
          [](const Publisher& self) { return self.impl->subscriberCount(); },
          "Get the number of subscribers currently matched to this publisher.")
      .def(
          "publish",
          [](const Publisher& self, const nb::bytes& data) {
            const auto bytes = std::as_bytes(std::span{ data.c_str(), data.size() });
            const auto unlocked = nb::gil_scoped_release{};
            return self.impl->publish(bytes).has_value();
          },
          nb::arg("data"), "Publish data on the topic specified at creation.");

  nb::class_<Subscriber>(module, "RawSubscriber")
      .def(
          nb::init<Topic, QoS, RawSubscriber::DataCallback, MatchCallback>(), nb::arg("topic"),
          nb::arg("qos"), nb::arg("data_cb"), nb::arg("match_cb") = nullptr,
          "Create a RawSubscriber with the specified topic, QoS, data callback, and optional match "
          "callback.")
      .def(
          "get_publisher_count", [](const Subscriber& self) { return self.impl->publisherCount(); },
          "Get the number of publishers currently matched to this subscriber.");
}

}  // namespace grape::ipc
