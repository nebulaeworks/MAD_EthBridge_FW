/**
 * @file
 * @test
 * One bridge that hears others played by hand: which state it takes over,
 * and which ones it refuses. These are cases that depend on exact timing,
 * so a whole simulated system rarely gets into them.
 */

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <set>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/inside.h"

#include "bench.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_coordination Coordination
 * @ingroup mad_bridge_test_unit
 * @{
 */

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that missed the last change before its coordinator was
 * lost, and another that did not}
 * @WHEN{It takes over}
 * @THEN{It fetches the newer state first, and publishes that as its own}
 * @END_SCENARIO
 */
TEST_CASE("A new coordinator takes over the newest state") {
    GIVEN("a bridge that missed the last change before the coordinator died") {
        Bench bench;
        const auto older = make_state({5, 1, old_id}, 111);
        const auto newer = make_state({5, 2, old_id}, 222);
        bench.hear_coordinator(*older);
        bench.answer_first_request(*older);
        bench.run_for(2 * second);
        bench.hear_coordinator(*older);
        bench.sent.clear();
        bench.run_for(755 * ms);
        bench.hear_bridge(peer_id, old_id, newer->version);
        while (!mad_bridge_is_coordinator(bench.bridge.get())) {
            bench.hear_bridge(peer_id, old_id, newer->version);
            bench.run_for(1 * ms);
        }
        const auto requests = bench.requests();
        REQUIRE(requests.size() == 1);
        REQUIRE(requests[0][5] == peer_id.bytes[5]);

        WHEN("the other bridge replies") {
            bench.send_state(*newer,
                             {peer_id, own_id, request_id(requests[0])});
            bench.run_for(1 * ms);

            THEN("the newer state is published as its own") {
                REQUIRE(bench.held().network_time_us == 222);
                REQUIRE(bench.held().version.generation == 6);
                REQUIRE(bench.held().version.change == 1);
                REQUIRE(mad_bridge_id_compare(bench.held().version.coordinator,
                                              own_id) == 0);
            }
        }

        WHEN("part of its reply is lost") {
            const auto longer = make_long_state(newer->version, 222);
            bench.send_part(*longer, {peer_id, own_id, request_id(requests[0])},
                            0);
            bench.run_for(101 * ms);
            const auto again = bench.requests();
            REQUIRE(again.size() == 2);
            REQUIRE(request_id(again[1]) != request_id(again[0]));
            bench.send_state(*longer, {peer_id, own_id, request_id(again[1])});
            bench.run_for(1 * ms);

            THEN("it asks again, and still takes over the newer state") {
                REQUIRE(bench.held().network_time_us == 222);
                REQUIRE(bench.held().version.generation == 6);
            }
        }

        WHEN("part of every reply is lost") {
            const auto longer = make_long_state(newer->version, 222);
            for (std::size_t i = 0; i < 4; ++i) {
                const auto tries = bench.requests();
                REQUIRE(tries.size() == i + 1);
                bench.send_part(*longer,
                                {peer_id, own_id, request_id(tries[i])}, 0);
                bench.run_for(101 * ms);
            }

            THEN("it tries four times and then uses what it has") {
                REQUIRE(bench.requests().size() == 4);
                REQUIRE(bench.held().network_time_us == 111);
                REQUIRE(bench.held().version.generation == 6);
            }
        }

        WHEN("a reply to some other request arrives") {
            bench.send_state(*newer, {peer_id, own_id,
                                      static_cast<std::uint16_t>(
                                          request_id(requests[0]) + 7)});

            THEN("it is ignored") {
                REQUIRE(bench.held().network_time_us == 111);
            }
        }

        WHEN("the other bridge never replies") {
            bench.run_for(200 * ms);

            THEN("it tries four times and then uses what it has") {
                const auto tries = bench.requests();
                REQUIRE(tries.size() == 4);
                for (std::size_t i = 1; i < tries.size(); ++i) {
                    REQUIRE(request_id(tries[i]) != request_id(tries[i - 1]));
                }
                REQUIRE(bench.held().network_time_us == 111);
                REQUIRE(bench.held().version.generation == 6);
            }
        }

        WHEN("the other bridge has no state after all") {
            const mad_state_envelope envelope{peer_id, own_id,
                                              request_id(requests[0])};
            Frame frame(MAD_CONTROL_FRAME_MAX);
            frame.resize(mad_write_no_state_frame(&envelope, frame.data()));
            bench.deliver(frame);
            bench.run_for(1 * ms);

            THEN("it uses what it has at once") {
                REQUIRE(bench.requests().size() == 1);
                REQUIRE(bench.held().version.generation == 6);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator}
 * @WHEN{A bridge that follows it holds a state that looks newer}
 * @THEN{It publishes its own under a higher generation}
 * @END_SCENARIO
 */
TEST_CASE("A coordinator outranks every state its followers hold") {
    GIVEN("a coordinator that has published a state") {
        Bench bench;
        bench.run_for(3 * second);
        REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));
        // Make its state established, so that it does not simply take over
        // the follower's.
        bench.bridge->store.current.is_new = false;
        REQUIRE(bench.held().version.generation == 1);

        WHEN("a follower holds one that it made before it restarted") {
            bench.hear_bridge(peer_id, own_id, {9, 4, own_id});
            bench.run_for(100 * ms);

            THEN("it publishes its own as the next generation") {
                REQUIRE(bench.held().version.generation == 10);
                REQUIRE(bench.requests().empty());
            }
        }

        WHEN("a follower holds one with the same numbers from before that") {
            mad_state_version before = bench.held().version;
            ++before.session;
            bench.hear_bridge(peer_id, own_id, before);
            bench.run_for(100 * ms);

            THEN("it notices that the two are different") {
                REQUIRE(bench.held().version.generation == 2);
                REQUIRE(bench.requests().empty());
            }
        }

        WHEN("a follower holds one from another coordinator") {
            bench.hear_bridge(peer_id, own_id, {1, 1, old_id});
            bench.run_for(100 * ms);

            THEN("equal generations are not enough") {
                REQUIRE(bench.held().version.generation == 2);
            }
        }

        WHEN("followers hold ones that go up to the largest generation") {
            bench.hear_bridge(peer_id, own_id, {0x80000000, 1, old_id});
            bench.run_for(100 * ms);
            REQUIRE(bench.held().version.generation == 0x80000001);
            bench.hear_bridge(peer_id, own_id, {UINT32_MAX, 1, old_id});
            bench.run_for(100 * ms);

            THEN("it starts again at 1, because 0 means no state") {
                REQUIRE(bench.held().version.generation == 1);
            }
        }

        WHEN("a follower holds one from just before the numbers start again") {
            bench.hear_bridge(peer_id, own_id, {UINT32_MAX, 1, old_id});
            bench.run_for(100 * ms);

            THEN("its own is already higher") {
                REQUIRE(bench.held().version.generation == 1);
            }
        }

        WHEN("a follower has not caught up yet") {
            bench.hear_bridge(peer_id, own_id, {});
            bench.run_for(100 * ms);

            THEN("the generation stays") {
                REQUIRE(bench.held().version.generation == 1);
            }
        }
    }
}

namespace {

/**
 * Delivers a BRIDGE message of a newer protocol version, which makes a
 * coordinator of this version give way until that bridge has gone.
 *
 * @param bench The bridge under test.
 * @param from Who sends it.
 */
void hear_newer_version(Bench &bench, mad_bridge_id from) {
    mad_bridge_message message{};
    message.sender = {from, true, true, false, false};
    Frame frame(MAD_BRIDGE_FRAME_SIZE);
    mad_write_bridge_frame(&message, frame.data());
    frame[14] = MAD_PROTOCOL_VERSION + 1;
    bench.deliver(frame);
}

/**
 * Makes a coordinator give way, even if it has a follower, by delivering a
 * BRIDGE message of a newer version from as many bridges.
 *
 * @param bench The bridge under test.
 */
void give_way(Bench &bench) {
    hear_newer_version(bench, {{0x02, 0, 0, 0, 0, 7}});
    hear_newer_version(bench, {{0x02, 0, 0, 0, 0, 8}});
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator that has published a state}
 * @WHEN{It gives way to another bridge, and later takes over again}
 * @THEN{Its state has a higher generation than any before, whether the
 * highest was heard or was its own}
 * @END_SCENARIO
 */
TEST_CASE("A coordinator that returns numbers its states above all before") {
    GIVEN("a coordinator that has published a state") {
        Bench bench;
        bench.run_for(3 * second);
        REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));
        bench.bridge->store.current.is_new = false;
        REQUIRE(bench.held().version.generation == 1);

        WHEN("its own was the highest generation") {
            mad_state_version before = bench.held().version;
            ++before.session;
            bench.hear_bridge(peer_id, own_id, before);
            bench.run_for(100 * ms);
            REQUIRE(bench.held().version.generation == 2);
            give_way(bench);
            REQUIRE_FALSE(mad_bridge_is_coordinator(bench.bridge.get()));
            bench.run_for(10 * second);
            REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));

            THEN("the next one is higher still") {
                REQUIRE(bench.held().version.generation == 3);
            }
        }

        WHEN("a higher one was heard while it was a follower") {
            give_way(bench);
            REQUIRE_FALSE(mad_bridge_is_coordinator(bench.bridge.get()));
            bench.hear_bridge(peer_id, {}, {9, 4, old_id});
            bench.run_for(10 * second);
            REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));

            THEN("the next one follows that") {
                REQUIRE(bench.held().version.generation == 10);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that follows a coordinator}
 * @WHEN{States arrive that it should not take}
 * @THEN{It keeps the one it has}
 * @END_SCENARIO
 */
