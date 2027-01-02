# Changelog

## [1.5.0](https://github.com/cvilas/grape/compare/v1.4.1...v1.5.0) (2027-01-02)


### Features

* **linalg:** makes geometric types serialisable ([1676de2](https://github.com/cvilas/grape/commit/1676de2e261eeb9c908bc9b0f45e4674faf629ac))
* **nav_display:** adds a head-up display of state estimates ([99f062a](https://github.com/cvilas/grape/commit/99f062a7fcbd1b3969d25f269649b50494aeca7d))
* **nav_interface:** defines samples and estimates for navigation ([360ce02](https://github.com/cvilas/grape/commit/360ce02d1259ceaa6bedcdd6025c5606720399ed))
* **nav_link:** carries state estimates to other hosts ([eda1910](https://github.com/cvilas/grape/commit/eda1910f6bc5f30e8edd04745b29710793bf3b7f))
* **rpi:** adds a navigation driver for the Sense HAT ([c79ca71](https://github.com/cvilas/grape/commit/c79ca7135e71a95feedce44f1a791f7444fdba89))


### Bug Fixes

* **all:** reviews all linter suppressions ([3779189](https://github.com/cvilas/grape/commit/37791890ea7d3a50b5038e0b8ff2afd843dfaedd))

## [1.4.1](https://github.com/cvilas/grape/compare/v1.4.0...v1.4.1) (2026-12-31)


### Bug Fixes

* **camera:** makes signal handlers safe in camera apps ([bacbe73](https://github.com/cvilas/grape/commit/bacbe733225710fc43eaeeacab0674b7ce259328))
* **external:** builds SDL from main to fix PipeWire camera capture ([3246913](https://github.com/cvilas/grape/commit/324691355e63df192589a54d503573c02dd5bb7b))
* **ipc:** corrects callback lifetime and simplifies the module ([4b39918](https://github.com/cvilas/grape/commit/4b39918751fe5adef029b1acd4967a25ccf33c8b))

## [1.4.0](https://github.com/cvilas/grape/compare/v1.3.0...v1.4.0) (2026-12-31)


### Features

* **gbs:** adds a tool to compare benchmarks between commits ([77cd263](https://github.com/cvilas/grape/commit/77cd26390fb1334a086e6bf950d8d5fad939dac2))


### Bug Fixes

* **rpi:** corrects and simplifies the Sense HAT drivers ([50afce0](https://github.com/cvilas/grape/commit/50afce0ad1a55d95a88c594b60e2523078e4c5aa))

## [1.3.0](https://github.com/cvilas/grape/compare/v1.2.0...v1.3.0) (2026-12-30)


### Features

* **script:** adds double to parsable configuration types ([#452](https://github.com/cvilas/grape/issues/452)) ([770190f](https://github.com/cvilas/grape/commit/770190fed5c1c761a874a78f950719bba0b99551))


### Bug Fixes

* **conio:** makes program options parse and round-trip values correctly ([#457](https://github.com/cvilas/grape/issues/457)) ([2dab3ef](https://github.com/cvilas/grape/commit/2dab3ef58a7e7f094d56bb9adae727b12c6b8f9b))
* **io:** reviews camera and joystick ([#465](https://github.com/cvilas/grape/issues/465)) ([7f12435](https://github.com/cvilas/grape/commit/7f12435a83145c1efe641a7c009f9a94a8679afb))
* **script:** makes configuration reads safe and exact ([#459](https://github.com/cvilas/grape/issues/459)) ([d06a487](https://github.com/cvilas/grape/commit/d06a487c3bf579469206f02169b81477c29620bf))

## [1.2.0](https://github.com/cvilas/grape/compare/v1.1.0...v1.2.0) (2026-12-29)


### Features

* **base:** adds owned SharedMemory regions ([#448](https://github.com/cvilas/grape/issues/448)) ([b83b203](https://github.com/cvilas/grape/commit/b83b2031d3179610eedba9d73d434c7801d19e0c))
* **realtime:** lets spmcq readers follow a writer restart ([#428](https://github.com/cvilas/grape/issues/428)) ([8044124](https://github.com/cvilas/grape/commit/8044124129b97054a7d0bce5c3906f61cc7d524a))


### Bug Fixes

* **base:** reject invalid shared memory sizes ([#446](https://github.com/cvilas/grape/issues/446)) ([508c8bb](https://github.com/cvilas/grape/commit/508c8bb3eba82572d7e465bf919bf9c2b0ef67e9))
* **log:** report a failing sink once, not on every flush ([#441](https://github.com/cvilas/grape/issues/441)) ([16ce9bc](https://github.com/cvilas/grape/commit/16ce9bcbfce7d32b4a4d773e2156f54e8922ba46))
* **serdes:** encodes bool as one byte under C++26 span rules ([5732b4d](https://github.com/cvilas/grape/commit/5732b4dee79bfcb8741c84b1c2471733d8ddc9bf))


### Performance Improvements

* **base:** reimplements FIFOBuffer using Dmitry Vyukov's algorithm ([#438](https://github.com/cvilas/grape/issues/438)) ([930693b](https://github.com/cvilas/grape/commit/930693bedd0e2c2874c23523702777c33f116aca))
* **clock:** wake followers only when a tick concerns them ([#419](https://github.com/cvilas/grape/issues/419)) ([4652537](https://github.com/cvilas/grape/commit/4652537d17466907e5954f2e3139c9a7ed7ac37d))
* **log:** speed up the log back end ([#426](https://github.com/cvilas/grape/issues/426)) ([7e3d93a](https://github.com/cvilas/grape/commit/7e3d93ad64dd2c5f4c435ba7fcde5d57c94ea0e9))

## [1.1.0](https://github.com/cvilas/grape/compare/v1.0.0...v1.1.0) (2026-12-12)


### Features

* **external:** updates lz4 ([309ef27](https://github.com/cvilas/grape/commit/309ef27ba1a2d404111d613b643d5eafa7509e0c))
* **external:** updates SDL to v3.4.22 ([41da708](https://github.com/cvilas/grape/commit/41da7084b7e2d7958963078c2d393a5d910c0683))


### Bug Fixes

* **docs:** updates broken links ([1ed0223](https://github.com/cvilas/grape/commit/1ed0223eb9af052d464047cebf08158ba4322360))
* **ipc:** resolve sanitizer test failures ([13ab981](https://github.com/cvilas/grape/commit/13ab981dac0430e5cd37ca5dc0aed542f842b024))
* **splat:** implements fps reporting ([85780e3](https://github.com/cvilas/grape/commit/85780e3a139d6e77a45c4edcf55439a557b7a695))

## [1.0.0](https://github.com/cvilas/grape/compare/v0.15.0...v1.0.0) (2026-11-28)


### ⚠ BREAKING CHANGES

* **splat:** simplifies module and speeds up sorting
* **splat:** renders on demand and reduces memory use
* **splat:** keeps precision of large PLY coordinates
* **splat:** supports point clouds

### Features

* **splat:** keeps precision of large PLY coordinates ([dfb6ed6](https://github.com/cvilas/grape/commit/dfb6ed6d46fe44328d87f3abd92717d69c29d986))
* **splat:** supports point clouds ([0ab45fb](https://github.com/cvilas/grape/commit/0ab45fb4e77080d763001b9955b7a36ab96969bd))


### Bug Fixes

* **realtime:** improves profiliing in the thread example program ([fc1b3ba](https://github.com/cvilas/grape/commit/fc1b3bab25fa61db1ff878befd61ef02a1175b4e))
* **splat:** fixes linter warnings and lists point clouds for performance testing ([efa2427](https://github.com/cvilas/grape/commit/efa2427455d32a9f5acaeaad4667f63b6b087784))


### Performance Improvements

* **splat:** draws point clouds as opaque, depth tested points ([8bf9f88](https://github.com/cvilas/grape/commit/8bf9f88768a299fe87a0fd8450f47105fe02d0f3))
* **splat:** renders on demand and reduces memory use ([a2bf5bf](https://github.com/cvilas/grape/commit/a2bf5bfb8ebe26faeb757e0862eacb90c2c85f2d))
* **splat:** uploads point clouds in a compact format ([5b95abc](https://github.com/cvilas/grape/commit/5b95abcbcf0acc6c0913e1944a8ac0f453817745))


### Code Refactoring

* **splat:** simplifies module and speeds up sorting ([080dcce](https://github.com/cvilas/grape/commit/080dcce61a184c062ee960dcc5de180181e24ddf))

## [0.15.0](https://github.com/cvilas/grape/compare/v0.14.1...v0.15.0) (2026-11-27)


### Features

* **linalg:** adds Transform::map() for batches of positions ([13c048a](https://github.com/cvilas/grape/commit/13c048afab655755b89b67462761baedc0057114))


### Performance Improvements

* **linalg:** vectorises batch point transforms ([e2a4213](https://github.com/cvilas/grape/commit/e2a421393299bcda63145229eaa17ca4bb59745c))

## [0.14.1](https://github.com/cvilas/grape/compare/v0.14.0...v0.14.1) (2026-11-24)


### Bug Fixes

* **base:** cleans up shared memory on failure ([437baf0](https://github.com/cvilas/grape/commit/437baf0884d370a5826b65bebb708d01ab908295))
* **ipc:** makes publisher move and thread safe ([687c939](https://github.com/cvilas/grape/commit/687c939b3ab56d0926599dd4507d3d203879cd60))
* **linalg:** simplifies code with deducing-this ([cf9a23e](https://github.com/cvilas/grape/commit/cf9a23ef9ca17243be40ee9c98f6d56f2fc46921))
* **log:** make periodic flushing interruptible ([98cae99](https://github.com/cvilas/grape/commit/98cae99aaef280541bd3ced81bf8abe696c64c0f))
* **realtime:** destroys pthread mutex attributes when done with it ([cc9c0ef](https://github.com/cvilas/grape/commit/cc9c0ef937d15e1d297b3d0e7262f150e9bd1183))
* **realtime:** reports mallopt failures accurately ([095ed20](https://github.com/cvilas/grape/commit/095ed20486824c653f9e202899f9c94714e7944e))

## [0.14.0](https://github.com/cvilas/grape/compare/v0.13.0...v0.14.0) (2026-11-22)

* **build:** sets baseline for CPU instruction sets ([6ff86d0](https://github.com/cvilas/grape/commit/6ff86d019ff3c5e9c035578d281b6531a3c61b80))
* **external:** pass arch setting to dependencies ([8e22c1f](https://github.com/cvilas/grape/commit/8e22c1f19fef4caeaaf820d9aca46b8e1ebdf1de))
* **linalg:** introduces linear algebra library ([a2895f7](https://github.com/cvilas/grape/commit/a2895f79afb4d331db1e96b71668451eb11243ee))
* **utils:** adds a macro for inlining functions ([29bfdab](https://github.com/cvilas/grape/commit/29bfdabbe56437f33e82a0f29cb65c16ec16fa28))
* **external:** patches SDL3 source_group prefix check ([9a7706d](https://github.com/cvilas/grape/commit/9a7706d68db07ad52f6abe7d95ba5d5563ccae46))
* **external:** works around a bug in SDL3 cmake scripts ([608919c](https://github.com/cvilas/grape/commit/608919c9ec18ff23005303b6f92bb843756d088b))
* **realtime:** adds seqlock memory fences to spmcq ([8856b16](https://github.com/cvilas/grape/commit/8856b1664f25c99773939b8d3a2b6c41f27ebb9d))
* **splat:** depends on linalg for maths ([4df5f72](https://github.com/cvilas/grape/commit/4df5f722ec6ae6288d9963406da3d1a66fa0d4c5))

## [0.13.0](https://github.com/cvilas/grape/compare/v0.12.0...v0.13.0) (2026-11-04)

* **external:** updates SDL to v3.4.20 ([06ea9e1](https://github.com/cvilas/grape/commit/06ea9e16c1ff7a1606d879edfaf3343531271b76))
* **build:** pins uv wheel build to the CMake-detected Python interpreter ([f2ec597](https://github.com/cvilas/grape/commit/f2ec5979f78ce5b4a5f5bebbaec645cb1f50b0e1))

## [0.12.0](https://github.com/cvilas/grape/compare/v0.11.0...v0.12.0) (2026-10-25)

* **gui:** packages imgui and implot separately ([4ecef5d](https://github.com/cvilas/grape/commit/4ecef5d0f3573e266b5188001e0e66f5f1acd177))

## [0.11.0](https://github.com/cvilas/grape/compare/v0.10.0...v0.11.0) (2026-10-17)

* **external:** updates catch2 to v3.16.1 ([a38757b](https://github.com/cvilas/grape/commit/a38757be81539993790b0ebacbd268a449069349))
* **splat:** introduces experimental gaussian splats viewer ([b351c1c](https://github.com/cvilas/grape/commit/b351c1c1925faba9e51191f1b01842ea092765ec))
* **docs:** fixes errors in install instructions ([4cb8731](https://github.com/cvilas/grape/commit/4cb873151f3301861475cab49109735f494f3335))
* **many:** supports CTAD properly ([4bc4472](https://github.com/cvilas/grape/commit/4bc4472804b29b825e9fe1ddea88ef25e159e7ea))

## [0.10.0](https://github.com/cvilas/grape/compare/v0.9.0...v0.2.0) (2026-10-03)

* **external:** updates SDL to v3.4.18 ([5442711](https://github.com/cvilas/grape/commit/5442711be4b75bb374bb29533098eedf1d811199))
* **toolchain:** upgrades llvm to v23 ([e45eed3](https://github.com/cvilas/grape/commit/e45eed35d225c08676e937b0da874371e4a4a73f))
* **toolchain:** updates minimum supported cmake version ([ff651ed](https://github.com/cvilas/grape/commit/ff651ed8fc27b9f662eb89a19a2b1cdc6b3ebf8b))
* **ci:** linter validates formatting of every commit message, not just PR title ([b5b7b18](https://github.com/cvilas/grape/commit/b5b7b18c3f9e5bf229276fcf76253545056b1214))
* **external:** Updates Catch2 ([79db5a6](https://github.com/cvilas/grape/commit/79db5a62e8c62abe30f017d470f556a70f6db5d8))
* **external:** Updates nanobind ([ecd24f4](https://github.com/cvilas/grape/commit/ecd24f4e1e1c318a6237441e83631d1eca9098af))
* **all:** Annotate a few branches with [[unlikely]] ([f6d02c4](https://github.com/cvilas/grape/commit/f6d02c4601378ca8b793f5c65ab449d04fd9d5eb))
* **ci:** Updates cache on merge to main branch ([3aad941](https://github.com/cvilas/grape/commit/3aad941ade044ac7eca3bd0e824b8e06dcc722c2))
* **external:** Updates nanobind ([156e043](https://github.com/cvilas/grape/commit/156e043894f68d7f66a38629c723e89788761623))
* **build:** Simplifies nanobind integration ([7c6ca55](https://github.com/cvilas/grape/commit/7c6ca55f2ead72a259b59dd40c71f359a6e08aeb))
* **joystick:** Passes a POD type as a copy not a reference ([dba5b95](https://github.com/cvilas/grape/commit/dba5b95a8fd11e70a89b2d831992b84b7fdca2c1))
* **probe:** Simplifies an accumulation loop ([b058942](https://github.com/cvilas/grape/commit/b058942fa5da826cf741f29e5e0c6f1715dd2961))
* **serdes:** Improves benchmarking ([cbae3aa](https://github.com/cvilas/grape/commit/cbae3aa1452bf8a5ced7a9cbfe6ae16e3b87b792))
* **base:** Disallows string construction from nullptr ([495b9c3](https://github.com/cvilas/grape/commit/495b9c31ff1fd96fb702cd4f6851b77248ff787b))
* **external:** Updates nanobind and ftxui ([51165e9](https://github.com/cvilas/grape/commit/51165e9f5d8681114c4d69ba87b359c0b3df4510))
* **ci:** move release-please metadata out of workflows ([15166fb](https://github.com/cvilas/grape/commit/15166fbc1ec9a8fe563cc6ee1d71ce7a17315166))
* **serdes:** Renames a concept to clarify its scope ([02f0cb0](https://github.com/cvilas/grape/commit/02f0cb0286fb4b8eed202a94172d4c9eb0f8c05b))
* **sereds:** Introduces automatic serialisation and deserialisation ([f89b503](https://github.com/cvilas/grape/commit/f89b5037cc9562a731400358f4c10a7016e12701))
* **external:** Updates ftxui ([8f1e0fe](https://github.com/cvilas/grape/commit/8f1e0fe1040fb7b23de2e7e23d2f15dedc8221e8))
* **external:** Updates SDL ([992bbfe](https://github.com/cvilas/grape/commit/992bbfe8f6492d9b95b355689e60c981e078771a))
* **build:** Adds to flag to programmatically indicate independent modules ([263a2a2](https://github.com/cvilas/grape/commit/263a2a27a6d64de10f9d0a34b6cfd3fc9ca9bfee))
* **ipc:** Creates serialiser once in publisher ([1e3cf2a](https://github.com/cvilas/grape/commit/1e3cf2a7abaf99203718f7beb6c2d0919955581d))
* **serdes:** Removes manual serdes across the board ([6325ab4](https://github.com/cvilas/grape/commit/6325ab42dcf1fe4685c6d355125a9f2bf47d057c))

## [0.2.0](https://github.com/cvilas/grape/compare/v0.1.19...v0.2.0) (2026-08-01)

* **build:** Introduces sematic versioning ([ab43f6a](https://github.com/cvilas/grape/commit/ab43f6a6a79d7405a954f9fcaa7273e9df9fa4d3))
* **external:** Updates Catch2 ([e8310f8](https://github.com/cvilas/grape/commit/e8310f842503ccf2af1f5293f84242eb06c81a7e))
