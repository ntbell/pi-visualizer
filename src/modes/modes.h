/* Mode implementations. Each file defines one or more mode_impl tables; the
 * registry (modes.c) puts them in schema order. */
#ifndef VIS_MODES_H
#define VIS_MODES_H

#include "render/renderer.h"

extern const mode_impl MODE_BARS_IMPL, MODE_SCOPE_IMPL, MODE_RADIAL_IMPL, MODE_SPECTROGRAM_IMPL;
extern const mode_impl MODE_TUNNEL_IMPL, MODE_PARTICLES_IMPL, MODE_LISSAJOUS_IMPL, MODE_VU_IMPL;
extern const mode_impl MODE_VIDEO_IMPL, MODE_IMAGE_IMPL, MODE_SLIDESHOW_IMPL;

#endif
