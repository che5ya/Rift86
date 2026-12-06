/* Inspect the mapped layout of the default fixture from test_pe_cli.py. */
#include "pe32.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "fixture mapping: %s failed at line %d\n", #expr, __LINE__); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

static int zero_range(const uint8_t *bytes, size_t begin, size_t end)
{
    for (size_t i = begin; i < end; ++i)
        if (bytes[i])
            return 0;
    return 1;
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    FILE *stream = fopen(argv[1], "rb");
    CHECK(stream != NULL);
    uint8_t file[0x600];
    CHECK(fread(file, 1, sizeof file, stream) == sizeof file);
    CHECK(fgetc(stream) == EOF && !ferror(stream));
    fclose(stream);

    R86PeImage image;
    CHECK(r86_pe_load(file, sizeof file, &image) == R86_PE_OK);
    CHECK(image.base == 0x400000 && image.entry == 0x401010);
    CHECK(image.code_rva == 0x1000 && image.code_size == 22);
    CHECK(image.image_size == 0x3000 && image.heap_size == 64 * 1024);
    CHECK(image.size - image.image_size - image.heap_size == 64 * 1024);
    CHECK(zero_range(image.bytes, image.image_size, image.size));
    CHECK(memcmp(image.bytes, file, 0x200) == 0);                  /* Headers */
    CHECK(zero_range(image.bytes, 0x200, 0x1000));                 /* Gap */
    CHECK(memcmp(image.bytes + 0x1000, file + 0x200, 22) == 0);    /* .text */
    CHECK(zero_range(image.bytes, 0x1000 + 22, 0x2000));           /* No raw padding */
    CHECK(memcmp(image.bytes + 0x2000, file + 0x400, 0x200) == 0); /* .data */
    CHECK(zero_range(image.bytes, 0x2200, 0x2230));                /* Virtual tail */
    CHECK(zero_range(image.bytes, 0x2230, image.image_size));      /* Gap */
    free(image.bytes);
    return EXIT_SUCCESS;
}
