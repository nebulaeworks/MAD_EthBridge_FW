# What good architecture means for this project. cmake/docs/architecture.md lists
# the rules.

arch_preset(recommended)

# The library also runs on microcontrollers, and tests run it on simulated time.
arch_group(portable SUBSYSTEMS mad_bridge)
arch_policy(GROUP portable MAY_NOT_REACH std_heap std_io std_threads std_time FAIL
    BECAUSE "it has to run on a microcontroller, and on simulated time in tests"
    INSTEAD "Have the caller pass it in, or return an action for the caller"
)
arch_policy(GROUP portable HEADERS_COMPILE_AS_CXX FAIL)
