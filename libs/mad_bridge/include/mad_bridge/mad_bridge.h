/**
 * @file
 * The whole library: the logic of a MAD Ethernet bridge, in portable C11.
 *
 * It follows version 2.0.0-draft.1 of the MAD Ethernet transport and the MAD
 * card contract.
 */

#pragma once

#include "mad_bridge/action.h"
#include "mad_bridge/bridge.h"
#include "mad_bridge/card.h"
#include "mad_bridge/clock.h"
#include "mad_bridge/coordination.h"
#include "mad_bridge/random.h"
#include "mad_bridge/registers.h"
#include "mad_bridge/state.h"
#include "mad_bridge/store.h"
#include "mad_bridge/types.h"
#include "mad_bridge/wire.h"
