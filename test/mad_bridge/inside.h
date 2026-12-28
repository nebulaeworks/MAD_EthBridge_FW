/**
 * @file
 * Everything that the tests look at inside the library. Code that uses the
 * library gets mad_bridge/mad_bridge.h and no more.
 */

#pragma once

#include "audio/audio.h"
#include "audio/audio_frame.h"
#include "base/random.h"
#include "base/types.h"
#include "bridge/action.h"
#include "bridge/bridge.h"
#include "bridge_struct.h"
#include "card/card.h"
#include "card/own_settings.h"
#include "clock/clock.h"
#include "contract/host_registers.h"
#include "contract/rates.h"
#include "contract/registers.h"
#include "controller/controller.h"
#include "coordinator/coordinator.h"
#include "mad_bridge/mad_bridge.h"
#include "notes.h"
#include "peers/peers.h"
#include "remembered_settings/remembered_settings.h"
#include "rules/defaults.h"
#include "rules/routes.h"
#include "state/state.h"
#include "state/store.h"
#include "streams/report.h"
#include "streams/streams.h"
#include "wire/frame.h"
#include "wire/wire.h"
