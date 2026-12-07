#include "flacverify.h"

#include <stdint.h>

// Nothing here wants a FLAC picture's bytes from dr_flac: the tag reader skips
// them, and the album art reader finds them on its own (albumart.c). Without
// this, every metadata read of a FLAC copies its whole PICTURE block into
// memory first.
#define DR_FLAC_NO_PICTURE_METADATA_MALLOC
#define DR_FLAC_IMPLEMENTATION
#include "dr_flac.h"

typedef struct {
    flac_verify_read_fn read;
    void *context;
} flac_input_t;

static size_t read_bytes(void *context, void *buffer, size_t count) {
    flac_input_t *input = context;
    return input->read(input->context, buffer, count);
}

static drflac_bool32 skip_bytes(void *context, int count, drflac_seek_origin origin) {
    if (origin != DRFLAC_SEEK_CUR || count < 0) return DRFLAC_FALSE;
    return read_bytes(context, NULL, (size_t)count) == (size_t)count;
}

bool flac_verify_stream(flac_verify_read_fn read, void *context) {
    flac_input_t input = {.read = read, .context = context};
    drflac *flac = drflac_open(read_bytes, skip_bytes, NULL, &input, NULL);
    if (!flac) return false;

    uint64_t samples = 0, frames = 0;
    bool ok = false;
    drflac_bool32 at_end;
    drflac_frame_header *header = &flac->currentFLACFrame.header;
    while (drflac__read_flac_frame_header(&flac->bs, flac->bitsPerSample, header, &at_end)) {
        unsigned block = header->blockSizeInPCMFrames;
        if (!block || block > flac->maxBlockSizeInPCMFrames ||
            drflac__get_channel_count_from_channel_assignment(header->channelAssignment) != flac->channels ||
            (header->sampleRate && header->sampleRate != flac->sampleRate) ||
            (header->pcmFrameNumber ? header->pcmFrameNumber != samples : header->flacFrameNumber != frames) ||
            drflac__seek_flac_frame(flac) != DRFLAC_SUCCESS) {
            at_end = DRFLAC_FALSE;
            break;
        }
        samples += block;
        ++frames;
    }
    if (at_end && frames && (!flac->totalPCMFrameCount || samples == flac->totalPCMFrameCount))
        ok = true;
    drflac_close(flac);
    return ok;
}
