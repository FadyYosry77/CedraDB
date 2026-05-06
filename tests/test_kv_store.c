#include "storage/kv_store.h"

#include <stdio.h>
#include <string.h>

static int expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "test_kv_store failed: %s\n", message);
        return 0;
    }

    return 1;
}

static int expect_string(const char *actual, const char *expected, const char *message)
{
    if (actual == 0 || strcmp(actual, expected) != 0) {
        fprintf(stderr, "test_kv_store failed: %s\n", message);
        return 0;
    }

    return 1;
}

int main(void)
{
    KVStore store;

    if (!expect_true(kv_store_init(&store, 16), "init should succeed")) {
        return 1;
    }

    if (!expect_true(kv_store_get(&store, "missing") == 0, "missing key should not be found")) {
        kv_store_free(&store);
        return 1;
    }

    if (!expect_true(kv_store_put(&store, "user:1", "Linda"), "put should succeed")) {
        kv_store_free(&store);
        return 1;
    }

    if (!expect_string(kv_store_get(&store, "user:1"), "Linda", "get should return inserted value")) {
        kv_store_free(&store);
        return 1;
    }

    if (!expect_true(kv_store_put(&store, "user:1", "Grace Hopper"), "update should succeed")) {
        kv_store_free(&store);
        return 1;
    }

    if (!expect_string(kv_store_get(&store, "user:1"), "Grace Hopper", "get should return updated value")) {
        kv_store_free(&store);
        return 1;
    }

    if (!expect_true(kv_store_del(&store, "user:1"), "delete existing key should succeed")) {
        kv_store_free(&store);
        return 1;
    }

    if (!expect_true(kv_store_get(&store, "user:1") == 0, "deleted key should not be found")) {
        kv_store_free(&store);
        return 1;
    }

    if (!expect_true(kv_store_del(&store, "missing"), "delete missing key should still succeed")) {
        kv_store_free(&store);
        return 1;
    }

    kv_store_free(&store);
    if (!expect_true(store.buckets == 0 && store.bucket_count == 0, "free should reset store")) {
        return 1;
    }

    printf("test_kv_store passed\n");
    return 0;
}
