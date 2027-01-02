--[[
Estimator configuration (grape::ekf::Config::fromConfig)

This is the configuration of the simulated vehicle in examples/example.cpp, and a template for a
real one: copy it, then set the sensor geometry, delays and noise of your vehicle (see
docs/tuning.md). Every key is required except mag.declination. SI units throughout: seconds,
metres, radians, tesla. Names in brackets are the equivalent PX4 EKF2 parameters.

Being Lua, values can be expressions: convert units and derive values here rather than by hand.
]]

local ms = 1e-3              -- seconds per millisecond
local gauss = 1e-4           -- tesla per gauss
local filter_period = 0.01   -- s

-- PX4 sets IMU noise per sample at its filter rate; the estimator takes densities
local function density(per_sample_std)
  return per_sample_std * math.sqrt(filter_period)
end

-- Earth field at the operating site, in NED (T): from a geomagnetic model such as the WMM.
-- Here, the simulator's field for southern England.
local earth_field = { north = 1.75e-5, east = -4e-7, down = 4.55e-5 }

max_delay = 200 * ms              -- [EKF2_DELAY_MAX] fusion horizon lag; exceeds every delay
reset_timeout = 5                 -- reset to a source rejected this long (s)
position_hold_std = 1             -- position uncertainty held before GNSS (m)
height_reference = "Baro"         -- "Baro" or "Gnss": the source altitude follows directly

process_noise = {
  gyro_noise = density(0.015),    -- [EKF2_GYR_NOISE] angle random walk (rad/s/√Hz)
  accel_noise = density(0.35),    -- [EKF2_ACC_NOISE] velocity random walk (m/s²/√Hz)
  gyro_bias_drift = 1e-4,         -- [EKF2_GYR_B_NOISE] (rad/s/√s)
  accel_bias_drift = 3e-4,        -- [EKF2_ACC_B_NOISE] (m/s²/√s)
  mag_field_drift = 1e-8,         -- [EKF2_MAG_E_NOISE] Earth field random walk (T/√s)
  mag_bias_drift = 1e-9,          -- [EKF2_MAG_B_NOISE] hard-iron random walk (T/√s)
}

imu = {
  filter_period = filter_period,  -- [EKF2_PREDICT_US] prediction and fusion period (s)
  gyro_bias_limit = 0.2,          -- gyro bias clamp (rad/s)
  accel_bias_limit = 0.4,         -- [EKF2_ABL_LIM] accelerometer bias clamp (m/s²)
}

alignment = {
  duration = 1,                   -- gyro and accelerometer averaging time while still (s)
  max_angular_rate = 0.1,         -- rotation above this restarts alignment (rad/s)
  max_specific_force_error = 1,   -- ||f| - g| above this restarts alignment (m/s²)
  tilt_std = 0.05,                -- initial roll/pitch uncertainty (rad)
  unknown_heading_std = 1,        -- initial heading uncertainty without a heading source (rad)
  velocity_std = 0.5,             -- initial velocity uncertainty (m/s)
  position_std = 100,             -- initial position uncertainty before GNSS (m)
  gyro_bias_std = 0.1,            -- [EKF2_GBIAS_INIT] after averaging the gyro while still (rad/s)
  accel_bias_std = 0.2,           -- [EKF2_ABIAS_INIT] (m/s²)
  mag_field_std = 0.1 * gauss,    -- initial Earth field uncertainty (T)
  mag_bias_std = 0.1 * gauss,     -- initial hard-iron offset uncertainty (T)
}

gnss = {
  enabled = true,
  delay = 100 * ms,               -- [SENS_GNSS0_DELAY] subtracted from sample times (s)
  antenna = { 0.1, 0, -0.2 },     -- [SENS_GNSS0_OFF*] primary antenna in body axes (m)
  min_fix = "Fix3D",              -- weakest fix used: "Fix3D", "RtkFloat", "RtkFixed"
  max_horizontal_accuracy = 5,    -- [GNSS_REQ_EPH] (m)
  max_vertical_accuracy = 10,     -- [GNSS_REQ_EPV] (m)
  max_speed_accuracy = 1,         -- [GNSS_REQ_SACC] (m/s)
  min_position_std = 0.5,         -- [EKF2_GPS_P_NOISE] floor on reported accuracy (m)
  min_velocity_std = 0.3,         -- [EKF2_GPS_V_NOISE] floor on reported accuracy (m/s)
  position_gate = 5,              -- [EKF2_GPS_P_GATE] (standard deviations)
  velocity_gate = 5,              -- [EKF2_GPS_V_GATE] (standard deviations)
  height_gate = 5,                -- (standard deviations)
}

gnss_heading = {
  enabled = true,
  delay = 100 * ms,               -- subtracted from sample times (s)
  baseline = { 0, 1, 0 },         -- primary to secondary antenna in body axes (m); not vertical
  min_std = 0.02,                 -- floor on reported accuracy (rad)
  gate = 3,                       -- [EKF2_HDG_GATE] (standard deviations)
}

baro = {
  enabled = true,
  delay = 0,                      -- [EKF2_BARO_DELAY] (s)
  noise = 1,                      -- [EKF2_BARO_NOISE] (m)
  gate = 5,                       -- [EKF2_BARO_GATE] (standard deviations)
  offset_drift = 0.05,            -- random walk of the pressure-altitude offset (m/√s)
}

mag = {
  fusion = "Full",                -- "Disabled", "Full" or "HeadingOnly"
  delay = 0,                      -- [EKF2_MAG_DELAY] (s)
  noise = 0.05 * gauss,           -- [EKF2_MAG_NOISE] per axis (T)
  gate = 3,                       -- [EKF2_MAG_GATE] (standard deviations)
  -- East of true north (rad). Leave out when unknown: heading is then magnetic, unless GNSS
  -- heading is enabled.
  declination = math.atan(earth_field.east, earth_field.north),
  declination_std = 0.02,         -- (rad)
}
