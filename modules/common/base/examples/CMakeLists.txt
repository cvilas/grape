# =================================================================================================
# Copyright (C) 2023 GRAPE Contributors
# =================================================================================================

define_module_example(NAME exception_example SOURCES exception_example.cpp)
define_module_example(NAME mpscq_example SOURCES mpscq_example.cpp)
define_module_bench(NAME mpscq_bench SOURCES mpscq_bench.cpp)
define_module_example(NAME string_example SOURCES string_example.cpp)
define_module_example(NAME error_example SOURCES error_example.cpp)
define_module_example(NAME wall_timer_example SOURCES wall_timer_example.cpp)
define_module_example(NAME shm_futex_example SOURCES shm_futex_example.cpp)
define_module_bench(NAME shared_memory_bench SOURCES shared_memory_bench.cpp)
