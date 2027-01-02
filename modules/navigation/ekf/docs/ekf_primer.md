# Inertial navigation with an error-state Kalman filter: a primer

This primer explains, from first principles, the estimator in this module: an error-state extended
Kalman filter (ESKF) that fuses an IMU with GNSS, a barometer and a magnetometer, on the design of
PX4's EKF2. It assumes linear algebra, probability (mean, covariance, the gaussian) and rigid body
rotations, and nothing about Kalman filters or navigation. Each section links to the code that
implements it, so you can read the two together.

Suggested reading order:

1. Sections 1 and 2 (the problem, the Kalman filter)
2. Section 3 (rotations and the error state), with
   [`so3.h`](../../nav_interface/include/grape/nav_interface/so3.h) and
   [`state.h`](../include/grape/ekf/state.h)
3. Sections 4 and 5 (the Earth, prediction), with [`geodesy.cpp`](../src/geodesy.cpp) and
   [`propagation.cpp`](../src/propagation.cpp)
4. Sections 6 and 7 (measurement update, observation models), with
   [`kalman_update.cpp`](../src/kalman_update.cpp) and
   [`observation_models.cpp`](../src/observation_models.cpp)
5. Sections 8 and 9 (the estimator around the filter, observability), with
   [`estimator.cpp`](../src/estimator.cpp)
6. Section 11 (experiments), with [`example.cpp`](../examples/example.cpp) and the tests

Notation: `C_nb` is the rotation matrix that re-expresses a body-frame vector in NED
(`v_n = C_nb v_b`). `[a]x` is the skew-symmetric matrix with `[a]x b = a x b`. `Exp` and `Log` map
between rotation vectors and rotations (section 3.2). Hats are dropped: unless stated, a symbol is
the filter's estimate.

---

## 1. The problem

We want the vehicle's **attitude**, **velocity** and **position**, at the IMU rate, with an honest
estimate of their uncertainty. The sensors:

Sensor | Measures | Rate | Strength | Weakness
-------|----------|------|----------|---------
IMU (gyro + accelerometer) | angular rate, specific force | 100 Hz to kHz | Smooth, fast, self-contained | Integrating it drifts without bound: a gyro bias of 0.01 rad/s is 34° of heading error per minute; an accelerometer bias of 0.05 m/s² is 90 m of position error per minute
GNSS | antenna position and velocity | 5 to 20 Hz | Bounded error | Noisy, delayed by ~0.1 s, can drop out
Dual-antenna GNSS | azimuth of the antenna baseline | 5 to 20 Hz | True heading, unaffected by magnetic fields | Needs two antennas well apart; drops out with GNSS
Barometer | pressure altitude | 20 to 100 Hz | Smooth, precise short-term | Offset drifts with the weather
Magnetometer | magnetic field in body | 50 to 100 Hz | Heading anywhere, cheaply | Disturbed by motors, currents and steel; needs the local declination for true heading

No single sensor gives the whole state. The IMU gives everything, badly, by integration; each
aiding sensor bounds the error of the parts it observes. A Kalman filter combines them in proportion
to their uncertainties, and also estimates the IMU's biases, so that the integration drifts less
between aiding measurements.

This is **inertial navigation with aiding**, the architecture of nearly every navigation system
from aircraft to phones. The IMU drives the filter's prediction; every other sensor is a
measurement update.

## 2. The Kalman filter in one page

A Kalman filter tracks a gaussian belief about a state `x`: a mean, and a covariance `P` that says
how uncertain the mean is, and how the uncertainties of its elements are correlated.

**Predict**: move the belief forward in time with a model of the dynamics. For a linear system
`x(k+1) = F x(k) + w`, with process noise `w ~ N(0, Q)`:

```text
x ← F x
P ← F P Fᵀ + Q                 uncertainty grows
```

**Update**: correct the belief with a measurement `z = H x + ν`, `ν ~ N(0, R)`:

```text
y = z - H x                    innovation: what the measurement says that the prediction did not
S = H P Hᵀ + R                 innovation covariance: how large y should be
K = P Hᵀ S⁻¹                   gain: how far to trust y
x ← x + K y
P ← (I - K H) P                uncertainty shrinks
```

Three ideas carry everything that follows:

- **The gain weighs uncertainty against noise.** If `P` is large relative to `R`, `K` is large and
  the measurement dominates. If `P` is small, the prediction dominates.
- **Correlations spread information.** `P` couples states. A GNSS position measurement corrects
  velocity and attitude too, through the correlations that the prediction built up between them.
  This is how the filter estimates states that no sensor measures directly, such as gyro biases.
- **The innovation is a free consistency check.** `y` should look like a sample from `N(0, S)`. If
  `y² / S` is much larger than 1, either the measurement is faulty or the filter is wrong. Section
  6.3 uses this to reject outliers.

