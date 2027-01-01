#include <catch2/catch_test_macros.hpp>
#include "models/Store.hpp"

TEST_CASE("Store SET and GET basic operations", "[store]") {
    Store store(10, LRU_EVICTION);
    std::string aofBuffer;
    store.setAofBuffer(&aofBuffer);

    store.SET("a", "1");
    store.SET("b", "2");

    REQUIRE(store.GET("a") == "1");
    REQUIRE(store.GET("b") == "2");
}

TEST_CASE("Store DEL removes key", "[store]") {
    Store store(10, LRU_EVICTION);
    std::string aofBuffer;
    store.setAofBuffer(&aofBuffer);

    store.SET("k", "val");
    store.DEL("k");

    REQUIRE_FALSE(store.GET("k").has_value());
}

TEST_CASE("Store evicts when at capacity", "[store]") {
    Store store(3, LRU_EVICTION);
    std::string aofBuffer;
    store.setAofBuffer(&aofBuffer);

    store.SET("k1", "v1");
    store.SET("k2", "v2");
    store.SET("k3", "v3");
    REQUIRE(store.GET("k1") == "v1");
    REQUIRE(store.GET("k2") == "v2");

    store.SET("k4", "v4");

    REQUIRE(store.GET("k4") == "v4");
    int missingKeys = 0;
    for (const std::string key : {"k1", "k2", "k3"}) {
        if (!store.GET(key).has_value()) {
            ++missingKeys;
        }
    }
    REQUIRE(missingKeys == 1);
}
