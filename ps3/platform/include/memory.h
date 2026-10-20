/*
 * PS3-STUB: the ppu newlib has no <memory.h> (it is a glibc/BSD convenience
 * header that just includes <string.h>). xrCore/fastdelegate.h includes it,
 * so provide the same thing here instead of patching the vendored header.
 */
#ifndef PS3_STUB_MEMORY_H
#define PS3_STUB_MEMORY_H

#include <string.h>

#endif /* PS3_STUB_MEMORY_H */
