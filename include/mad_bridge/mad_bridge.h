/**
 * @file
 * The whole library: the logic of a MAD Ethernet bridge, in portable C23. This
 * is all that code which uses it can include.
 *
 * It follows version 2.0.0-draft.1 of the MAD Ethernet transport and the MAD
 * card contract.
 */

#pragma once

#include "audio/audio.h"
#include "audio/audio_frame.h"
#include "base/types.h"
#include "bridge/action.h"
#include "bridge/bridge.h"
#include "clock/clock.h"
#include "wire/wire.h"
