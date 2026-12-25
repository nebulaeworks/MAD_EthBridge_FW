/**
 * @file
 * The whole library: the logic of a MAD Ethernet bridge, in portable C23.
 *
 * It follows version 2.0.0-draft.1 of the MAD Ethernet transport and the MAD
 * card contract.
 */

#pragma once

#include "mad_bridge/action.h"
#include "mad_bridge/audio.h"
#include "mad_bridge/audio_frame.h"
#include "mad_bridge/bridge.h"
#include "mad_bridge/card.h"
#include "mad_bridge/clock.h"
#include "mad_bridge/controller.h"
#include "mad_bridge/coordination.h"
#include "mad_bridge/defaults.h"
#include "mad_bridge/events.h"
#include "mad_bridge/host.h"
#include "mad_bridge/host_registers.h"
#include "mad_bridge/memory.h"
#include "mad_bridge/random.h"
#include "mad_bridge/rates.h"
#include "mad_bridge/registers.h"
#include "mad_bridge/reports.h"
#include "mad_bridge/requests.h"
#include "mad_bridge/routes.h"
#include "mad_bridge/settings.h"
#include "mad_bridge/state.h"
#include "mad_bridge/store.h"
#include "mad_bridge/types.h"
#include "mad_bridge/wire.h"
