#pragma once

#include "BasePolicy.hpp"
#include <unordered_map>
#include <random>
#include <chrono>
#include <algorithm>
#include <cstdlib>

struct LruEntry{
    uint64_t recency=0;
    size_t keysIdx;
    int64_t expiry=-1;
};

class LruPolicy : public BasePolicy {
    std::unordered_map<std::string, struct LruEntry> recency;
    std::vector<std::string> keys;
    std::uint64_t time;
    std::mt19937 gen;

    int64_t getNow(){
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count();
    }

    void swapBackPop(const std::string& key){
        size_t lastIdx = keys.size()-1;
        size_t curIdx = recency[key].keysIdx;

        if(curIdx==lastIdx){
            recency.erase(key);
            keys.pop_back();
        }else{
            recency.erase(key);
            keys[curIdx]=std::move(keys[lastIdx]);
            recency[keys[curIdx]].keysIdx = curIdx;
            keys.pop_back();
        }
    }
public:
    LruPolicy(): gen(std::random_device{}()){
        time = 0;
    }
    void push(const std::string& key, int64_t expiry=-1) override {
        if(recency.count(key)==0) keys.push_back(key);
        int64_t keyExpiry;
        if(expiry==-1) keyExpiry = -1;
        else keyExpiry = getNow()+expiry;
        size_t keyIdx = keys.size()-1;
        if(recency.count(key)>0){
            keyIdx = recency[key].keysIdx;
            if(expiry==-1) keyExpiry = recency[key].expiry;
        }
        recency[key]={time++, keyIdx, keyExpiry};
    }
    void usage(const std::string& key) override {
        recency[key].recency=time++;
    }
    std::string evict() override {
        size_t sz = keys.size();
        if (sz == 0) throw std::string("cant evict from empty store");

        std::uniform_int_distribution<size_t> dist(0, sz - 1);
        std::string victimKey = keys[dist(gen)];
        size_t sampleCount = std::min<size_t>(5, sz);
        for (size_t i = 1; i < sampleCount; ++i) {
            const std::string& curKey = keys[dist(gen)];
            if (recency[curKey].recency < recency[victimKey].recency) {
                victimKey = curKey;
            }
        }

        swapBackPop(victimKey);
        return victimKey;
    }

    void remove(const std::string& key){
        swapBackPop(key);
    }

    std::vector<std::string> clearExpired(){
        int sz = keys.size();
        std::vector<std::string> expiredKeys;
        for(int i=0;i<std::min(20, sz) && !keys.empty();i++){
            int idx = rand()%keys.size();
            if(recency[keys[idx]].expiry!=-1 && recency[keys[idx]].expiry <= getNow()){
                expiredKeys.push_back(keys[idx]);
                swapBackPop(keys[idx]);              
            }
        }

        return expiredKeys;
    }

    bool isExpired(const std::string& key){
        return (recency[key].expiry!=-1) && (recency[key].expiry <= getNow());
    }

    int64_t getExpiry(const std::string &key){
        if(recency[key].expiry==-1) return -1;
        int64_t sysNow = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()
        ).count();
        return (recency[key].expiry-getNow())+sysNow;
    }
};