The **extended** Kalman filter (EKF) handles nonlinear models `x(k+1) = f(x(k))`, `z = h(x)` by
using the nonlinear functions for the mean and their Jacobians `F = ∂f/∂x` and `H = ∂h/∂x` for the
covariance. This works when the errors are small enough that the models are close to linear over
them.

## 3. Rotations and the error state

### 3.1 Why attitude is awkward

Attitude has three degrees of freedom, but no three-number parameterisation is free of trouble:
Euler angles have singularities (gimbal lock), and a rotation vector wraps at π. Four-number
quaternions have no singularities, but must keep unit norm, so their 4x4 covariance would be
singular: one direction of it is meaningless. A Kalman filter needs a state in a vector space, with a
non-singular covariance.

### 3.2 Exp and Log

The way out is to note that *small* rotations behave like vectors. A rotation by angle `|θ|` about
the unit axis `θ/|θ|` is

```text
Exp(θ) = I + sin|θ|/|θ| [θ]x + (1 - cos|θ|)/|θ|² [θ]x²          Rodrigues' formula
```

and `Log` inverts it. For small `θ`, `Exp(θ) ≈ I + [θ]x`: to first order, rotation vectors add, and
the rotation of a vector `v` by `θ` is `v + θ x v`.

Code: [`so3.h`](../../nav_interface/include/grape/nav_interface/so3.h) has `skew()`, `expMatrix()`,
and their quaternion counterparts `expQuaternion()` and `logQuaternion()`. The tests check that they
agree and invert each other, including at zero and near π, where naive formulas lose precision.

### 3.3 Nominal state and error state

The **error-state** formulation splits the state in two:

- The **nominal state** `x` is the best estimate. It lives on its natural manifold (a unit
  quaternion for attitude, latitude/longitude/altitude for position) and is propagated with the full
  nonlinear equations.
- The **error state** `δx` is a small vector of 21 numbers such that `x_true = x ⊞ δx`. The Kalman
  filter estimates `δx` and its covariance `P`.

The `⊞` operator (`inject()` in [`state.cpp`](../src/state.cpp)) defines what each error means:

```text
attitude   C_true = Exp(δθ) C_nb         a small rotation, applied in NED (on the left)
position   p_true = p displaced by δp     metres north, east, down
others     x_true = x + δx                velocity, biases, magnetic field
```

Its inverse, `difference()`, gives `δx = x_true ⊟ x`.

After each measurement update, the estimated `δx` is **injected** into the nominal state and reset
to zero. So `δx` stays small, and its linearisation stays good. The covariance `P` describes the
remaining uncertainty about `δx`.

Injection moves the attitude that `δθ` is measured from. Relative to the corrected attitude, the
remaining error is `Log(Exp(δθ) Exp(-δθ̂))`, which to first order is `G (δθ - δθ̂)` with
`G = I + ½[δθ̂]x`, so `P ← G P Gᵀ` in its attitude rows and columns (Solà 2017, sections 6.3 and 7).
`G` differs from `I` only by half the correction: it matters when a large correction, such as a
first heading from GNSS velocity, rotates the axes of the attitude error. A heading reset turns
the attitude and the Earth field about down by `R`; their errors, both in NED, turn with them, and
`P` turns by `R` in those rows and columns.

Why apply the attitude error **on the left** (in NED) rather than on the right (in body)? A left
error `δθ` has a direct meaning: `δθ_x` and `δθ_y` are tilt errors about north and east, `δθ_z` is
the heading error. Sensors observe these separately (the accelerometer observes tilt, the
magnetometer and dual-antenna GNSS observe heading), so the covariance of `δθ` separates them
cleanly, whatever the vehicle's attitude. This is the choice PX4 EKF2 made in v1.15. One component,
`state::HEADING`, is then exactly the heading error, which makes heading resets simple (section
8.4).

### 3.4 The 21 states

Block | Symbol | Frame | Why it is estimated
------|--------|-------|--------------------
Attitude | `δθ` | NED | The navigation output
Velocity | `δv` | NED | The navigation output
Position | `δp` | NED (m) | The navigation output
Gyro bias | `δb_g` | body | Dominant cause of attitude drift
Accelerometer bias | `δb_a` | body | Dominant cause of velocity drift; also makes tilt wrong
Earth magnetic field | `δm_n` | NED | Varies with location; must be learnt to use the magnetometer
Magnetometer offset | `δm_b` | body | Hard-iron offset of the vehicle; changes with payload

PX4 EKF2 also estimates the wind (2 states) and terrain height (1 state). Neither is observable with
the sensors here; [design.md](./design.md) explains how to add them.

