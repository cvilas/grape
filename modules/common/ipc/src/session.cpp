//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include "grape/ipc/session.h"

#include <cstdlib>  // for atexit
#include <tuple>

#include <ecal/config/configuration.h>
#include <ecal/core.h>

#include "grape/exception.h"
#include "grape/ipc/config.h"

namespace grape::ipc {

//-------------------------------------------------------------------------------------------------
void init(const Config& config) {
  auto ecal_config = eCAL::Configuration{};
  ecal_config.communication_mode = (config.scope == Config::Scope::Network) ?
                                       eCAL::eCommunicationMode::network :
                                       eCAL::eCommunicationMode::local;
#ifdef __APPLE__
  // Cannot use shm transport on macOS due to shm name length and flock support limitations
  ecal_config.publisher.layer.shm.enable = false;
  ecal_config.subscriber.layer.shm.enable = false;
  ecal_config.publisher.layer_priority_local = { eCAL::TransportLayer::eType::udp_mc,
                                                 eCAL::TransportLayer::eType::tcp };
#endif
  if (not eCAL::Initialize(ecal_config, config.name)) {
    panic("Already initialised, or failed to initialise");
  }
  std::ignore = std::atexit([] { eCAL::Finalize(); });
}

//-------------------------------------------------------------------------------------------------
auto ok() -> bool {
  return eCAL::Ok();
}

}  // namespace grape::ipc
