#include <catch2/catch_test_macros.hpp>
#include "models/Store.hpp"

TEST_CASE("Store SET and GET basic operations", "[store]") {
    Store store(10, LRU_EVICTION);

    store.SET("a", "1");
    store.SET("b", "2");

    REQUIRE(store.GET("a") == "1");
    REQUIRE(store.GET("b") == "2");
}

TEST_CASE("Store DEL removes key", "[store]") {
    Store store(10, LRU_EVICTION);

    store.SET("k", "val");
    store.DEL("k");

    REQUIRE_THROWS(store.GET("k"));
}

TEST_CASE("Store evicts when at capacity", "[store]") {
    Store store(3, LRU_EVICTION);

    store.SET("k1", "v1");
    store.SET("k2", "v2");
    store.SET("k3", "v3");
    // Access k1 and k2 so k3 is the least recently used
    REQUIRE(store.GET("k1") == "v1");
    REQUIRE(store.GET("k2") == "v2");

    store.SET("k4", "v4");

    REQUIRE_THROWS(store.GET("k3"));
    REQUIRE(store.GET("k4") == "v4");
}