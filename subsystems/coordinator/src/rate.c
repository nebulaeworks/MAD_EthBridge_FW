#include "rate.h"

#include "base/time_units.h"
#include "contract/rates.h"
#include "contract/registers.h"
#include "rules/defaults.h"

/** How long after a new rate applies the coordinator begins to look whether
 * the cards have locked. By then, every bridge has said that its card no longer
 * is locked to the old one. */
static constexpr uint64_t LOCK_FROM = 50 * MAD_MS;

/** The longest that it waits for them. */
static constexpr uint64_t LOCK_LIMIT = 500 * MAD_MS;

/**
 * What matters about one audio card.
 */
typedef struct card_use {
    /** Whether it is enabled, or about to be. */
    bool is_wanted;

    /** Whether it is enabled. */
    bool is_enabled;

    /** Whether it has locked to its clocks. */
    bool is_locked;
} card_use;

/**
 * What matters about all the audio cards that are enabled or about to be.
 */
typedef struct audio_cards {
    /** Whether there are any. */
    bool any;

    /** Whether any is enabled. */
    bool any_enabled;

    /** Whether any is about to be. */
    bool any_new;

    /** Whether all those that are enabled have locked to their clocks. */
    bool all_locked;

    /** The rates that all of them can use, and their bridges as well. */
    uint16_t common_rates;
} audio_cards;

/**
 * Finds out how one card is used. Absent cards, cards that are not READY and
 * cards that do not handle audio don't matter.
 *
 * @param world What the rate depends on.
 * @param state The state, with its cards and routes up to date.
 * @param entry The card's entry in it.
 * @param message What the card's bridge says, or nullptr if that is not known.
 * @param is_newcomer Whether the card has only just been added.
 * @return How it is used.
 */
static card_use examine_card(const mad_rate_world *world,
                             const mad_state *state,
                             const mad_state_card *entry,
                             const mad_bridge_message *message,
                             bool is_newcomer) {
    card_use use = {};
    if (!entry->present || !entry->ready || !mad_card_is_compatible(entry) ||
        (entry->card.caps & MAD_CAPS_AUDIO) == 0) {
        return use;
    }
    const mad_card_settings *settings = mad_remembered_settings_find(
        world->remembered_settings, &world->remembered_settings_world,
        entry->bridge, entry->card.id);
    const bool is_known = message != nullptr && message->sender.has_card &&
                          !message->settings_lost &&
                          message->card.id == entry->card.id;
    if (is_known) {
        settings = &message->settings;
        use.is_locked = (message->status & MAD_STATUS_CLOCK_LOCK) != 0;
    }
    const bool was_enabled = settings != nullptr && settings->enable != 0;
    const mad_remembered *gift = mad_remembered_settings_find_gift(
        world->remembered_settings, entry->bridge, entry->card.id);
    uint16_t control = 0;
    if (mad_queue_find(world->queue, entry->handle, MAD_REG_CONTROL,
                       &control)) {
        use.is_wanted = (control & MAD_CONTROL_ENABLE) != 0;
    } else if (mad_defaults_are_used(state)) {
        use.is_wanted = mad_defaults_for(state, entry).enable != 0;
    } else if (gift != nullptr) {
        use.is_wanted = gift->settings.enable != 0;
    } else {
        use.is_wanted = was_enabled && !is_newcomer;
    }
    // A card whose settings are lost was in use before, so it isn't new.
    use.is_enabled = use.is_wanted && (was_enabled || !is_known);
    return use;
}

/**
 * Where what is known about a card's bridge comes from.
 */
typedef struct card_source {
    /** What the bridge says, or nullptr if that is not known. */
    const mad_bridge_message *message;

    /** Whether the card has only just been added. */
    bool is_newcomer;
} card_source;

/**
 * Finds what is known about the bridge of a card.
 *
 * @param world What the rate depends on.
 * @param entry The card's entry in the state.
 * @return What is known.
 */
static card_source find_source(const mad_rate_world *world,
                               const mad_state_card *entry) {
    if (mad_same_bridge(entry->bridge, world->own->sender.id)) {
        return (card_source){world->own, world->own_is_newcomer};
    }
    const mad_peer *peer = mad_peers_get(world->peers, entry->bridge);
    const bool is_heard =
        peer != nullptr &&
        mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
        peer->described;
    return (card_source){
        is_heard ? &peer->message : nullptr,
        is_heard &&
            mad_notes_get(world->notes, world->peers, peer).is_newcomer};
}

/**
 * Finds out how all the cards are used.
 *
 * @param world What the rate depends on.
 * @param state The state, with its cards and routes up to date.
 * @return How they are used.
 */