## 4. Navigating on a rotating, ellipsoidal Earth

A navigation filter needs a model of the Earth. Small, slow vehicles can often pretend the Earth is
flat and still, but the errors that pretence causes are larger than the errors of a good IMU. This module models the Earth as PX4 does: geodetic position since v1.16, latitude-dependent gravity
since v1.18. [`geodesy.h`](../include/grape/ekf/geodesy.h) has the code, with WGS-84 constants from
NIMA TR8350.2.

**Position** is geodetic: latitude `φ`, longitude `λ`, height `h` above the WGS-84 ellipsoid. A
small displacement `d` in metres NED changes it by

```text
Δφ = d_N / (R_N + h)        R_N: meridian radius of curvature
Δλ = d_E / ((R_E + h) cos φ)   R_E: transverse radius of curvature
Δh = -d_D
```

This is `displace()`. It is singular at the poles (cos φ → 0): this filter, like PX4's, is not for
polar flight.

**Gravity** is the normal gravity of the ellipsoid (Somigliana's formula) less a free-air gradient
with height. It varies by 0.5% between equator and pole, which, unmodelled, is a 0.05 m/s² vertical
accelerometer "bias".

**Earth rotation** `ω_ie` (15°/h) is sensed by the gyros. Unmodelled, a gyro bias estimator would
absorb it, wrongly, as a bias that changes with heading. In NED, at latitude `φ`:

```text
ω_ie = Ω [cos φ, 0, -sin φ]
```

**Transport rate** `ω_en`: NED rotates as the vehicle moves over the curved Earth, so that "down"
stays down:

```text
ω_en = [v_E / (R_E + h), -v_N / (R_N + h), -v_E tan φ / (R_E + h)]
```

**Coriolis**: in the rotating NED frame, a moving body appears to accelerate by
`-(2 ω_ie + ω_en) x v`. At 10 m/s this is up to 1.5 mm/s²: unmodelled, 2.6 m of position error
after a minute of dead reckoning.

## 5. Prediction

### 5.1 The IMU sample

An IMU reports, over each interval `dt`, a **delta angle** `Δθ = ∫ω dt` and a **delta velocity**
`Δv = ∫f dt`, where `f` is the specific force: acceleration minus gravity, which is what an
accelerometer measures (at rest it reads `-g`, upwards). `Δv` is resolved in the body frame at the
start of the interval ([`types.h`](../../nav_interface/include/grape/nav_interface/types.h)).

Integrated increments carry more information than instantaneous rates: they include all the motion
between samples. Drivers that only report rates use `ImuSample::fromRates()`.

The filter runs at 100 Hz, slower than most IMUs. [`ImuDownSampler`](../src/imu_down_sampler.cpp)
combines raw samples without losing motion: rotations compose as `C ← C Exp(Δθ_i)`, and each
`Δv_i` is rotated into the frame at the start of the filter period before it is summed. Summing raw
`Δθ` instead would be wrong whenever the rotation axis changes (the coning error). The gyro bias
estimate comes off each `Δθ_i` before it is composed: `C ← C Exp(Δθ_i - b dt_i)`. Removed from the
composition afterwards, it would leave an error whenever the axis changes, for the same reason. The
output is `Log(C) + Σ b dt_i`, so that the prediction, which removes the bias, recovers `C`
exactly. The same `C` rotates `Δv_i`: a still IMU with a biased gyro does not turn, and rotating by
the measured angle would tilt gravity into a false horizontal acceleration (`g x bias x period /
2`: 0.5 mg for 0.01 rad/s at 100 Hz).

**Coning and sculling.** When the rotation axis itself turns, as it does under vibration, rotations
do not commute. A summed `Δθ` then misses a rotation, and the error builds into attitude drift
(coning). Rotation and acceleration together make the matching velocity error (sculling).
Responsibility is split:

- **Between raw samples**, the down-sampler handles both exactly: rotations compose on SO(3), and
  each `Δv_i` is rotated by the attitude reached so far.
- **Within a raw sample**, the driver handles them. The contract is that `Δθ` is the rotation over
  the interval and `Δv` is resolved at its start. `ImuSample::fromRates()` meets it to second order
  for a rate constant over the interval. It cannot know how the rate changed in between, nor the
  gyro bias: it turns the specific force by half the measured rotation, which tilts it by
  `b_g dt / 2`. That is 5 µg for a 0.01 rad/s bias at 1 kHz, far below accelerometer bias
  stability, and while still it is a constant body-frame offset the accelerometer bias absorbs.
  The down-sampler, which spans many raw samples, does correct for the bias.

A driver can do better than constant rates. Savage's two-sample algorithm assumes the rate varies
linearly, and adds `(1/12) Δθ_(i-1) x Δθ_i` to each rotation increment (Savage 1998). PX4 applies a
correction of this kind in its driver-side integrator (`IntegratorConing`), not in EKF2. The term
is small when `|Δθ|` per sample is small. Reading the IMU at 1 kHz or more, as a Pi 5 can, leaves
little to correct on a ground robot. It matters for high-rate vibration with a slow output rate,
such as a 200 Hz IMU on a multirotor.

### 5.2 The strapdown equations

The nominal state is propagated with the full nonlinear equations
([`predictState()`](../src/propagation.cpp)). With the bias-corrected increments
`Δθ' = Δθ - b_g dt` and `Δv' = Δv - Exp(Δθ'/2) b_a dt`. The accelerometer bias is fixed in the
body, which turns over the interval while `Δv` is resolved in the body frame at its start: to
second order, the bias acts through the mid-interval body frame.

```text
C_nb ← C_nb Exp(Δθ' - C_nbᵀ (ω_ie + ω_en) dt)           the body turns; so does NED
v    ← v + Exp(-(ω_ie + ω_en) dt/2) C_nb Δv'             specific force, resolved in NED at mid-interval
         + (g - (2 ω_ie + ω_en) x v) dt                  gravity and Coriolis
p    ← p displaced by (v_old + v_new) dt / 2             trapezoidal
```

Biases and the magnetic field are modelled as random walks: their prediction is "no change".

The test "A resting vehicle stays at rest" feeds the IMU readings of a vehicle at rest on the
rotating Earth for a minute, and checks that attitude and velocity stay put to 1e-9 rad and
1e-6 m/s: a quick check that the signs of gravity, Earth rate and the attitude update agree.

### 5.3 The error dynamics and F

The covariance is propagated with the Jacobian `F` of the prediction with respect to the error
state ([`transitionMatrix()`](../src/propagation.cpp)). Substitute `x_true = x ⊞ δx` into the
equations above and keep first-order terms. For attitude, with `C_true = Exp(δθ) C`:

```text
δθ' = (I - [ω_ie + ω_en]x dt) δθ + C_nb Exp(Δθ') A δb_g
```

A gyro bias error turns the body's rotation over the interval from `Exp(Δθ')` to
`Exp(Δθ') Exp(A δb_g)`. For one raw sample `A = -J_r(Δθ') dt`, with `J_r` the right Jacobian of
SO(3). A down-sampled sample composed many raw rotations, each with the bias removed, so the
down-sampler accumulates its own `A` as it composes them.

For velocity, the specific force rotated by a wrong attitude is wrong by `Exp(δθ) C Δv - C Δv
≈ δθ x (C Δv) = -[C Δv]x δθ`:

```text
δv' = δv - [C_nb Δv']x δθ - [2 ω_ie + ω_en]x δv dt - C_nb(mid) δb_a dt
       - C_nb(mid) [b_a]x δb_g dt²/2 + C_nb S δb_g
