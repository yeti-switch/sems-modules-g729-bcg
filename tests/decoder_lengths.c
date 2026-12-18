/*
 * bcg729Decoder must never read past bitStreamLength (CVE-2026-71980 and the same flaw on
 * G.729 SID and active frames). Decodes payloads of every length 0..12 with every
 * combination of the SID, RFC 3389 and erasure flags from exact-size heap buffers, on a
 * fresh decoder and on one whose previous frame was a SID (erased frames then take the
 * comfort noise path). Built with AddressSanitizer, any over-read aborts the test.
 */
#include <bcg729/decoder.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void)
{
    static const uint8_t sid[2] = { 0x3c, 0x2a };
    int16_t out[80];
    int cases = 0, primed, isSID, rfc3389, erased, length;

    for (primed = 0; primed <= 1; primed++)
    for (isSID = 0; isSID <= 1; isSID++)
    for (rfc3389 = 0; rfc3389 <= 1; rfc3389++)
    for (erased = 0; erased <= 1; erased++)
    for (length = 0; length <= 12; length++) {
        bcg729DecoderChannelContextStruct *decoder = initBcg729DecoderChannel();
        /* exact size; for length 0 a pointer one past a 1 byte block, as an empty RTP payload */
        uint8_t *block = malloc(length ? length : 1);
        uint8_t *payload = length ? block : block + 1;

        memset(block, 0xa5, length ? length : 1);
        if (primed)
            bcg729Decoder(decoder, sid, sizeof(sid), 0, 1, 0, out);
#if defined(__GNUC__) && !defined(__clang__)
        /* gcc -O2 and up warns about the empty payload, passed on purpose */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstringop-overread"
#endif
        bcg729Decoder(decoder, payload, length, erased, isSID, rfc3389, out);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
        /* and the frame after it, in case the state is broken */
        bcg729Decoder(decoder, NULL, 0, 1, 0, 0, out);

        free(block);
        closeBcg729DecoderChannel(decoder);
        cases++;
    }
    printf("%d payload length cases decoded without reading past the payload\n", cases);
    return 0;
}