static audio_cards examine_cards(const mad_rate_world *world,
                                 const mad_state *state) {
    audio_cards cards = {.all_locked = true, .common_rates = UINT16_MAX};
    for (size_t i = 0; i < state->card_count; ++i) {
        const mad_state_card *entry = &state->cards[i];
        const card_source source = find_source(world, entry);
        const card_use use = examine_card(world, state, entry, source.message,
                                          source.is_newcomer);
        if (use.is_wanted) {
            cards.any = true;
            cards.any_enabled |= use.is_enabled;
            cards.any_new |= !use.is_enabled;
            cards.all_locked &= use.is_locked || !use.is_enabled;
            cards.common_rates &= entry->card.rates & entry->abilities.rates;
        }
    }
    // Every card and bridge has to support this one, whatever it says.
    cards.common_rates =
        cards.any ? cards.common_rates | MAD_RATE_48000 : MAD_RATE_48000;
    return cards;
}

/**
 * Picks the sample rate. It only changes if there is a reason to, because that
 * interrupts the audio.
 *
 * @param state The state.
 * @param cards How the cards are used.
 * @param is_asked_for Whether startup has just been completed, or a user has
 * asked for a rate.
 * @return The rate, in units of 100 Hz.
 */
static uint16_t choose(const mad_state *state, const audio_cards *cards,
                       bool is_asked_for) {
    const bool is_possible =
        !cards->any || mad_rates_include(cards->common_rates, state->rate);
    const bool is_first = cards->any_new && !cards->any_enabled;
    if (is_possible && !is_first && !is_asked_for) {
        return state->rate;
    }
    return mad_rates_include(cards->common_rates, state->rate_request)
               ? state->rate_request
               : mad_rates_highest(cards->common_rates);
}

/**
 * Whether a rate change is over, so that the cards can be unmuted.
 *
 * @param rate What the coordinator remembers about the rate.
 * @param now The current time.
 * @param next_waiting Whether a new state is waiting to be applied.
 * @param all_locked Whether every enabled card has locked to its clocks.
 * @return Whether it is.
 */
static bool is_over(mad_rate *rate, mad_instant now, bool next_waiting,
                    bool all_locked) {
    if (next_waiting) {
        return false;
    }
    if (!rate->applies) {
        rate->applies = true;
        rate->since = now;
    }
    const mad_instant since = rate->since;
    const mad_instant first = mad_instant_after(since, LOCK_FROM);
    const mad_instant last = mad_instant_after(since, LOCK_LIMIT);
    return mad_instant_reached(last, now) ||
           (all_locked && mad_instant_reached(first, now));
}

/**
 * Shows whether the rate that a user asked for is not the one in use.
 *
 * @param state The state.
 * @param chosen The rate that has been picked.
 * @param status The host status, so far.
 * @return The host status, with that shown.
 */
static unsigned show_not_used(const mad_state *state, uint16_t chosen,
                              unsigned status) {
    status &= ~(unsigned)MAD_HOST_RATE_NOT_USED;
    if (state->rate_request != 0 && state->rate_request != chosen) {
        status |= MAD_HOST_RATE_NOT_USED;
    }
    return status;
}

/**
 * Shows whether a change of rate is going on, and ends it once it is over.
 *
 * @param rate What the coordinator remembers about the rate.
 * @param world What the rate depends on.
 * @param status The host status, so far.
 * @param is_new Whether a new rate has just been picked.
 * @param cards How the cards are used.
 * @return The host status, with that shown.
 */
static unsigned show_changing(mad_rate *rate, const mad_rate_world *world,
                              unsigned status, bool is_new,
                              const audio_cards *cards) {
    if (is_new) {
        rate->applies = false;
        status |= cards->any_enabled ? MAD_HOST_RATE_CHANGING : 0U;
    } else if ((status & MAD_HOST_RATE_CHANGING) != 0 &&
               is_over(rate, world->now, world->next_waiting,
                       cards->all_locked)) {
        status &= ~(unsigned)MAD_HOST_RATE_CHANGING;
        rate->applies = false;
    }
    return status;
}

/**
 *
 */
bool mad_rate_review(mad_rate *rate, const mad_rate_world *world,
                     mad_state *state, bool is_startup) {
    if (!state->on || (state->host_status & MAD_HOST_STARTUP_COMPLETE) == 0) {
        return false;
    }
    const audio_cards cards = examine_cards(world, state);
    const uint16_t chosen =
        choose(state, &cards, is_startup || rate->requested);
    rate->requested = false;
    unsigned status = show_changing(rate, world, state->host_status,
                                    chosen != state->rate, &cards);
    status = show_not_used(state, chosen, status);
    const bool changed = chosen != state->rate || status != state->host_status;
    state->rate = chosen;
    state->host_status = (uint16_t)status;
    return changed;
}

/**
 *
 */
void mad_rate_ask(mad_rate *rate, bool asked) { rate->requested |= asked; }

/**
 *
 */
void mad_rate_reset(mad_rate *rate) {
    rate->requested = false;
    rate->applies = false;
}
