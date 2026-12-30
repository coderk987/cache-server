#pragma once

#include <unordered_map>
#include <string>
#include <vector>
#include <random>
#include <chrono>
#include <algorithm>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#include <cstdio>
#include <cstdint>
#include "UniqueFd.hpp"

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
    virtual void push(const std::string& key,int64_t expiry) = 0;
    virtual std::vector<std::string> clearExpired() = 0;
    virtual bool isExpired(const std::string& key) = 0;
    virtual int64_t getExpiry(const std::string& key) = 0;
    virtual ~Policy() = default;
};

struct LruEntry{
    uint64_t recency=0;
    size_t keysIdx;
    int64_t expiry=-1;
};

class LruPolicy : public Policy {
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
            keys.pop_back();
            recency.erase(key);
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
        if(sz==0) throw std::string("cant evict from empty store");

        std::uint64_t leastRecent = time;
        std::string victimKey;
        //int victimIdx=0; 
        if(sz<5){
            for(size_t i=0;i<sz;i++){
                if(leastRecent > recency[keys[i]].recency){
                    leastRecent = recency[keys[i]].recency;
                    victimKey = keys[i];
                }
            }
        }else{
            std::uniform_int_distribution<int> dist(0, sz-1);
            for(int i=0;i<5;i++){
                int idx = dist(gen);
                std::string curKey = keys[idx];
                if(leastRecent > recency[curKey].recency){
                    victimKey = curKey;
                    leastRecent = recency[curKey].recency;
                }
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

class Store{
    std::unordered_map<std::string, std::string> db; //will use ENTRY struct later
    size_t max_entries;
    int eviction;
    Policy* policy;
    std::string* aofBuf;
public:
    explicit Store(int max_entries=100, int eviction=LRU_EVICTION){
        if(max_entries <= 0) throw std::string("invalid size");
        if(/*eviction<1 || eviction >3*/ eviction!=1) throw std::string("invalid eviction option");

        this->max_entries = max_entries;
        if(eviction == LRU_EVICTION){
            policy = new LruPolicy();
        }
        aofBuf = nullptr;
    }

    void setAofBuffer(std::string* buf){
        this->aofBuf = buf;
    }

    Store(const Store&) = delete; //uncopyable store
    Store& operator=(const Store&) = delete;

    void SET(const std::string& key, const std::string& value, int64_t expiry=-1){
        if(db.count(key)==0){
            if(db.size()==max_entries){
                std::string victim = policy->evict();
                db.erase(victim);
            }
        }

        db[key]=value;
        policy->push(key, expiry);

        std::string cmnd = "*4\r\n";
        cmnd+="$3\r\nSET\r\n";
        cmnd+="$"+std::to_string(key.size())+"\r\n"+key+"\r\n";
        cmnd+="$"+std::to_string(value.size())+"\r\n"+value+"\r\n";
        std::string expStr = std::to_string(expiry);
        cmnd+="$"+std::to_string(expStr.size())+"\r\n"+expStr+"\r\n";

        (*aofBuf) = (*aofBuf)+cmnd;
    }

    std::string GET(const std::string& key){
        if(db.count(key)==0) throw std::string("invalid key");
        if(policy->isExpired(key)){
            db.erase(key);
            policy->remove(key);
            throw std::string("invalid key");
        }
        policy->usage(key);
        return db[key];
    }

    void DEL(const std::string& key){
        if(db.count(key)==0) throw std::string("invalid key");
        policy->remove(key);
        db.erase(key);
    }

    void expiryCleanup(){
        for(auto&k : policy->clearExpired()){
            db.erase(k);
        }
    }

    bool formSnapshot(){
        UniqueFd newRdb(open("tmpsnapshot.rdb", O_CREAT | O_WRONLY | O_TRUNC, 0644));
        for(const auto& [key, value]:db){
            if(policy->isExpired(key)){
                continue;
            }else{
                std::string unixTTL = std::to_string(policy->getExpiry(key));
                std::string cmnd = "";
                if(unixTTL=="-1"){
                    cmnd += "*3\r\n$3\r\nSET\r\n";
                    cmnd += "$"+std::to_string(key.length())+"\r\n"+key+"\r\n";
                    cmnd += "$"+std::to_string(value.length())+"\r\n"+value+"\r\n";
                }else{
                    cmnd += "*5\r\n$3\r\nSET\r\n";
                    cmnd += "$"+std::to_string(key.length())+"\r\n"+key+"\r\n";
                    cmnd += "$"+std::to_string(value.length())+"\r\n"+value+"\r\n";
                    cmnd += "$4\r\nPXAT\r\n";
                    cmnd += "$"+std::to_string(unixTTL.length())+"\r\n"+unixTTL+"\r\n";
                }
                if(write(newRdb.get(), cmnd.c_str(), cmnd.length())==-1) return false;
            }
        }
        if (fdatasync(newRdb.get()) == -1) return false;
        return rename("tmpsnapshot.rdb", "snapshot.rdb")==0;
    }

    ~Store(){
        delete policy;
    }
};