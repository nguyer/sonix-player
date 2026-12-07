#ifndef FLACVERIFY_H
#define FLACVERIFY_H

#include <stdbool.h>
#include <stddef.h>

// Verify a forward-only native FLAC stream. The reader may receive NULL to
// consume bytes without copying them. A short read marks end of input.
typedef size_t (*flac_verify_read_fn)(void *context, void *buffer, size_t count);
bool flac_verify_stream(flac_verify_read_fn read, void *context);

#endif
