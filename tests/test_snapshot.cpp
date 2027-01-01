#include <catch2/catch_test_macros.hpp>
#include "models/Client.hpp"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <system_error>
#include <unordered_map>
#include <sys/socket.h>

namespace {
class TemporaryWorkingDirectory {
    std::filesystem::path originalPath;
    std::filesystem::path temporaryPath;

public:
    TemporaryWorkingDirectory()
        : originalPath(std::filesystem::current_path()) {
        std::random_device random;
        temporaryPath = std::filesystem::temp_directory_path() /
            ("cache_snapshot_test_" + std::to_string(random()));
        std::filesystem::create_directories(temporaryPath);
        std::filesystem::current_path(temporaryPath);
    }

    ~TemporaryWorkingDirectory() {
        std::error_code error;
        std::filesystem::current_path(originalPath, error);
        std::filesystem::remove_all(temporaryPath, error);
    }
};

std::string readClientResponse(int fd) {
    std::string response;
    char character;
    while (recv(fd, &character, 1, 0) == 1) {
        response.push_back(character);
        if (character == '\n') return response;
    }
    return response;
}
}

TEST_CASE("Store snapshot restores random keys, TTLs, and binary strings", "[store][snapshot]") {
    TemporaryWorkingDirectory temporaryWorkingDirectory;
    constexpr int entryCount = 40;
    std::unordered_map<std::string, std::string> expected;

    Store originalStore(entryCount + 10, LRU_EVICTION);
    std::string originalAofBuffer;
    originalStore.setAofBuffer(&originalAofBuffer);

    std::mt19937 random(42);
    std::uniform_int_distribution<int> character('a', 'z');
    for (int i = 0; i < entryCount; ++i) {
        std::string key = "key_" + std::to_string(i) + "_";
        std::string value;
        for (int j = 0; j < 24; ++j) {
            key.push_back(static_cast<char>(character(random)));
            value.push_back(static_cast<char>(character(random)));
        }
        expected.emplace(key, value);
        originalStore.SET(key, value);
    }

    originalStore.SET("live-ttl", "still-live", 10000);
    expected["live-ttl"] = "still-live";
    originalStore.SET("expired-ttl", "expired", 0);
    originalStore.SET("overwrite-key", "old-value");
    originalStore.SET("overwrite-key", "new-value");
    expected["overwrite-key"] = "new-value";
    originalStore.SET("deleted-key", "must-not-be-snapshotted");
    originalStore.DEL("deleted-key");

    expected[""] = "empty-key";
    originalStore.SET("", "empty-key");
    expected["empty-value"] = "";
    originalStore.SET("empty-value", "");
    expected["crlf-value"] = "a\r\nb";
    originalStore.SET("crlf-value", "a\r\nb");
    expected[std::string("hello\0world", 11)] = "nul-key";
    originalStore.SET(std::string("hello\0world", 11), "nul-key");
    expected["nul-value"] = std::string("hello\0world", 11);
    originalStore.SET("nul-value", std::string("hello\0world", 11));

    REQUIRE(originalStore.formSnapshot());

    std::ifstream snapshotFile("snapshot.rdb", std::ios::binary);
    REQUIRE(snapshotFile.good());
    const std::string snapshotContents{
        std::istreambuf_iterator<char>(snapshotFile),
        std::istreambuf_iterator<char>()
    };
    REQUIRE(snapshotContents.find("expired-ttl") == std::string::npos);
    REQUIRE(snapshotContents.find("deleted-key") == std::string::npos);
    REQUIRE(snapshotContents.find("PXAT") != std::string::npos);
    REQUIRE(snapshotContents.find("must-not-be-snapshotted") == std::string::npos);
    REQUIRE(snapshotContents.find("old-value") == std::string::npos);

    Store restoredStore(entryCount + 10, LRU_EVICTION);
    std::string restoredAofBuffer;
    restoredStore.setAofBuffer(&restoredAofBuffer);

    int clientSockets[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM, 0, clientSockets) == 0);
    Client snapshotClient(clientSockets[0], &restoredStore);
    UniqueFd responseSocket(clientSockets[1]);
    snapshotClient.decode(snapshotContents);

    const size_t restoredCount = expected.size(); // Expired key was omitted.
    for (size_t i = 0; i < restoredCount; ++i) {
        REQUIRE(readClientResponse(responseSocket.get()) == "+OK\r\n");
    }

    for (const auto& [key, value] : expected) {
        REQUIRE(restoredStore.GET(key) == value);
    }
    REQUIRE_FALSE(restoredStore.GET("expired-ttl").has_value());
    REQUIRE_FALSE(restoredStore.GET("deleted-key").has_value());
}
