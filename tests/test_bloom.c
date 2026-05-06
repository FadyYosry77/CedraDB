#include "storage/bloom.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_bloom failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int make_path(char *buffer, size_t size)
{
    int written = snprintf(buffer, size, "/tmp/cedardb_test_bloom_%ld.bloom", (long)getpid());
    return written > 0 && (size_t)written < size;
}

int main(void)
{
    BloomFilter bf;
    BloomFilter loaded;
    char path[1024];
    int false_count = 0;
    int i = 0;

    memset(&bf, 0, sizeof(bf));
    memset(&loaded, 0, sizeof(loaded));

    if (!expect_true(make_path(path, sizeof(path)), "path should fit") ||
        !expect_true(bloom_init(&bf, 2048, 3), "bloom init should succeed") ||
        !expect_true(bloom_add(&bf, "alpha"), "add alpha should succeed") ||
        !expect_true(bloom_add(&bf, "beta"), "add beta should succeed") ||
        !expect_true(bloom_add(&bf, "gamma"), "add gamma should succeed") ||
        !expect_true(bloom_might_contain(&bf, "alpha"), "alpha should be maybe present") ||
        !expect_true(bloom_might_contain(&bf, "beta"), "beta should be maybe present")) {
        bloom_free(&bf);
        unlink(path);
        return 1;
    }

    for (i = 0; i < 100; i++) {
        char key[64];
        int written = snprintf(key, sizeof(key), "missing-%d", i);
        if (written <= 0 || (size_t)written >= sizeof(key)) {
            bloom_free(&bf);
            unlink(path);
            return 1;
        }
        if (!bloom_might_contain(&bf, key)) {
            false_count++;
        }
    }

    if (!expect_true(false_count > 80, "most unrelated keys should be definite misses") ||
        !expect_true(bloom_save(&bf, path), "bloom save should succeed") ||
        !expect_true(bloom_load(&loaded, path), "bloom load should succeed") ||
        !expect_true(bloom_might_contain(&loaded, "gamma"), "loaded bloom should contain gamma") ||
        !expect_true(!bloom_might_contain(&loaded, "definitely-not-there"), "loaded bloom should reject a missing key")) {
        bloom_free(&bf);
        bloom_free(&loaded);
        unlink(path);
        return 1;
    }

    bloom_free(&bf);
    bloom_free(&loaded);
    unlink(path);
    printf("test_bloom passed\n");
    return 0;
}
