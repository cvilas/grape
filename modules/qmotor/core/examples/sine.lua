control = {
  interval_us = 20000,
  duration_us = 5000000, -- 0 runs until interrupted
  snapshot_capacity = 256,
  update_capacity = 16,
  auto_start = true,
  disconnect_policy = "stop", -- "stop" or "continue"
}

sine = {
  amplitude = 3.0,
  frequency_hz = 1.0,
}

ipc = {
  prefix = "/qmotor/demo",
  scope = "host", -- use "network" for eCAL LAN transport
}
