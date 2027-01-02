--[[
Estimator configuration for the Raspberry Pi Sense HAT, held in the hand or on a small vehicle:

  grape_ekf_node --config=ekf/sense_hat.lua

There is no GNSS: the estimator gives attitude, heading and altitude, and holds its position.
Every key is described in ekf.lua, next to this file when installed. Comments here say why a value
differs from it.
]]

local ms = 1e-3              -- seconds per millisecond
local gauss = 1e-4           -- tesla per gauss
local filter_period = 0.01   -- s

local function density(per_sample_std)
  return per_sample_std * math.sqrt(filter_period)
end

max_delay = 100 * ms              -- no GNSS delay to wait for
reset_timeout = 5
position_hold_std = 1
height_reference = "Baro"

process_noise = {
  gyro_noise = density(0.015),
  accel_noise = density(0.35),
  gyro_bias_drift = 1e-4,
  accel_bias_drift = 3e-4,
  mag_field_drift = 1e-8,
  mag_bias_drift = 1e-9,
}

-- The LSM9DS1 is not calibrated: typical offsets are 30 deg/s (at its widest range) and 90 mg
imu = {
  filter_period = filter_period,
  gyro_bias_limit = 0.5,
  accel_bias_limit = 0.9,
}

alignment = {
  duration = 1,
  max_angular_rate = 0.3,         -- must exceed the gyro offset, or alignment never completes
  max_specific_force_error = 1,
  tilt_std = 0.05,
  unknown_heading_std = 1.8,      -- any heading: that of a uniform distribution over a full turn
  velocity_std = 0.5,
  position_std = 100,
  gyro_bias_std = 0.01,           -- of what remains after averaging the gyro while still. Larger, and
                                  -- magnetic disturbances pass for gyro bias: heading then drifts
  accel_bias_std = 0.3,
  mag_field_std = 0.1 * gauss,
  mag_bias_std = 0.1 * gauss,
}

-- Not used, but every key is required
gnss = {
  enabled = false,
  delay = 0,
  antenna = { 0, 0, 0 },
  min_fix = "Fix3D",
  max_horizontal_accuracy = 5,
  max_vertical_accuracy = 10,
  max_speed_accuracy = 1,
  min_position_std = 0.5,
  min_velocity_std = 0.3,
  position_gate = 5,
  velocity_gate = 5,
  height_gate = 5,
}

-- Not used, but every key is required
gnss_heading = {
  enabled = false,
  delay = 0,
  baseline = { 0, 1, 0 },
  min_std = 0.02,
  gate = 3,
}

baro = {
  enabled = true,
  delay = 0,
  noise = 0.5,                    -- no propeller wash
  gate = 5,
  offset_drift = 0.05,
}

mag = {
  fusion = "HeadingOnly",         -- fields indoors are distorted: keep them out of roll and pitch
  delay = 6 * ms,                 -- mean age when read: half the 80 Hz sample period
  noise = 0.2 * gauss,            -- the sensor's is 0.005. Disturbances last for seconds, where the
                                  -- filter expects errors that average out from sample to sample
  gate = 3,
  declination = 0,                -- heading is from magnetic north. For true north, set the local
                                  -- declination, east positive (rad)
  declination_std = 0.02,
}
