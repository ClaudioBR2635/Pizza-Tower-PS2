/* SPDX-License-Identifier: GPL-3.0-or-later
 * Implementação do stb_vorbis (domínio público, _deps/vorbis/stb_vorbis.c), usado pelo aengine. */
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wunused-value"
#endif
#include "../../_deps/vorbis/stb_vorbis.c"
