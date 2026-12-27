/**
 * @file
 * What a bridge asks the hardware, or the simulator, to do.
 */

#pragma once

#include "audio/audio.h"
#include "card/action.h"
#include "wire/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The kinds of action.
 */
typedef enum mad_action_kind {
    /** Do mad_action::card to the card. When that starts the clocks, call
     * mad_audio_restart() as well, with the clocks in line with the sample
     * numbers. */
    MAD_ACTION_CARD,

    /** Send mad_action::frame on the network. */
    MAD_ACTION_SEND_FRAME,

    /** Give mad_action::plan to mad_audio_set_plan(). */
    MAD_ACTION_AUDIO_PLAN,

    /** Call mad_audio_take_report(), and give the result to
     * mad_bridge_audio_report(). */
    MAD_ACTION_AUDIO_REPORT
} mad_action_kind;

/**
 * One thing to do. The fields that matter depend on the kind.
 */
typedef struct mad_action {
    /** What to do. */
    mad_action_kind kind;

    /** What to do with the card, for MAD_ACTION_CARD. */
    mad_card_action card;

    /** The frame to send, for MAD_ACTION_SEND_FRAME. */
    mad_frame frame;

    /** What the bridge's audio has to do from now on, for
     * MAD_ACTION_AUDIO_PLAN. */
    mad_audio_plan plan;
} mad_action;

#ifdef __cplusplus
}
#endif
