/**
 * @file
 * @test
 * A controller card, and what people do with it.
 */

#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"
#include "mad_sim/mad_sim.h"

#include "system.h"

namespace mad::sim::test::integration {

/**
 * A controller card in one of the bridges. It only knows what its mailbox
 * tells it.
 */
class Desk {
  public:
    /**
     * Puts the card into a bridge.
     *
     * @param system The bridges. Must outlive the desk.
     * @param node The bridge. Must outlive the desk.
     * @param audio_caps What the card can do besides, if it sends or receives
     * audio itself.
     */
    Desk(System &system, Node &node, std::uint16_t audio_caps = 0)
        : system_(system), node_(node) {
        const bool has_audio = audio_caps != 0;
        node.insert_card(
            {.id = 0x0C01,
             .caps = static_cast<std::uint16_t>(MAD_CAP_HID | audio_caps),
             .rates =
                 has_audio ? std::uint16_t{MAD_RATE_48000} : std::uint16_t{0},
             .input_count =
                 has_audio ? std::uint16_t{0x0202} : std::uint16_t{0}});
    }

    /**
     * Gives a command, and waits until it is complete.
     *
     * @param command The command.
     * @return How it ended. The contract has every command end.
     */
    MailboxReply give(MailboxCommand command) {
        Card &card = *node_.card();
        const std::size_t before = card.mailbox().replies().size();
        card.give_command(std::move(command));
        const Duration limit = std::chrono::seconds(5);
        REQUIRE(system_.wait_until(
                    [&] { return card.mailbox().replies().size() > before; },
                    limit) <= limit);
        return card.mailbox().replies().back();
    }

    /**
     * Writes registers.
     *
     * @param target The handle of the card, or 0x0008 for the Host.
     * @param address The first register.
     * @param values What to write.
     * @return The result.
     */
    int write(std::uint16_t target, std::uint16_t address,
              std::vector<std::uint16_t> values) {
        const auto count = static_cast<std::uint16_t>(values.size());
        return give({.target = target,
                     .address = address,
                     .count = count,
                     .values = std::move(values)})
            .result;
    }

    /**
     * Reads a register that has to answer.
     *
     * @param target The handle of the card, or 0x0008 for the Host.
     * @param address The register.
     * @return Its value.
     */
    std::uint16_t look_at(std::uint16_t target, std::uint16_t address) {
        const MailboxReply reply = give({.target = target,
                                         .address = address,
                                         .is_read = true,
                                         .values = {}});
        REQUIRE(reply.result == MAD_RESULT_SUCCESS);
        return reply.values.at(0);
    }

    /**
     * Reads a Host register.
     *
     * @param address The register.
     * @return Its value.
     */
    std::uint16_t host(mad_host_register address) {
        return look_at(MAD_HOST_HANDLE, address);
    }

    /**
     * Writes a Host register.
     *
     * @param address The register.
     * @param value What to write.
     * @return The result.
     */
    int set_host(mad_host_register address, std::uint16_t value) {
        return write(MAD_HOST_HANDLE, address, {value});
    }

    /**
     * Lists the cards, as a controller has to.
     *
     * @return The handle of each, in the order of CARD_INDEX.
     */
    std::vector<std::uint16_t> list_cards() {
        std::vector<std::uint16_t> handles;
        for (std::uint16_t i = 0; i < host(MAD_HOST_REG_CARD_COUNT); ++i) {
            // If the last card is removed meanwhile, this is refused.
            if (set_host(MAD_HOST_REG_CARD_INDEX, i) == MAD_RESULT_SUCCESS) {
                handles.push_back(host(MAD_HOST_REG_CARD_HANDLE));
            }
        }
        return handles;
    }

    /**
     * Routes a source to an input, and waits until that is done or refused.
     *
     * @param source The handle of the source, or 0 for none.
     * @param dest The handle of the card that plays it.
     * @param input Its input.
     * @return What ROUTE_APPLY reads in the end.
     */
    int route(std::uint16_t source, std::uint16_t dest, std::uint16_t input) {
        REQUIRE(write(MAD_HOST_HANDLE, MAD_HOST_REG_ROUTE_DEST,
                      {dest, input, source, 1}) == MAD_RESULT_SUCCESS);
        int progress = MAD_ROUTE_BUSY;
        for (int i = 0; progress == MAD_ROUTE_BUSY; ++i) {
            REQUIRE(i < 3000);
            progress = host(MAD_HOST_REG_ROUTE_APPLY);
            system_.simulation.run_for(std::chrono::milliseconds(1));
        }
        return progress;
    }

    /**
     * How many events the card has been told about.
     *
     * @return The number of events.
     */
    [[nodiscard]] std::size_t told() const {
        return node_.card()->mailbox().events().size();
    }

    /**
     * How many of its events were of one kind.
     *
     * @param since How many events to skip.
     * @param type What has happened.
     * @param card The handle of the card concerned, or 0x0008 for the Host.
     * @param flags The details.
     * @return The number of events.
     */
    [[nodiscard]] std::ptrdiff_t count(std::size_t since, mad_event_type type,
                                       std::uint16_t card,
                                       std::uint16_t flags) const {
        const std::vector<MailboxEvent> &events =
            node_.card()->mailbox().events();
        return std::count_if(
            events.begin() + static_cast<std::ptrdiff_t>(since), events.end(),
            [&](const MailboxEvent &event) {
                return event.type == type && event.card == card &&
                       event.flags == flags;
            });
    }

  private:
    /** The bridges. */
    System &system_;

    /** The card's bridge. */
    Node &node_;
};

} // namespace mad::sim::test::integration