TEST_CASE("A follower never goes back to an older state") {
    GIVEN("a bridge that follows a coordinator") {
        Bench bench;
        const auto state = make_state({5, 2, old_id}, 222);
        bench.hear_coordinator(*state);
        REQUIRE(bench.held().network_time_us == 222);

        WHEN("an older state from the same coordinator arrives late") {
            bench.send_state(*make_state({5, 1, old_id}, 111), {old_id, {}, 0});

            THEN("it is ignored") {
                REQUIRE(bench.held().network_time_us == 222);
            }
        }

        WHEN("a bridge that it does not follow sends a state") {
            bench.send_state(*make_state({8, 1, peer_id}, 333),
                             {peer_id, {}, 0});

            THEN("it is ignored") {
                REQUIRE(bench.held().network_time_us == 222);
            }
        }

        WHEN("the coordinator announces a state that never arrives") {
            bench.hear_announcement(*make_state({5, 3, old_id}, 333));
            bench.run_for(99 * ms);
            REQUIRE(bench.requests().empty());
            bench.run_for(12 * ms);

            THEN("it asks for it after 100 ms") {
                REQUIRE(bench.requests().size() == 1);
                REQUIRE(bench.requests()[0][5] == old_id.bytes[5]);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that holds a chosen state}
 * @WHEN{It starts to follow a coordinator whose state is not chosen}
 * @THEN{It keeps its own for 1 s, or until the coordinator's is chosen}
 * @END_SCENARIO
 */
TEST_CASE("A follower keeps a chosen state for a second") {
    GIVEN("a bridge with a chosen state that starts to follow another") {
        Bench bench;
        const auto chosen = make_state({5, 1, old_id}, 111);
        chosen->is_chosen = true;
        const auto untouched = make_state({6, 1, peer_id}, 222);
        bench.hear_coordinator(*chosen);
        bench.run_for(100 * ms);
        bench.hear_announcement(*untouched);
        bench.hear_bridge(old_id, peer_id, chosen->version, true);
        REQUIRE(
            mad_bridge_id_compare(mad_election_follows(&bench.bridge->election),
                                  peer_id) == 0);

        WHEN("it is sent that state again and again") {
            for (int i = 0; i < 9; ++i) {
                bench.hear_coordinator(*untouched);
                bench.run_for(100 * ms);
            }
            bench.run_for(99 * ms);
            bench.hear_coordinator(*untouched);
            const std::uint16_t before = bench.held().network_time_us;
            bench.run_for(1 * ms);
            bench.hear_coordinator(*untouched);

            THEN("it takes it after 1 s") {
                REQUIRE(before == 111);
                REQUIRE(bench.held().network_time_us == 222);
                REQUIRE(bench.requests().empty());
            }
        }

        WHEN("it only hears of that state") {
            for (int i = 0; i < 4; ++i) {
                bench.hear_announcement(*untouched);
                bench.run_for(250 * ms);
            }
            bench.hear_announcement(*untouched);
            const std::size_t before = bench.requests().size();
            bench.run_for(111 * ms);

            THEN("it asks for it after 1 s") {
                REQUIRE(before == 0);
                REQUIRE(bench.requests().size() == 1);
                REQUIRE(bench.requests()[0][5] == peer_id.bytes[5]);
            }
        }

        WHEN("the coordinator takes over a chosen state") {
            const auto other = make_state({6, 2, peer_id}, 333);
            other->is_chosen = true;
            bench.send_state(*other, {peer_id, {}, 0});

            THEN("it takes that at once") {
                REQUIRE(bench.held().network_time_us == 333);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that is receiving a state in three parts}
 * @WHEN{The parts arrive slowly, or one of them is lost}
 * @THEN{It asks for the state 100 ms after the last part that arrived}
 * @END_SCENARIO
 */
TEST_CASE("A bridge waits 100 ms after each part of a state") {
    GIVEN("a bridge that is receiving a state in three parts") {
        Bench bench;
        const mad_state_envelope to_all{old_id, {}, 0};
        const auto next = make_long_state({5, 3, old_id}, 333);
        const auto first = make_state({5, 2, old_id}, 222);
        bench.hear_coordinator(*first);
        bench.answer_first_request(*first);
        bench.send_part(*next, to_all, 0);
        bench.run_for(80 * ms);
        bench.send_part(*next, to_all, 1);
        bench.run_for(80 * ms);
        REQUIRE(bench.requests().empty());

        WHEN("the last part arrives 80 ms after the second") {
            bench.send_part(*next, to_all, 2);
            bench.run_for(200 * ms);

            THEN("it holds the state without having asked for it") {
                REQUIRE(bench.held().network_time_us == 333);
                REQUIRE(bench.requests().empty());
            }
        }

        WHEN("an earlier part is repeated") {
            bench.send_part(*next, to_all, 0);
            bench.run_for(99 * ms);

            THEN("the wait starts again") {
                REQUIRE(bench.requests().empty());
                bench.run_for(12 * ms);
                REQUIRE(bench.requests().size() == 1);
            }
        }

        WHEN("the last part never arrives") {
            bench.run_for(19 * ms);
            REQUIRE(bench.requests().empty());
            bench.run_for(12 * ms);
            auto requests = bench.requests();
            REQUIRE(requests.size() == 1);

            THEN("it waits as long for each part of the reply") {
                const mad_state_envelope reply{old_id, own_id,
                                               request_id(requests[0])};
                for (std::uint8_t part = 0; part < 2; ++part) {
                    bench.send_part(*next, reply, part);
                    bench.run_for(99 * ms);
                    REQUIRE(bench.requests().size() == 1);
                }
                bench.run_for(1 * ms);
                requests = bench.requests();
                REQUIRE(requests.size() == 2);
                REQUIRE(bench.held().network_time_us == 222);
                bench.send_state(*next,
                                 {old_id, own_id, request_id(requests[1])});
                REQUIRE(bench.held().network_time_us == 333);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator whose state is established, but not chosen}
 * @WHEN{It hears a bridge that holds a chosen one}
 * @THEN{It takes that over if it lists every card that is there, and there is
 * room for it}
 * @END_SCENARIO
 */
TEST_CASE("A coordinator takes over a chosen state that suits it") {
    GIVEN("a coordinator with a card in its system") {
        Bench bench;
        constexpr std::uint16_t card_id = 0x0042;
        constexpr mad_bridge_id absent_id{{0x02, 0, 0, 0, 1, 0}};
        // Long enough that it no longer waits for bridges to be heard.
        bench.run_for(6 * second);
        bench.hear_card(peer_id);
        bench.run_for(300 * ms);
        bench.bridge->store.current.is_new = false;
        REQUIRE(bench.held().card_count == 1);
        const auto chosen = make_state({9, 1, old_id}, 333);
        chosen->is_chosen = true;
        // Has it hear of the chosen state, and sends that if it asks.
        const auto offer = [&bench](const mad_state &state) {
            bench.hear_bridge(old_id, own_id, state.version, true);
            bench.run_for(50 * ms);
            const auto requests = bench.requests();
            REQUIRE(requests.size() == 1);
            REQUIRE(requests[0][5] == old_id.bytes[5]);
            bench.send_state(state, {old_id, own_id, request_id(requests[0])});
            bench.run_for(50 * ms);
        };
        const auto keeps_its_own = [&](const mad_state &state) {
            bench.hear_bridge(old_id, own_id, state.version, true);
            bench.run_for(200 * ms);
            return mad_bridge_is_coordinator(bench.bridge.get()) &&
                   !bench.held().is_chosen && bench.requests().size() == 1;
        };

        WHEN("the chosen state lists that card, and another") {
            add_card(*chosen, peer_id, card_id);
            add_card(*chosen, absent_id, card_id);
            offer(*chosen);

            THEN("it publishes that as its own, handles and all") {
                REQUIRE(bench.held().network_time_us == 333);
                REQUIRE(bench.held().is_chosen);
                REQUIRE(bench.held().version.generation == 10);
                REQUIRE(bench.held().cards[0].handle.value == 0x701);
                REQUIRE(bench.held().cards[0].ready);
            }

            THEN("it gives the other card's bridge 3 s to be heard") {
                REQUIRE(bench.held().cards[1].present);
                bench.run_for(3100 * ms);
                REQUIRE_FALSE(bench.held().cards[1].present);
            }
        }

        WHEN("the chosen state lists a different card in its place") {
            add_card(*chosen, peer_id, card_id + 1);
            offer(*chosen);

            THEN("it keeps its own, and does not ask again") {
                REQUIRE(keeps_its_own(*chosen));
            }
        }

        WHEN("the chosen state lists only another card") {
            add_card(*chosen, absent_id, card_id);
            offer(*chosen);

            THEN("it keeps its own") { REQUIRE(keeps_its_own(*chosen)); }
        }

        WHEN("the card that the chosen state does not list has gone") {
            bench.run_for(4 * second);
            REQUIRE_FALSE(bench.held().cards[0].present);
            offer(*chosen);

            THEN("it takes over the chosen state") {
                REQUIRE(bench.held().network_time_us == 333);
            }
        }

        WHEN("the card that the chosen state does not list never answered") {
            mad_bridge_message message{};
            message.sender.id = absent_id;
            message.sender.has_card = true;
            message.abilities.capacity = MAD_CAPACITY;
            message.faults = 1 << MAD_FAULT_NO_ANSWER;
            Frame frame(MAD_BRIDGE_FRAME_SIZE);
            mad_write_bridge_frame(&message, frame.data());
            bench.deliver(frame);
            bench.run_for(300 * ms);
            REQUIRE(bench.held().card_count == 2);
            add_card(*chosen, peer_id, card_id);
            offer(*chosen);

            THEN("it takes over the chosen state, and adds that card") {
                REQUIRE(bench.held().network_time_us == 333);
                REQUIRE(bench.held().card_count == 2);
            }
        }

        WHEN("the chosen state is too large for another bridge") {
            const auto large = make_long_state({9, 1, old_id}, 333);
            large->is_chosen = true;
            large->cards[0].bridge = peer_id;
            large->cards[0].card.id = card_id;
            bench.hear_card(peer_id, 1);
            offer(*large);

            THEN("it keeps its own") { REQUIRE(keeps_its_own(*large)); }
        }

        WHEN("its own state is chosen as well") {
            bench.bridge->store.current.is_chosen = true;
            add_card(*chosen, peer_id, card_id);
            bench.hear_bridge(old_id, own_id, chosen->version, true);
            bench.run_for(100 * ms);

            THEN("it does not even ask") {
                REQUIRE(bench.requests().empty());
                REQUIRE(bench.held().network_time_us == 0);
            }
        }
    }

    GIVEN("a coordinator with a CAPACITY of 1") {
        Bench bench(1);
        bench.run_for(3 * second);
        bench.bridge->store.current.is_new = false;

        WHEN("the chosen state is too large for it") {
            const auto large = make_long_state({9, 1, old_id}, 333);
            large->is_chosen = true;
            bench.hear_bridge(old_id, own_id, large->version, true);
            bench.run_for(50 * ms);
            REQUIRE(bench.requests().size() == 1);
            bench.send_state(*large,
                             {old_id, own_id, request_id(bench.requests()[0])});
            bench.hear_bridge(old_id, own_id, large->version, true);
            bench.run_for(200 * ms);

            THEN("it stays coordinator, and keeps its own") {
                REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));
                REQUIRE_FALSE(bench.held().is_chosen);
                REQUIRE(bench.requests().size() == 1);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator that hears a bridge of another system}
 * @WHEN{That bridge follows its own coordinator, and later this one}
 * @THEN{Its card is only listed once it follows this one}
 * @END_SCENARIO
 *
 * @internal
 * Otherwise a coordinator that is about to stop would add the cards of the
 * other system to a chosen state, which would then seem to suit it.
 */
TEST_CASE("A coordinator does not list the cards of another system") {
    GIVEN("a coordinator") {
        Bench bench;
        bench.run_for(3 * second);
        REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));

        WHEN("it hears a card whose bridge follows another coordinator") {
            bench.hear_card(peer_id, MAD_CAPACITY, old_id);
            bench.run_for(300 * ms);
            const std::uint16_t before = bench.held().card_count;
            bench.hear_card(peer_id, MAD_CAPACITY, own_id);
            bench.run_for(300 * ms);

            THEN("it lists the card once that bridge follows it instead") {
                REQUIRE(before == 0);
                REQUIRE(bench.held().card_count == 1);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator with a follower}
 * @WHEN{They cannot hear each other for a while, and then it hears a frame
 * that does not say who the follower follows now}
 * @THEN{It no longer counts that one as a follower}
 * @END_SCENARIO
 *
 * @internal
 * The number of followers can decide which of two coordinators stays, so a
 * coordinator that returns must not count those it has lost.
 */
TEST_CASE("A coordinator that returns does not count its old followers") {
    GIVEN("a coordinator with a follower") {
        Bench bench;
        bench.run_for(3 * second);
        bench.hear_bridge(peer_id, own_id, {});
        // How many followers it announces, after a PTP frame from the other.
        const auto announced = [&bench] {
            Frame ptp(60);
            std::ranges::copy(peer_id.bytes, ptp.begin() + 6);
            ptp[12] = 0x88;
            ptp[13] = 0xF7;
            bench.deliver(ptp);
            bench.sent.clear();
            bench.run_for(250 * ms);
            const auto found =
                std::ranges::find_if(bench.sent, [](const Frame &frame) {
                    return frame[16] == MAD_MESSAGE_COORDINATOR;
                });
            REQUIRE(found != bench.sent.end());
            mad_coordinator_message message{};
            REQUIRE(mad_read_coordinator_message(
                found->data() + 22, MAD_COORDINATOR_MESSAGE_SIZE, &message));
            return message.followers;
        };
        REQUIRE(announced() == 2);

        WHEN("its link has been down for a moment") {
            mad_bridge_set_link(bench.bridge.get(), {bench.now}, false);
            bench.run_for(1 * second);
            mad_bridge_set_link(bench.bridge.get(), {bench.now}, true);

            THEN("it only counts itself") { REQUIRE(announced() == 1); }
        }

        WHEN("the other has been silent for longer than 3 s") {
            bench.run_for(4 * second);

            THEN("it only counts itself") { REQUIRE(announced() == 1); }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge with a chosen state whose coordinator is lost}
 * @WHEN{It takes over, and hears of a newer state that is not chosen}
 * @THEN{It keeps its own only if that lists every card in the newer one}
 * @END_SCENARIO
 */
TEST_CASE("A new coordinator does not give up a chosen state lightly") {
    GIVEN("a bridge with a chosen state that takes over") {
        Bench bench;
        const auto chosen = make_state({5, 1, old_id}, 111);
        chosen->is_chosen = true;
        add_card(*chosen, old_id, 0x0042);
        const auto untouched = make_state({6, 1, old_id}, 222);
        bench.hear_coordinator(*chosen);
        bench.run_for(2 * second);
        bench.hear_coordinator(*chosen);
        bench.run_for(755 * ms);
        while (!mad_bridge_is_coordinator(bench.bridge.get())) {
            // Until then, it still asks the lost one for card settings.
            bench.sent.clear();
            bench.hear_bridge(peer_id, {}, untouched->version);
            bench.run_for(1 * ms);
        }
        const auto requests = bench.requests();
        REQUIRE(requests.size() == 1);
        const mad_state_envelope reply{peer_id, own_id,
                                       request_id(requests[0])};

        WHEN("the newer state lists the same card") {
            add_card(*untouched, old_id, 0x0042);
            bench.send_state(*untouched, reply);
            bench.hear_bridge(peer_id, {}, untouched->version);
            bench.run_for(100 * ms);

            THEN("it publishes its own, and does not ask again") {
                REQUIRE(bench.held().network_time_us == 111);
                REQUIRE(bench.held().is_chosen);
                REQUIRE(bench.held().version.generation == 7);
                REQUIRE(bench.requests().size() == 1);
            }
        }

        WHEN("the newer state lists a card that the chosen one does not") {
            add_card(*untouched, peer_id, 0x0042);
            add_card(*untouched, old_id, 0x0042);
            bench.send_state(*untouched, reply);
            bench.run_for(100 * ms);

            THEN("it publishes the newer one") {
                REQUIRE(bench.held().network_time_us == 222);
                REQUIRE_FALSE(bench.held().is_chosen);
                REQUIRE(bench.held().version.generation == 7);
                REQUIRE(bench.requests().size() == 1);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that follows a coordinator and is synchronised}
 * @WHEN{A state arrives with a time to apply it}
 * @THEN{It waits for that time, unless it has passed or is too far ahead}
 * @END_SCENARIO
 */
TEST_CASE("A state takes effect at its time") {
    GIVEN("a bridge whose shared time is a year ahead of its own") {
        Bench bench;
        constexpr std::uint64_t year = 365ULL * 24 * 3600 * second;
        const auto first = make_state({5, 1, old_id}, 111);
        bench.hear_coordinator(*first);
        mad_bridge_set_clock(bench.bridge.get(), {bench.now},
                             {year + bench.now}, true);
        const auto next = make_state({5, 2, old_id}, 222);

        WHEN("the next state applies in 200 ms") {
            next->apply_at.ns = year + bench.now + 200 * ms;
            bench.hear_coordinator(*next);
            bench.run_for(199 * ms);
            REQUIRE(bench.held().network_time_us == 222);
            REQUIRE(bench.bridge->store.current.network_time_us == 111);
            bench.run_for(1 * ms);

            THEN("it takes effect then and not before") {
                REQUIRE(bench.bridge->store.current.network_time_us == 222);
            }
        }

        WHEN("its time has passed") {
            next->apply_at.ns = year + bench.now - 1;
            bench.hear_coordinator(*next);

            THEN("it takes effect at once") {
                REQUIRE(bench.bridge->store.current.network_time_us == 222);
            }
        }

        WHEN("its time is more than 1 s ahead") {
            next->apply_at.ns = year + bench.now + second + 1;
            bench.hear_coordinator(*next);

            THEN("the clocks do not agree and it takes effect at once") {
                REQUIRE(bench.bridge->store.current.network_time_us == 222);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that has heard as many others as it can keep track of}
 * @WHEN{It hears another}
 * @THEN{That one takes the place of the one that has been gone for longest,
 * or else of one that matters less}
 * @END_SCENARIO
 */
TEST_CASE("A new bridge takes the place of one that has gone") {
    GIVEN("a bridge whose list of others is full") {
        Bench bench;
        const auto other = [](std::size_t number) {
            return mad_bridge_id{
                {0x02, 0, 0, 0, 1, static_cast<std::uint8_t>(number)}};
        };
        for (std::size_t i = 0; i < MAD_PEERS_MAX; ++i) {
            bench.hear_bridge(other(i), {}, {});
            bench.run_for(1 * ms);
        }
        const auto knows = [&bench](mad_bridge_id id) {
            return mad_peers_get(&bench.bridge->peers, id) != nullptr;
        };

        WHEN("it hears another while they are all present") {
            bench.hear_bridge(peer_id, {}, {});

            THEN("there is no room for it") {
                REQUIRE_FALSE(knows(peer_id));
                REQUIRE(knows(other(0)));
            }
        }

        WHEN("it hears one with a card while they are all present") {
            bench.hear_card(peer_id);

            THEN("that one takes the place of one without a card") {
                REQUIRE(knows(peer_id));
                REQUIRE_FALSE(knows(other(0)));
                REQUIRE(knows(other(1)));
            }

            THEN("the one it replaced does not come back") {
                bench.hear_bridge(other(0), {}, {});
                REQUIRE_FALSE(knows(other(0)));
            }
        }

        WHEN("it hears a coordinator while they are all present") {
            const auto state = make_state({5, 1, old_id}, 111);
            bench.hear_coordinator(*state);

            THEN("it follows that one, and keeps it when more cards appear") {
                REQUIRE(bench.held().network_time_us == 111);
                for (std::uint8_t i = 0; i < 100; ++i) {
                    bench.hear_card({{0x02, 0, 0, 0, 2, i}});
                }
                REQUIRE(knows(old_id));
            }
        }

        WHEN("it hears another after all but the first have gone") {
            bench.run_for(2 * second);
            bench.hear_bridge(other(0), {}, {});
            bench.run_for(2 * second);
            bench.hear_bridge(peer_id, {}, {});

            THEN("the second one, gone for longest, makes room") {
                REQUIRE(knows(peer_id));
                REQUIRE(knows(other(0)));
                REQUIRE_FALSE(knows(other(1)));
                REQUIRE(knows(other(2)));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge whose list of others is full, with a note kept about each}
 * @WHEN{Another bridge takes the place of one in the list}
 * @THEN{It does not get what was noted about the one before, and the notes
 * about the others stay}
 * @END_SCENARIO
 */
TEST_CASE("A new bridge does not inherit the notes of the one it replaced") {
    GIVEN("a bridge whose list of others is full, with a note about each") {
        Bench bench;
        const auto other = [](std::size_t number) {
            return mad_bridge_id{
                {0x02, 0, 0, 0, 1, static_cast<std::uint8_t>(number)}};
        };
        mad_coordinator &coordinator = bench.bridge->coordinator;
        for (std::size_t i = 0; i < MAD_PEERS_MAX; ++i) {
            bench.hear_bridge(other(i), {}, {});
            bench.run_for(1 * ms);
            coordinator.notes[i] = {other(i), MAD_PLACE_IN, true, {7 * second}};
        }
        const auto note_of = [&](mad_bridge_id id) {
            const mad_peers &peers = bench.bridge->peers;
            return mad_notes_get(coordinator.notes, &peers,
                                 mad_peers_get(&peers, id));
        };

        WHEN("it hears one with a card while they are all present") {
            bench.hear_card(peer_id);

            THEN("that one starts with an empty note") {
                const mad_note note = note_of(peer_id);
                REQUIRE(note.place == MAD_PLACE_UNDECIDED);
                REQUIRE_FALSE(note.is_newcomer);
                REQUIRE(note.write_from.ns == 0);
            }

            THEN("the notes about the others stay") {
                const mad_note note = note_of(other(1));
                REQUIRE(note.place == MAD_PLACE_IN);
                REQUIRE(note.is_newcomer);
                REQUIRE(note.write_from.ns == 7 * second);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge with a CAPACITY of 1}
 * @WHEN{It hears bridges whose state lists more than 16 cards}
 * @THEN{It does not hold that state or act as coordinator, until those
 * bridges have gone}
 * @END_SCENARIO
 */
TEST_CASE("A bridge does not coordinate a system that is too large for it") {
    GIVEN("a bridge with a CAPACITY of 1") {
        Bench bench(1);
        const mad_state_version version{5, 1, old_id};
        const auto state = make_long_state(version, 333);
        // Lets time pass while another bridge that holds the state is heard.
        const auto takes_over_within = [&](std::uint64_t duration) {
            const std::uint64_t end = bench.now + duration;
            while (bench.now < end) {
                bench.hear_bridge(peer_id, old_id, version);
                bench.run_for(100 * ms);
                if (mad_bridge_is_coordinator(bench.bridge.get())) {
                    return true;
                }
            }
            return false;
        };

        WHEN("it follows their coordinator") {
            for (int i = 0; i < 12; ++i) {
                bench.hear_coordinator(*state);
                bench.run_for(250 * ms);
            }

            THEN("it is too small, and does not ask for the state") {
                REQUIRE(mad_bridge_is_too_small(bench.bridge.get()));
                REQUIRE(mad_state_version_is_none(bench.held().version));
                REQUIRE(bench.requests().empty());
            }

            THEN("it does not take over when the coordinator is lost") {
                REQUIRE_FALSE(takes_over_within(5 * second));
            }

            THEN("it is no longer too small once the state fits") {
                bench.hear_coordinator(*make_state({5, 2, old_id}, 222));
                REQUIRE_FALSE(mad_bridge_is_too_small(bench.bridge.get()));
                REQUIRE(bench.held().network_time_us == 222);
                REQUIRE(takes_over_within(5 * second));
            }

            THEN("it takes one that fits, even if it has the same version") {
                // The coordinator has restarted, and lost count.
                bench.hear_coordinator(*make_state(version, 222));
                REQUIRE_FALSE(mad_bridge_is_too_small(bench.bridge.get()));
                REQUIRE(bench.held().network_time_us == 222);
            }
        }

        WHEN("the state fits, but lists it as too small") {
            // The coordinator also counts bridges that this one can't hear.
            const auto small_state = make_state({5, 2, old_id}, 222);
            small_state->card_count = 1;
            small_state->cards[0].bridge = own_id;
            small_state->cards[0].handle.value = 1;
            small_state->cards[0].faults = 1 << MAD_FAULT_VERSION;
            small_state->cards[0].present = true;
            bench.hear_coordinator(*small_state);
            REQUIRE(bench.held().network_time_us == 222);

            THEN("it believes that for as long as it has a coordinator") {
                REQUIRE(mad_bridge_is_too_small(bench.bridge.get()));
            }

            THEN("it takes over if the bridges that are left are few enough") {
                REQUIRE(takes_over_within(5 * second));
            }
        }

        WHEN("it takes over before it has seen the state") {
            REQUIRE(takes_over_within(3 * second));
            REQUIRE(bench.requests().empty());
            bench.hear_bridge(peer_id, own_id, version);
            for (int i = 0; bench.requests().empty(); ++i) {
                REQUIRE(i < 200);
                bench.run_for(1 * ms);
            }
            const auto requests = bench.requests();
            REQUIRE(requests.size() == 1);
            bench.send_state(*state,
                             {peer_id, own_id, request_id(requests[0])});

            THEN("it steps down, and stays down") {
                REQUIRE_FALSE(mad_bridge_is_coordinator(bench.bridge.get()));
                REQUIRE(mad_bridge_is_too_small(bench.bridge.get()));
                REQUIRE_FALSE(takes_over_within(5 * second));
            }

            THEN("it takes over again once the other bridge has gone") {
                bench.run_for(4 * second);
                REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator with a CAPACITY of 4, whose own bridge has no card}
 * @WHEN{Bridges with a CAPACITY of 1 join it, before or after many others}
 * @THEN{The first ones keep the system small, and the last ones are reported
 * as too small}
 * @END_SCENARIO
 */
TEST_CASE("A system does not outgrow the smallest bridge in it") {
    GIVEN("a coordinator with a CAPACITY of 4") {
        Bench bench(4);
        constexpr std::uint16_t fault = 1 << MAD_FAULT_VERSION;
        constexpr mad_bridge_id small{{0x02, 0, 0, 0, 2, 0}};
        const auto large = [](std::size_t number) {
            return mad_bridge_id{
                {0x02, 0, 0, 0, 1, static_cast<std::uint8_t>(number)}};
        };
        // Lets time pass while some large bridges, and maybe the small one,
        // are heard once a second. The small one comes last.
        const auto run_with = [&](std::size_t count, bool with_small,
                                  int seconds) {
            for (int i = 0; i < seconds; ++i) {
                for (std::size_t number = 0; number < count; ++number) {
                    bench.hear_card(large(number));
                }
                if (with_small) {
                    bench.hear_card(small, 1);
                }
                bench.run_for(1 * second);
            }
        };
        const auto listed = [&bench](mad_bridge_id id) {
            return mad_state_find_card(&bench.held(), id);
        };
        const auto is_full = [&bench] {
            return (bench.held().host_status & MAD_HOST_FULL) != 0;
        };

        WHEN("a small bridge joins 20 others") {
            run_with(20, false, 4);
            REQUIRE(bench.held().card_count == 20);
            run_with(20, true, 2);

            THEN("its card is listed with a fault, and nothing is left out") {
                REQUIRE(bench.held().card_count == 21);
                REQUIRE(listed(small)->faults == fault);
                REQUIRE(listed(small)->present);
                REQUIRE_FALSE(is_full());
            }

            THEN("the system can still grow") {
                run_with(25, true, 2);
                REQUIRE(bench.held().card_count == 26);
                REQUIRE(listed(large(24))->faults == 0);
                REQUIRE_FALSE(is_full());
            }
        }

        WHEN("20 others join a small bridge") {
            run_with(0, true, 4);
            run_with(20, true, 6);

            THEN("there is room for 16 bridges, and the rest are left out") {
                // The coordinator has no card.
                REQUIRE(bench.held().card_count == 15);
                REQUIRE(listed(small)->faults == 0);
                REQUIRE(listed(large(13))->faults == 0);
                REQUIRE(listed(large(14)) == nullptr);
                REQUIRE(is_full());
            }

            THEN("startup does not wait for those that are left out") {
                // None of them is synchronised, which it waits 10 s for.
                run_with(20, true, 6);
                REQUIRE(is_full());
                REQUIRE((bench.held().host_status &
                         MAD_HOST_STARTUP_COMPLETE) != 0);
            }

            THEN("the system is no longer full once they have gone") {
                run_with(14, true, 4);
                REQUIRE_FALSE(is_full());
                REQUIRE(bench.held().card_count == 15);
            }

            THEN("it stays small while the small bridge is away") {
                run_with(20, false, 5);
                REQUIRE_FALSE(listed(small)->present);
                REQUIRE(bench.held().card_count == 15);
                REQUIRE(is_full());
                run_with(20, true, 2);
                REQUIRE(listed(small)->present);
                REQUIRE(listed(small)->faults == 0);
            }
        }

        WHEN("a small bridge joins just before the system would be too large") {
            run_with(14, false, 4);
            run_with(14, true, 2);
            REQUIRE(listed(small)->faults == 0);
            run_with(15, true, 2);

            THEN("it stays, and the next one is left out") {
                REQUIRE(listed(small)->faults == 0);
                REQUIRE(listed(large(14)) == nullptr);
                REQUIRE(is_full());
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator whose own card never answers}
 * @WHEN{The cards of other bridges fill the card list, or almost}
 * @THEN{Startup waits for the card only if there is room to list it}
 * @END_SCENARIO
 */
TEST_CASE("Startup does not wait for a card that does not fit") {
    GIVEN("a coordinator whose own card never answers") {
        Bench bench;
        mad_bridge_set_card_present(bench.bridge.get(), {bench.now}, true);
        const auto run_with = [&bench](std::size_t others) {
            for (int i = 0; i < 20; ++i) {
                for (std::size_t other = 0; other < others; ++other) {
                    bench.hear_card(
                        {{0x02, 0, 0, 0, 1, static_cast<std::uint8_t>(other)}});
                }
                bench.run_for(1 * second);
            }
            REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));
            REQUIRE(bench.held().card_count == others);
            return (bench.held().host_status & MAD_HOST_STARTUP_COMPLETE) != 0;
        };

        WHEN("other cards fill the list") {
            const bool complete = run_with(MAD_CARDS_MAX);

            THEN("startup completes without it") { REQUIRE(complete); }
        }

        WHEN("there is room for one more") {
            const bool complete = run_with(MAD_CARDS_MAX - 1);

            THEN("startup waits for it") { REQUIRE_FALSE(complete); }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge with a state that nobody has chosen}
 * @WHEN{It begins to follow a coordinator with a chosen one}
 * @THEN{It says three times what it holds, before it takes that state}
 * @END_SCENARIO
 *
 * @internal
 * Otherwise the coordinator could not tell that the settings of the bridge's
 * card have to be given back. Any one of the messages can be lost.
 */
TEST_CASE("A bridge says what it holds before it takes a better state") {
    GIVEN("a bridge with an untouched state") {
        Bench bench;
        const mad_state_version version{5, 1, old_id};
        const auto untouched = make_state(version, 111);
        bench.run_for(100 * ms);
        for (int i = 0; i < 2; ++i) {
            bench.hear_coordinator(*untouched);
            bench.run_for(250 * ms);
        }
        REQUIRE(mad_state_version_equal(bench.held().version, version));

        WHEN("it begins to follow a coordinator with a chosen state") {
            const auto chosen = make_state({7, 1, peer_id}, 222);
            chosen->is_chosen = true;
            bench.run_for(800 * ms);
            bench.sent.clear();
            int introductions = 0;
            for (int i = 0; i < 100 && !bench.held().is_chosen; ++i) {
                bench.hear_coordinator(*chosen);
                bench.run_for(1 * ms);
            }
            REQUIRE(bench.held().is_chosen);
            for (const Frame &frame : bench.sent) {
                mad_bridge_message message{};
                if (frame[16] == MAD_MESSAGE_BRIDGE &&
                    mad_read_bridge_message(
                        &frame[22], MAD_BRIDGE_FRAME_SIZE - 22, &message) &&
                    mad_bridge_id_compare(message.follows, peer_id) == 0 &&
                    mad_state_version_equal(message.held, version)) {
                    ++introductions;
                }
            }

            THEN("it has said three times what it held") {
                REQUIRE(introductions == 3);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator with a state that nobody has chosen}
 * @WHEN{It hears a bridge with a chosen state}
 * @THEN{It only fetches that once the bridge follows no other coordinator}
 * @END_SCENARIO
 *
 * @internal
 * If the bridge follows another one, two systems have met. One coordinator is
 * about to stop, and it must not take the other one's state before that.
 */
TEST_CASE("A coordinator leaves the chosen state of another system alone") {
    GIVEN("a coordinator with an untouched state") {
        Bench bench;
        const mad_state_version version{5, 1, old_id};
        const auto untouched = make_state(version, 111);
        bench.run_for(100 * ms);
        for (int i = 0; i < 2; ++i) {
            bench.hear_coordinator(*untouched);
            bench.run_for(250 * ms);
        }
        for (int i = 0; i < 50; ++i) {
            bench.hear_bridge(old_id, {}, version);
            bench.run_for(100 * ms);
        }
        REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));
        bench.sent.clear();

        const mad_bridge_id other{{0x02, 0, 0, 0, 0, 7}};
        const mad_state_version chosen{3, 1, other};

        WHEN("the bridge with a chosen state follows another coordinator") {
            for (int i = 0; i < 10; ++i) {
                bench.hear_bridge(peer_id, other, chosen, true);
                bench.run_for(100 * ms);
            }

            THEN("it does not fetch that") {
                REQUIRE(bench.requests().empty());
            }

            THEN("it does once the bridge follows this one") {
                bench.hear_bridge(peer_id, own_id, chosen, true);
                bench.run_for(200 * ms);
                REQUIRE_FALSE(bench.requests().empty());
                REQUIRE(bench.requests()[0][5] == peer_id.bytes[5]);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that has taken over a state with the highest handle}
 * @WHEN{New cards appear}
 * @THEN{They get handles that are free}
 * @END_SCENARIO
 */
TEST_CASE("Handles do not run out after the highest one") {
    GIVEN("a bridge that has taken over a state with the highest handle") {
        Bench bench;
        const auto state = make_state({5, 1, old_id}, 111);
        state->card_count = 1;
        state->cards[0].bridge = old_id;
        state->cards[0].handle.value = UINT16_MAX;
        bench.run_for(2 * second);
        bench.hear_coordinator(*state);
        // The bridge first says three times that its own state was new.
        bench.run_for(30 * ms);
        bench.hear_coordinator(*state);

        WHEN("enough new cards appear to pass the Host's handle") {
            // Once the coordinator is lost, so that it is not cut off.
            bench.run_for(800 * ms);
            for (std::uint8_t i = 0; i < 9; ++i) {
                bench.hear_card({{0x02, 0, 0, 0, 1, i}});
            }
            bench.run_for(500 * ms);
            REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));

            THEN("each has its own, and none is 0 or the Host's") {
                REQUIRE(bench.held().card_count == 10);
                std::set<std::uint16_t> handles;
                for (std::size_t i = 0; i < 10; ++i) {
                    handles.insert(bench.held().cards[i].handle.value);
                }
                REQUIRE(handles.size() == 10);
                REQUIRE_FALSE(handles.contains(0));
                REQUIRE_FALSE(handles.contains(MAD_HOST_HANDLE));
                REQUIRE(handles.contains(UINT16_MAX));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that holds a state}
 * @WHEN{A request reaches it through a switch that sends it everywhere}
 * @THEN{It replies only if the request is for itself}
 * @END_SCENARIO
 */
TEST_CASE("A bridge ignores messages for other bridges") {
    GIVEN("a bridge that holds a state") {
        Bench bench;
        bench.run_for(3 * second);
        const auto replies_to = [&bench](mad_bridge_id target) {
            bench.sent.clear();
            Frame frame(MAD_CONTROL_FRAME_MAX);
            frame.resize(
                mad_write_get_state_frame(peer_id, target, 77, frame.data()));
            bench.deliver(frame);
            bench.run_for(50 * ms);
            return std::ranges::count_if(bench.sent, [](const Frame &sent) {
                return sent[15] == MAD_FRAME_REPLY;
            });
        };

        WHEN("a request arrives for it") {
            const auto replies = replies_to(own_id);

            THEN("it replies") { REQUIRE(replies == 1); }
        }

        WHEN("a request arrives for another bridge") {
            const auto replies = replies_to(old_id);

            THEN("it does not reply") { REQUIRE(replies == 0); }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