```

The last two terms couple the gyro bias into velocity. A gyro bias error turns the frame through
which the accelerometer bias acts, which is small. It also turns the rotations with which the
down-sampler combined the raw velocity increments: it accumulates
`S = -Σ C_k [Δv_k]x A_k` as it goes. At rest at 400 Hz into 100 Hz, `S` is about
`g x 3.75e-5 s²`, comparable to the tilt a bias error makes within one period. The test
"Transition matrix matches finite differences of down-sampling and prediction" checks `F` against
the whole pipeline, raw samples to prediction.

The term `-[C Δv]x δθ` is the most important coupling in inertial navigation. At rest,
`C Δv ≈ [0, 0, -g dt]`, so a tilt error makes a horizontal velocity error grow at `g δθ`. This is
how GNSS velocity measurements observe tilt and, through it, accelerometer bias. When the vehicle
accelerates horizontally, the same term couples heading error to velocity, so that GNSS observes
heading (section 9).

For position, from the trapezoidal rule: `δp' = δp + (δv + δv') dt / 2`.

Terms smaller than the IMU noise are dropped, including the gravity gradient and the derivatives of
Earth and transport rates with position. The test "Transition matrix matches finite differences"
checks every element of `F` against numerical derivatives of `predictState()`.

### 5.4 Process noise and the covariance prediction

The IMU's white noise enters through the increments. With spectral densities `σ_g` (rad/s/√Hz) and
`σ_a` (m/s²/√Hz), the error-state variances grow by `σ² dt` per step. Bias and field random walks
work the same way ([`processNoise()`](../src/propagation.cpp)). Then

```text
P ← F P Fᵀ + Q
```

symmetrised to remove round-off. A dense 21x21 product costs ~20k multiply-adds: trivial at 100 Hz
on a Raspberry Pi 5. PX4 uses SymForce-generated sparse code instead, because it runs on
microcontrollers.

## 6. Measurement update

### 6.1 Sequential scalar updates

Every observation in this filter, scalar or vector, is fused one component at a time
([`fuse()`](../src/kalman_update.cpp)). If the measurement noise of the components is
independent (`R` diagonal), this gives exactly the same result as the batch update, without a
matrix inversion: `S` is a scalar. The test "Sequential scalar updates equal the batch vector
update" checks this.

For one scalar component with Jacobian row `H`:

```text
S = H P Hᵀ + R
K = P Hᵀ / S
δx ← δx + K (y - H δx)       the innovation is corrected for the components already fused
```

### 6.2 The Joseph form

The textbook covariance update `P ← (I - K H) P` is correct only for the optimal gain, and loses
symmetry and positive definiteness to round-off. The Joseph form

```text
P ← (I - K H) P (I - K H)ᵀ + K R Kᵀ
```

is correct for any gain, and is a sum of positive semi-definite terms. The code evaluates it in
O(n²) without forming any n x n product.

### 6.3 Innovation gating

Before fusing, each component is checked against its expected spread. The **test ratio**

```text
test ratio = y² / (γ² S)
```

is the squared innovation in units of standard deviations, over the gate `γ`. Above 1, the
measurement is rejected. A GNSS glitch of 50 m, or a magnetometer next to a steel beam, is rejected
here instead of corrupting the state. If a sensor is rejected continuously for longer than
`Config::reset_timeout`, the filter assumes it is the filter that is wrong, and resets the states
that sensor observes to it (section 8.4).

All components of an observation are gated against the **prior** before any of them is fused.
This, and the innovation correction above, make the update independent of the order of components
(with a mask, see section 6.4).
PX4 EKF2 made the same change in 2026, following Algorithm 4.1 of a 2025 NASA white paper.

### 6.4 Partial updates: consider states

Sometimes a measurement should correct only some states. When dual-antenna GNSS provides heading,
the magnetometer should learn its own offset and the Earth field, but not move heading. A **mask**
zeroes the gain of the other states. Their uncertainty still enters `S`, so the update is honest
about it, but their values and variances do not change: a Schmidt-Kalman, or "consider", update.
With a masked gain only the Joseph form is valid. The test "Masked states keep their value and
variance" checks this.

A masked sequential update depends a little on the order of the components: each masked gain is
sub-optimal given those before it, so the result is not the joint masked update. It is still
consistent: the Joseph form gives the covariance of the estimate actually produced, in any order.
PX4 fuses the same way.

### 6.5 When things go wrong

If `H P Hᵀ` is negative, `P` is no longer a covariance. The update reports `NumericalFailure` and
changes nothing; the estimator then reinitialises `P`. This is checked before gating: a negative
`S` would make the test ratio negative and look like an outlier. With double precision, symmetrisation and the
Joseph form, this should not happen; the counter in `Status` would show it.

## 7. Observation models

Each model ([`observation_models.cpp`](../src/observation_models.cpp)) predicts a measurement from
the nominal state and returns the innovation `y = z - h(x)`, the Jacobian `H = ∂h(x ⊞ δx)/∂δx`,
and the variance `R`. They are pure functions: no sensor hardware, no filter logic. Each is tested
against numerical derivatives.

The recurring trick: for a body-fixed vector `r`, a left attitude error moves `C r` by
`Exp(δθ) C r - C r ≈ δθ x (C r) = -[C r]x δθ`.

**GNSS position** of an antenna at lever arm `r` from the IMU:

```text
h = p + C_nb r
H: position I,  attitude -[C_nb r]x
```

Only north and east are fused here; GNSS height goes through the height logic (section 8.5). A
20 cm lever arm matters: at 30° of bank it moves the antenna by 10 cm.

**GNSS velocity** of the antenna, which moves faster than the IMU when the vehicle rotates:

```text
h = v + C_nb (ω x r),   ω = ω_measured - b_g
H: velocity I,  attitude -[C_nb (ω x r)]x,  gyro bias C_nb [r]x
```

**Altitude** of a sensor at `r` (zero for a barometer at the IMU):

```text
h = altitude - (C_nb r)_down
H: position down -1,  attitude: the down row of [C_nb r]x
```

**Dual-antenna heading**: the azimuth of the baseline `b` from primary to secondary antenna.

```text
b_n = C_nb b,   h = atan2(b_n,E, b_n,N)
H: attitude gᵀ (-[b_n]x),   g = [-b_n,E, b_n,N, 0] / (b_n,N² + b_n,E²)
```

The baseline need not point forward: the model handles any mounting. It does need a horizontal
component; a vertical baseline has no azimuth.

**Magnetometer**: the Earth field seen from the body, plus the vehicle's hard-iron offset.

```text
h = C_nbᵀ m_n + m_b
H: attitude C_nbᵀ [m_n]x,  Earth field C_nbᵀ,  offset I
```

The magnetometer observes attitude about every axis except the field direction. Near the Earth's
surface the field dips steeply (66° in England), so it observes heading well and tilt poorly.

**Declination**: a pseudo-measurement that the Earth field state points along the known local
declination. Without it, the filter could rotate its heading and its field estimate together, and
the magnetometer would not notice: the magnetometer alone gives *magnetic* heading.

**Position hold**: before the first GNSS fix, a pseudo-measurement that the vehicle is where it
was. It keeps position and velocity uncertainty bounded, which keeps the covariance well
conditioned.

## 8. The estimator: everything around the filter

The filter equations are the smaller part of a working estimator.
[`Estimator`](../include/grape/ekf/estimator.h) adds timing, initialisation, sensor management and
resets. [design.md](./design.md) shows the data flow.

### 8.1 The delayed fusion horizon

A GNSS measurement arrives ~0.1 s after its epoch. Fusing it against the current state would
compare the position of 0.1 s ago with the position now: at 10 m/s, a 1 m error, for every
measurement.

PX4's solution, used here: run the filter **in the past**. IMU samples are buffered, and the filter
(state and covariance) is advanced only up to a **fusion horizon** `max_delay` behind the newest
IMU sample. Aiding samples are buffered with their epoch (time stamp minus the configured sensor
delay) and fused when the horizon reaches them. Every measurement is then fused at its own time,
against the state at that time. The horizon is measured in time, not in samples: the down-sampled
filter period varies with the raw IMU rate (9 ms from 3 ms samples, for a 10 ms target).

The buffers are fixed in size, so `create()` refuses a horizon they cannot hold. An aiding sensor
faster than the filter would still fill its buffer before its samples reach the horizon, and each
new sample would push out one never fused. The estimator keeps an aiding sample only if it is at
least half a filter period after the last one kept: no more than the filter can use.

### 8.2 The output predictor

The filter's state is now 0.2 s old, too late for control. The estimator propagates it forward
through the buffered IMU samples to the present after every step (`updateOutput()`). Between
steps, each raw IMU sample extends that by one more strapdown step, through the filter period in
progress (`extendOutput()`): the estimate is always at the newest raw sample, not the newest filter
period. This is exact, and cheap: 20 strapdown steps of a few hundred flops each per filter step,
and one per raw sample. PX4 instead runs a complementary filter at
the IMU rate that tracks the delayed filter, because re-propagating would be too costly on a
microcontroller.

Only the state is propagated. The reported standard deviations are those at the horizon, as in
PX4: propagating `P` too would cost 20 covariance predictions per sample, for a position
uncertainty that grows over 0.2 s by little more than `velocity_std x 0.2 s`.

### 8.3 Alignment

The filter must start near the truth, or its linearisation fails. While the vehicle is still
(gyro and accelerometer magnitudes within limits for `alignment.duration`), the estimator averages
both. The gyro then measures only its bias, and the accelerometer only `-g`:

```text
roll  = atan2(-f_y, -f_z)
pitch = atan2(f_x, √(f_y² + f_z²))
```

Heading comes from the magnetometer (levelled, plus the declination) if available, with an
uncertainty of at least the measurement noise over the horizontal field. Where that field is
small, as near a magnetic pole, that is no better than no heading, and the magnetometer is not
used for it. Otherwise heading is zero with a large variance, until dual-antenna GNSS or motion (section 9) provide it. Position comes
from the first GNSS fix; until then the position hold keeps the filter well conditioned.

### 8.4 Resets

Some changes are not small corrections: the first GNSS fix, the first dual-antenna heading, a sensor
recovering after a long rejection. Fusing them would violate the small-error assumption. Instead,
the estimator **resets** the state a sensor observes to agree with it.

The reset state's covariance follows from the observation `z = H δx + ν` solved for state `i`:
`δx_i = (z - Σ_{j≠i} H_j δx_j - ν) / H_i`. In matrix form, with `A = I - e_i H / H_i`,

```text
P ← A P Aᵀ + (R / H_i²) e_i e_iᵀ
```

(`resetToObservation()`). The state inherits the uncertainty of every other state the sensor
depends on, and its correlations with them. That matters for a lever arm: the IMU's position is the
antenna's less a lever arm that attitude rotates, so the reset position is no more certain than
attitude makes it. A 1 m arm with 0.2 rad of heading uncertainty puts 0.2 m sideways. Position,
velocity, altitude and heading resets work this way. Where a sensor observes the state alone, as the
barometer does altitude, this is the plain reset: zero correlation, the sensor's variance on the
diagonal. The Earth field state, which no observation sets alone, is reset that way directly.

A heading reset rotates the attitude about NED down, and rotates the Earth field state with it, so
that the magnetometer stays consistent. A magnetometer rejected for too long resets the Earth field.
It resets heading too, unless GNSS observes heading: with nothing else to correct it, a gyro bias
error would turn heading for good. With a left attitude error, the heading uncertainty is one
diagonal element, `state::HEADING`.

### 8.5 Height sources

The barometer and GNSS both measure height, but disagree by an offset that drifts: pressure altitude
moves with the weather by metres per hour. One source is the **height reference** and is fused
directly. Every other source `z` is modelled as `z = h + b + ν`, and its offset `b` is tracked by a
scalar Kalman filter outside the main state ([`HeightBiasEstimator`](../include/grape/ekf/height_bias_estimator.h)).
This is PX4's design (`EKF2_HGT_REF`).

Only readings that pass the gate update the offset. After a sudden step, the source is rejected until
the reset timeout, and then learns its offset again. A step small enough to pass the gate does reach
the altitude, until the offset has absorbed it.

The first GNSS fix sets the altitude datum: altitude is ellipsoidal height. With a barometer
reference, altitude then follows the barometer, so absolute altitude carries the error of that
first fix: a constant, which the covariance does not include. The covariance describes the error
relative to the datum. With a GNSS reference, altitude is absolute and the barometer adds
smoothness.

A reference rejected for too long resets the altitude. Without GNSS velocity it resets the vertical
velocity too, to zero: the velocity that carried the altitude away would do so again.

### 8.6 Magnetometer modes

The magnetometer is the most easily disturbed sensor. `MagFusion::Full` lets it correct every
state. Magnetic disturbances mostly change the field's inclination, which a full update turns into
a tilt error. `MagFusion::HeadingOnly` uses it as a compass: the field is levelled with the estimated
tilt, and the direction of its horizontal part, a single angle, is fused (`magneticHeading()`). It
corrects only heading, and the gyro bias that heading drifts with. Masking tilt alone is not enough.
Velocity, position and accelerometer bias are correlated with tilt, so correcting them carries
the disturbance into tilt at the next GNSS update. In the simulated turns, with a 4 µT
disturbance, tilt errors reach 1.5° with full fusion and 0.5° with this one.

The price is that the offset is not estimated: calibrate it. An error of 3.7 µT, left in, puts the
simulated heading 10° out. Disturbances also last for seconds, where the filter expects noise
that averages out, so set `mag.noise` well above the sensor's.

When dual-antenna GNSS is providing heading, the magnetometer only learns the field and its
offset (section 6.4), so that it is calibrated if GNSS heading is lost.

## 9. Observability: what each sensor tells the filter

A state is **observable** if the measurements, over time, determine it. Observability depends on
the motion, which is why the covariance, not the state estimate, is the honest output.

State | Observed by | Caveat
------|-------------|-------
Tilt | GNSS velocity (through `-[C Δv]x δθ`), magnetometer | Separable from accelerometer bias only when the vehicle changes attitude
Heading | Dual-antenna GNSS; magnetometer and declination; GNSS velocity during horizontal acceleration | With none of these (e.g. hovering with GNSS only), heading is unobservable and drifts with the gyro bias
Velocity, horizontal position | GNSS | Dead reckoning during outages: error grows with tilt error × g × t²/2
Altitude | Height reference | See section 8.5
Gyro bias | Attitude observations over time | Bias about the vertical needs a heading source
Accelerometer bias | Velocity observations; horizontal components need attitude changes | In level flight, horizontal bias and tilt are indistinguishable
Earth field, magnetometer offset | Magnetometer, as the vehicle rotates | A level vehicle barely separates the vertical offset from the vertical field

The test "Heading is learnt from GNSS velocity once the vehicle accelerates" starts with heading 17°
wrong and no heading sensor: it converges once the vehicle turns, because a wrong heading rotates
the measured centripetal acceleration into the wrong direction.

## 10. Concepts to code

Concept | Code
--------|-----
Sample types, frames, time stamps | [`types.h`](../../nav_interface/include/grape/nav_interface/types.h)
Exp, Log, skew, Euler angles | [`so3.h`](../../nav_interface/include/grape/nav_interface/so3.h)
State layout, `⊞` (inject), `⊟` (difference) | [`state.h`](../include/grape/ekf/state.h), [`state.cpp`](../src/state.cpp)
Earth model | [`geodesy.cpp`](../src/geodesy.cpp)
IMU down-sampling | [`imu_down_sampler.cpp`](../src/imu_down_sampler.cpp)
Strapdown equations, F, Q | [`propagation.cpp`](../src/propagation.cpp)
Sequential Joseph update, gating, masks | [`kalman_update.cpp`](../src/kalman_update.cpp)
Observation models and Jacobians | [`observation_models.cpp`](../src/observation_models.cpp)
Height offsets | [`height_bias_estimator.h`](../include/grape/ekf/height_bias_estimator.h)
Delayed horizon, alignment, resets, sensor logic | [`estimator.cpp`](../src/estimator.cpp)
Configuration and defaults | [`config.h`](../include/grape/ekf/config.h), [`ekf.lua`](../config/ekf.lua), [tuning.md](./tuning.md)
Simulated flight and sensors | [`simulation.cpp`](../src/simulation.cpp)

## 11. Experiments

Run the example (`grape_ekf_example`) or the tests (`grape_ekf_tests`) after each change.
Configuration changes need no rebuild: copy [`config/ekf.lua`](../config/ekf.lua), edit the copy,
and run `grape_ekf_example --config=my_ekf.lua`.

1. **Remove a heading source.** In the script, set `gnss_heading.enabled = false`, then also
   `mag.fusion = "Disabled"`. Watch heading converge only once the vehicle starts
   turning. Then set `SimulationConfig::turn_radius` very large (straight flight): heading never
   converges, and its 1σ says so.
2. **Get the delay wrong.** Set `gnss.delay = 0` while the simulator delays GNSS by
   0.1 s. Expect position errors of the order of speed × delay (1 m at 10 m/s), and higher GNSS
   test ratios.
3. **Lose GNSS.** Skip GNSS samples for 30 s. Position 1σ grows roughly with t², and the error
   stays inside 3σ: the filter knows it is drifting.
4. **Break the Joseph form.** In `josephUpdate()`, keep only the first `addOuterProduct()`:
   `P ← P - K (P Hᵀ)ᵀ`. The masked-update test fails: with a masked gain, the short form is not even
   symmetric.
5. **Break F.** Use the start-of-interval attitude for the gyro bias block of `F`. The finite
   difference test catches a 0.5% error.
6. **Mistune.** In the script, multiply `process_noise.accel_noise` by 10, then divide it by 10. Too large: the
   filter trusts GNSS more and is noisier. Too small: it becomes overconfident, and errors exceed 3σ
   more often (the consistency test measures this).
7. **Disturb the magnetometer.** Add a few µT to the simulated field for 10 s. Compare
   `mag.fusion = "Full"` with `"HeadingOnly"` in roll and pitch.

## 12. Glossary

Term | Meaning
-----|--------
Aiding | Any measurement that corrects the inertial solution
Consider state | A state whose uncertainty is used but which an update does not correct
Dead reckoning | Navigating by integrating the IMU alone
Declination | Angle from true north to magnetic north, positive east
Error state | The small vector `δx` with `x_true = x ⊞ δx`, which the filter estimates
Fusion horizon | The past time up to which the filter has processed data
Innovation | Measurement minus prediction
Lever arm | Position of a sensor relative to the IMU, in body
NED | North-east-down: the local navigation frame
Nominal state | The best estimate, propagated nonlinearly
Specific force | Acceleration minus gravity: what an accelerometer measures
Strapdown | IMU fixed to the vehicle, rather than on a stabilised platform
Test ratio | Normalised innovation squared over the gate; above 1 is rejected

## 13. Further reading

- J. Solà, "Quaternion kinematics for the error-state Kalman filter", arXiv:1711.02508, 2017.
  The best single introduction to error-state filtering. Note that it uses Hamilton quaternions and
  a right (body) attitude error.
- P. D. Groves, "Principles of GNSS, Inertial, and Multisensor Integrated Navigation Systems",
  2nd ed., Artech House, 2013. Chapters 2 (frames, Earth models), 5 (inertial navigation) and 14
  (INS/GNSS integration).
- P. S. Maybeck, "Stochastic Models, Estimation, and Control", vol. 1, Academic Press, 1979. Kalman
  filtering from the ground up.
- G. J. Bierman, "Factorization Methods for Discrete Sequential Estimation", Academic Press, 1977.
  Sequential scalar updates, and why numerical form matters.
- P. G. Savage, "Strapdown Inertial Navigation Integration Algorithm Design, Part 1: Attitude
  Algorithms", Journal of Guidance, Control, and Dynamics 21(1), 1998. Coning compensation.
- NIMA TR8350.2, "Department of Defense World Geodetic System 1984", 3rd ed., 2000.
- PX4 EKF2 source: `src/modules/ekf2/EKF/` in the PX4-Autopilot repository, and its derivation in
  `EKF/python/ekf_derivation/derivation.py` (SymForce).
