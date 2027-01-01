#pragma once

#include "BasePolicy.hpp"
#include <unordered_map>
#include <random>
#include <vector>
#include <chrono>
#include <algorithm>
#include <cstdlib>

struct LfuEntry {
    uint64_t frequency = 0;
    size_t keysIdx;
    int64_t expiry = -1;
};

class LfuPolicy : public BasePolicy {
    std::unordered_map<std::string, LfuEntry> frequencies;
    std::vector<std::string> keys;
    std::mt19937 gen{std::random_device{}()};

    int64_t getNow() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count();
    }

    void swapBackPop(const std::string& key) {
        size_t lastIdx = keys.size() - 1;
        size_t curIdx = frequencies[key].keysIdx;

        if (curIdx == lastIdx) {
            frequencies.erase(key);
            keys.pop_back();
        } else {
            frequencies.erase(key);
            keys[curIdx] = std::move(keys[lastIdx]);
            frequencies[keys[curIdx]].keysIdx = curIdx;
            keys.pop_back();
        }
    }

public:
    void push(const std::string& key, int64_t expiry = -1) override {
        auto entry = frequencies.find(key);
        if (entry == frequencies.end()) {
            keys.push_back(key);
            int64_t keyExpiry = expiry == -1 ? -1 : getNow() + expiry;
            frequencies[key] = {0, keys.size() - 1, keyExpiry};
        } else if (expiry != -1) {
            entry->second.expiry = getNow() + expiry;
        }
    }

    void usage(const std::string& key) override {
        ++frequencies[key].frequency;
    }

    std::string evict() override {
        size_t sz = keys.size();
        if (sz == 0) throw std::string("cant evict from empty store");

        std::uniform_int_distribution<size_t> dist(0, sz - 1);
        std::string victimKey = keys[dist(gen)];
        size_t sampleCount = std::min<size_t>(5, sz);
        for (size_t i = 1; i < sampleCount; ++i) {
            const std::string& curKey = keys[dist(gen)];
            if (frequencies[curKey].frequency < frequencies[victimKey].frequency) {
                victimKey = curKey;
            }
        }

        swapBackPop(victimKey);
        return victimKey;
    }

    void remove(const std::string& key) override {
        swapBackPop(key);
    }

    std::vector<std::string> clearExpired() override {
        int sz = static_cast<int>(keys.size());
        std::vector<std::string> expiredKeys;
        for (int i = 0; i < std::min(20, sz) && !keys.empty(); ++i) {
            int idx = rand() % keys.size();
            if (frequencies[keys[idx]].expiry != -1 && frequencies[keys[idx]].expiry <= getNow()) {
                expiredKeys.push_back(keys[idx]);
                swapBackPop(keys[idx]);
            }
        }
        return expiredKeys;
    }

    bool isExpired(const std::string& key) override {
        return frequencies[key].expiry != -1 && frequencies[key].expiry <= getNow();
    }

    int64_t getExpiry(const std::string& key) override {
        if (frequencies[key].expiry == -1) return -1;
        int64_t sysNow = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()
        ).count();
        return (frequencies[key].expiry - getNow()) + sysNow;
    }
};
