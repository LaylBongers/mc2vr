// The carrier's end of the poser server link (docs/poser_server.md): the
// 60 Hz tracking samples go out over shared memory
// (src/common/poser_shm.hpp), the server's latest body comes back.
//
// The sample source is whoever calls publish(): today tracking.cpp (the
// frame thread, HMD mode); later the no-HMD synthesis
// (docs/full_body.md "No-HMD emulation") down the same path. One producer
// at a time. publish() never blocks (a ring copy and, per batch, one
// SetEvent); latest() never blocks either (a seqlock copy, retried).
//
// The server is required: the launcher starts the game only once it's ready,
// and init() or a server that leaves the ready state or stops responding is
// fatal (log.hpp).
#pragma once

#include <cstdint>

#include "common/poser_shm.hpp"
#include "vr/tracking.hpp"

namespace mc2vr::poser_link {

using Body = poser_shm::Body;
using RestSkeleton = poser_shm::RestSkeleton;

// conf: poser_eye_height=<m>, the player's standing eye height (1.0..2.3;
// required). Positions are scaled by template eye height / this.
bool set_eye_height(const char *value);
// The player's standing eye height, m (conf poser_eye_height).
float eye_height();

// Carrier, post-boot (on_engine_running): opens (or creates) the mapping and
// the samples event. Logs whether the server is there.
void init();

// The producer thread: one sample into the ring (no wakeup yet) ...
void publish(const tracking::Sample &s);
// ... and the server's wakeup, once per batch (no-op if nothing new).
void flush();

// Any thread: the newest body. False = none (no server, not ready, no
// samples yet). The pose belongs to out.grid/out.time (a sample's), not to now.
bool latest(Body &out);

// The server's rest skeleton (valid while a body is served), or false.
bool rest(RestSkeleton &out);

// 10 s window report (render_dump's poller).
void report_window();

} // namespace mc2vr::poser_link
