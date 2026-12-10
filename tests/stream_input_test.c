#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "aov_record.h"
int main(void) {
    unsigned char first[] = {9,9,0,0,1,0x67,1};
    unsigned char second[] = {0,0,0,1,0x65,2,3};
    unsigned char output[16];
    VENC_PACK_S packs[3] = {0};
    VENC_STREAM_S stream = {0};
    stream.pstPack = packs; stream.u32PackCount = 3; stream.u32Seq = 42;
    packs[0].pu8Addr = first; packs[0].u32Len = sizeof(first); packs[0].u32Offset = 2;
    packs[2].pu8Addr = second; packs[2].u32Len = sizeof(second); packs[2].u64PTS = 123456;
    size_t size;
    assert(aov_record_stream_size(&stream, &size) == 0 && size == 12);
    memset(output, 0xCC, sizeof(output));
    assert(aov_record_copy_stream(&stream, output, sizeof(output), &size) == 0);
    assert(memcmp(output, first+2, 5) == 0 && memcmp(output+5, second, 7) == 0);
    assert(aov_record_is_idr(output, size));
    aov_record_stamp_s stamp;
    assert(aov_record_get_stamp(&stream, &stamp) == 0 && stamp.venc_pts == 123456);
    memset(output, 0xCC, sizeof(output));
    assert(aov_record_copy_stream(&stream, output, 11, &size) == -ENOBUFS);
    assert(output[0] == 0xCC && output[15] == 0xCC);
    packs[1].u32Offset = 1;
    assert(aov_record_stream_size(&stream, &size) == -EINVAL);
    packs[1].u32Offset = 0; packs[1].u32Len = 1;
    assert(aov_record_stream_size(&stream, &size) == -EINVAL);
    memset(packs, 0, sizeof(packs));
    assert(aov_record_copy_stream(&stream, NULL, 0, &size) == 0 && size == 0);
    stream.u32PackCount = 0; stream.pstPack = NULL;
    assert(aov_record_copy_stream(&stream, NULL, 0, &size) == 0 && size == 0);
    size_t big_size = 700 * 1024;
    unsigned char *big = malloc(big_size), *copy = malloc(big_size);
    assert(big && copy); memset(big, 0xA5, big_size);
    stream.pstPack = packs; stream.u32PackCount = 1;
    packs[0].pu8Addr = big; packs[0].u32Len = big_size;
    assert(aov_record_copy_stream(&stream, copy, big_size, &size) == 0 && size == big_size);
    assert(memcmp(big, copy, big_size) == 0);
    assert(aov_record_copy_stream(&stream, output, sizeof(output), &size) == -ENOBUFS);
    free(copy); free(big);
    return 0;
}
