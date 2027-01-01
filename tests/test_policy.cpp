#include <catch2/catch_test_macros.hpp>
#include "models/Store.hpp"

TEST_CASE("Store rejects unsupported eviction options", "[store][eviction]") {
    REQUIRE_THROWS_AS(Store(10, 0), std::string);
    REQUIRE_THROWS_AS(Store(10, 3), std::string);
}

TEST_CASE("LFU evicts a low frequency key", "[store][lfu]") {
    // Five low-frequency candidates make the frequently used key very unlikely
    // to be the worst sampled candidate.
    for (int attempt = 0; attempt < 10; ++attempt) {
        Store store(6, LFU_EVICTION);
        std::string aofBuffer;
        store.setAofBuffer(&aofBuffer);

        for (int i = 0; i < 6; ++i) {
            store.SET("k" + std::to_string(i), "v" + std::to_string(i));
        }
        for (int i = 0; i < 20; ++i) {
            REQUIRE(store.GET("k0") == "v0");
        }
        store.SET("new", "value");

        REQUIRE(store.GET("k0") == "v0");
        REQUIRE(store.GET("new") == "value");
    }
}

TEST_CASE("LFU usage increases frequency and updating a value preserves it", "[store][lfu]") {
    Store store(6, LFU_EVICTION);
    std::string aofBuffer;
    store.setAofBuffer(&aofBuffer);

    for (int i = 0; i < 6; ++i) {
        store.SET("k" + std::to_string(i), "v" + std::to_string(i));
    }
    for (int i = 0; i < 10; ++i) {
        REQUIRE(store.GET("k0") == "v0");
    }
    store.SET("k0", "updated");
    REQUIRE(store.GET("k0") == "updated");
    store.SET("new", "value");
    REQUIRE(store.GET("k0") == "updated");
}

TEST_CASE("LRU sampled eviction favors old entries", "[store][lru]") {
    for (int attempt = 0; attempt < 10; ++attempt) {
        Store store(6, LRU_EVICTION);
        std::string aofBuffer;
        store.setAofBuffer(&aofBuffer);

        for (int i = 0; i < 6; ++i) {
            store.SET("k" + std::to_string(i), "v" + std::to_string(i));
        }
        for (int i = 0; i < 20; ++i) {
            REQUIRE(store.GET("k0") == "v0");
        }
        store.SET("new", "value");

        REQUIRE(store.GET("k0") == "v0");
        REQUIRE(store.GET("new") == "value");
    }
}

TEST_CASE("LFU handles expiry on GET and expiry cleanup", "[store][lfu][expiry]") {
    Store getStore(4, LFU_EVICTION);
    std::string getAofBuffer;
    getStore.setAofBuffer(&getAofBuffer);
    getStore.SET("expired-on-get", "value", 0);
    REQUIRE_FALSE(getStore.GET("expired-on-get").has_value());

    Store cleanupStore(4, LFU_EVICTION);
    std::string cleanupAofBuffer;
    cleanupStore.setAofBuffer(&cleanupAofBuffer);
    cleanupStore.SET("expired-on-cleanup", "value", 0);
    cleanupStore.expiryCleanup();
    REQUIRE_FALSE(cleanupStore.GET("expired-on-cleanup").has_value());
}

TEST_CASE("LFU policy remains consistent after DEL and eviction", "[store][lfu]") {
    Store store(2, LFU_EVICTION);
    std::string aofBuffer;
    store.setAofBuffer(&aofBuffer);

    store.SET("removed", "value");
    store.SET("kept", "value");
    store.DEL("removed");
    store.SET("added", "value");
    REQUIRE_FALSE(store.GET("removed").has_value());
    store.SET("third", "value");
    REQUIRE(store.GET("third") == "value");
}

TEST_CASE("LFU preserves an existing expiry unless given a new expiry", "[store][lfu][expiry]") {
    Store store(4, LFU_EVICTION);
    std::string aofBuffer;
    store.setAofBuffer(&aofBuffer);

    store.SET("key", "first", 10000);
    store.SET("key", "updated");
    REQUIRE(store.GET("key") == "updated");

    store.SET("key", "expires-now", 0);
    REQUIRE_FALSE(store.GET("key").has_value());
}
