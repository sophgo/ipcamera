/* Real PQ file I/O; mock only the hardware-dependent ISP import. */
#include <assert.h>
#include "../src/aov_pipeline.c"

static unsigned char *expected;
static size_t expected_size;
static int imports;
static CVI_S32 import_result;

CVI_S32 CVI_BIN_LoadParamFromBinEx(enum CVI_BIN_SECTION_ID id, CVI_U8 *data, CVI_U32 size)
{
    assert(id == CVI_BIN_ID_ISP0);
    assert(size == expected_size && !memcmp(data, expected, size));
    ++imports;
    return import_result;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    FILE *fp = fopen(argv[1], "rb");
    assert(fp && !fseek(fp, 0, SEEK_END));
    long size = ftell(fp);
    assert(size > (long)sizeof(CVI_BIN_HEADER));
    expected_size = (size_t)size;
    expected = malloc(expected_size);
    assert(expected && !fseek(fp, 0, SEEK_SET));
    assert(fread(expected, 1, expected_size, fp) == expected_size);
    fclose(fp);

    assert(!pipeline_load_pq(argv[1]) && imports == 1);
    import_result = (CVI_S32)CVI_BIN_DATA_ERR;
    assert(pipeline_load_pq(argv[1]) == -1 && imports == 2);

    char path[4096];
    snprintf(path, sizeof(path), "%s/missing.bin", argv[2]);
    assert(pipeline_load_pq(path) == -1 && imports == 2);
    snprintf(path, sizeof(path), "%s/short.bin", argv[2]);
    fp = fopen(path, "wb");
    assert(fp && !fclose(fp));
    assert(pipeline_load_pq(path) == -1 && imports == 2);
    fp = fopen(path, "wb");
    assert(fp && fwrite(expected, 1, 16, fp) == 16 && !fclose(fp));
    assert(pipeline_load_pq(path) == -1 && imports == 2);

    free(expected);
    puts("PQ full-file ISP0 import, SDK rejection, missing/empty/truncated input: PASS");
    return 0;
}
