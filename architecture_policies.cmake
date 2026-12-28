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

# The contract of a card does not depend on how bridges are connected, or on how
# audio is carried. That is what lets other transports use the same cards.
arch_policy(SUBSYSTEM card MAY_NOT_REACH wire audio FAIL
    BECAUSE "a card is defined by its contract, not by a transport or by audio frames"
    INSTEAD "Put what both need in contract, or let bridge pass it in"
)
