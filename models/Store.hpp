#pragma once

#include <unordered_map>
#include <string>
#include <vector>
#include <random>

#define LRU_EVICTION 1
// #define LFU_EVICTION 2
// #define SIEVE_EVICTION 3

class Policy;
class LruPolicy;
//class LfuPolicy;
//class SievePolicy;

class Policy {
public:
    virtual std::string evict() = 0; //evicting a key based on algorithm
    virtual void usage(const std::string& key) = 0; //signify usage for recency/frequency of a key
    virtual void remove(const std::string& key) = 0; //when DEL called on a key
    virtual ~Policy() = default;
};

class LruPolicy : public Policy {
    std::unordered_map<std::string, std::uint64_t> recency;
    std::vector<std::string> keys;
    std::uint64_t time;
    std::mt19937 gen;
public:
    LruPolicy(): gen(std::random_device{}()){
        time = 0;
    }
    void usage(const std::string& key) override {
        if(recency.count(key)==0){
            keys.push_back(key);
        }
        recency[key]=time++;
    }
    std::string evict() override {
        size_t sz = keys.size();
        if(sz==0) throw "cant evict from empty store";

        std::uint64_t leastRecent = time;
        std::string victimKey;
        int victimIdx=0; 
        if(sz<5){
            for(size_t i=0;i<sz;i++){
                if(leastRecent > recency[keys[i]]){
                    leastRecent = recency[keys[i]];
                    victimKey = keys[i];
                    victimIdx = i;
                }
            }
        }else{
            std::uniform_int_distribution<int> dist(0, sz-1);
            for(int i=0;i<5;i++){
                int idx = dist(gen);
                std::string curKey = keys[idx];
                if(leastRecent > recency[curKey]){
                    victimKey = curKey;
                    leastRecent = recency[curKey];
                    victimIdx = idx; 
                }
            }
        }

        recency.erase(victimKey);
        keys[victimIdx] = std::move(keys.back());
        keys.pop_back();

        return victimKey;
    }

    void remove(const std::string& key){ //inefficent O(N) deletion; to be replaced
        int findIdx=-1;
        for(size_t i=0;i<keys.size();i++){
            if(keys[i]==key){
                findIdx = i;
                break;
            }
        }
        if(findIdx==-1) return;

        recency.erase(keys[findIdx]);
        keys[findIdx]=std::move(keys.back());
        keys.pop_back();
    }
};

class Store{
    std::unordered_map<std::string, std::string> db; //will use ENTRY struct later
    size_t max_entries;
    int eviction;
    Policy* policy;
public:
    explicit Store(int max_entries=100, int eviction=LRU_EVICTION){
        if(max_entries <= 0) throw std::string("invalid size");
        if(/*eviction<1 || eviction >3*/ eviction!=1) throw std::string("invalid eviction option");

        this->max_entries = max_entries;
        if(eviction == LRU_EVICTION){
            policy = new LruPolicy();
        }
    }

    Store(const Store&) = delete; //uncopyable store
    Store& operator=(const Store&) = delete;

    void SET(const std::string& key, const std::string& value){
        if(db.count(key)==0){
            if(db.size()==max_entries){
                std::string victim = policy->evict();
                db.erase(victim);
            }
        }

        db[key]=value;
        policy->usage(key);
    }

    std::string GET(const std::string& key){
        if(db.count(key)==0) throw std::string("invalid key");
        policy->usage(key);
        return db[key];
    }

    void DEL(const std::string& key){
        if(db.count(key)==0) throw std::string("invalid key");
        policy->remove(key);
        db.erase(key);
    }

    void expiryCleanup(){
        
    }

    ~Store(){
        delete policy;
    }
};