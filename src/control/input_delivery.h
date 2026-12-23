#ifndef ALOOP_INPUT_DELIVERY_H
#define ALOOP_INPUT_DELIVERY_H

#include "apc_grid.h"
#include "input_edges.h"

namespace aloop {

template <class Dispatch>
void deliverInput(InputEdges& edges, ApcGrid& grid, int source, const MidiMsg& played, int lane, unsigned nowMs, Dispatch&& dispatch) {
    MidiMsg msg = edges.asItWasPressed(source, played, lane);
    if (edges.isFreshKey(source, msg, lane)) {
        const MidiMsg meant = grid.whatTheKeyMeans(msg, nowMs);
        if (meant.channel != msg.channel) msg = edges.standsFor(source, msg, meant, lane);
    }
    const bool again = edges.retriggersKey(source, msg, lane);
    if (!edges.admit(source, msg, lane)) return;
    if (again && grid.recordsDrumFrom(msg.d1)) return;
    if (again) dispatch(MidiMsg{ kNoteOff, msg.channel, msg.d1, 0 });
    dispatch(msg);
}

}

#endif
