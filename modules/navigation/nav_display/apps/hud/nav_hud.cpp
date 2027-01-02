//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include <chrono>
#include <cstdlib>
#include <thread>
#include <tuple>

#include "drawing.h"
#include "grape/conio/program_options.h"
#include "grape/exception.h"
#include "grape/nav_interface/estimate_monitor.h"
#include "grape/nav_interface/types.h"
#include "symbology.h"
#include "window.h"

//=================================================================================================
// Head-up display of the newest state estimate. Reads the estimate ring (see
// grape/nav_interface/rings.h), so any state estimator can feed it.
//=================================================================================================

//-------------------------------------------------------------------------------------------------
auto main(int argc, const char* argv[]) -> int {
  try {
    std::ignore =
        grape::conio::ProgramDescription("Shows state estimates on a head-up display (HUD)")
            .parse(argc, argv);

    namespace nav_display = grape::nav_display;
    auto window = nav_display::Window{ "HUD", nav_display::HUD_WIDTH, nav_display::HUD_HEIGHT };
    auto estimates = grape::nav_interface::EstimateMonitor{};
    auto drawing = nav_display::Drawing{};
    // To save power, draws only what is new: each estimate once, and the flags that show without
    // one just often enough to follow changes of the window's size
    static constexpr auto POLL_INTERVAL = std::chrono::milliseconds{ 4 };
    static constexpr auto FLAGS_INTERVAL = std::chrono::milliseconds{ 100 };
    auto shown_time = grape::nav_interface::Timestamp{};
    while (window.processEvents()) {
      const auto estimate = estimates.latest();
      if (estimate && (estimate->time == shown_time)) {
        std::this_thread::sleep_for(POLL_INTERVAL);
        continue;
      }
      drawing.clear();
      nav_display::drawHud(drawing, estimate);
      window.render(drawing);
      if (estimate) {
        shown_time = estimate->time;
      } else {
        std::this_thread::sleep_for(FLAGS_INTERVAL);
      }
    }
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
