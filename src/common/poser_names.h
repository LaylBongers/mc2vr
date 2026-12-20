/* The poser server's named objects (docs/poser_server.md), shared by the
 * launcher (C), the carrier and the server. No "Local\" prefix: the session
 * namespace, shared by every process of the Wine prefix. The protocol version
 * is part of each name; bump it with poser_shm.hpp's kVersion. */
#pragma once

#define MC2VR_POSER_NAME(s) L"mc2vr_poser_v4_" s
#define MC2VR_POSER_MAPPING_NAME MC2VR_POSER_NAME("shm")
#define MC2VR_POSER_SAMPLES_EVENT_NAME MC2VR_POSER_NAME("samples") /* auto-reset */
/* Manual-reset; set once the server is ready. The launcher resumes the game
 * only after it. */
#define MC2VR_POSER_READY_EVENT_NAME MC2VR_POSER_NAME("ready")
