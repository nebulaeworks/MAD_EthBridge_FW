/**
 * @file
 * The whole library: the logic of a MAD Ethernet bridge, in portable C23.
 *
 * It follows version 2.0.0-draft.1 of the MAD Ethernet transport and the MAD
 * card contract.
 */

#pragma once

#include "audio/audio.h"
#include "audio/audio_frame.h"
#include "base/clock.h"
#include "base/random.h"
#include "base/rates.h"
#include "base/registers.h"
#include "base/types.h"
#include "bridge/bridge.h"
#include "bridge/controller.h"
#include "bridge/coordination.h"
#include "bridge/events.h"
#include "bridge/host.h"
#include "bridge/host_registers.h"
#include "bridge/memory.h"
#include "bridge/reports.h"
#include "bridge/requests.h"
#include "card/action.h"
#include "card/card.h"
#include "card/settings.h"
#include "rules/defaults.h"
#include "rules/routes.h"
#include "state/state.h"
#include "state/store.h"
#include "wire/wire.h"
