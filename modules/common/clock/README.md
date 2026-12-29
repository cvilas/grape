# README: Clock

## Brief

- `ClockBroadcaster`: Broadcasts timing ticks to listeners (`FollowerClock`) on the same host
- `FollowerClock`: Provides an interface similar to `std::chrono` clocks, but driven by ticks from the broadcaster  

## Design considerations

- Shares a user-defined time between processes on a host (eg: user-stepped robotic simulations)
- Ticks can be irregular, faster or slower than real time, and can pause indefinitely
- Followers have the same notion of time as their broadcaster, and cannot change it
- One broadcaster per clock name
- Broadcaster and followers can start in any order
- Broadcaster stopping, restarting or crashing is an error that followers report. Recreate the follower to recover
  - A crash is detected within about a second, or when `waitForNextTick` times out
- Signals interrupt waiting followers, so that applications can exit
- Broadcaster does not wait for followers to keep up
- Low overhead: Ticks that no follower is waiting for make no system calls
