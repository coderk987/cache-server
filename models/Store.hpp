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
#include <optional>
#include "UniqueFd.hpp"

#define LRU_EVICTION 1
#define LFU_EVICTION 2
// #define SIEVE_EVICTION 3

#include "policy/BasePolicy.hpp"
#include "policy/LruPolicy.hpp"
#include "policy/LfuPolicy.hpp"

class Store{
    std::unordered_map<std::string, std::string> db; //will use ENTRY struct later
    size_t max_entries;
    int eviction;
    BasePolicy* policy;
    std::string* aofBuf;
public:
    explicit Store(int max_entries=10000, int eviction=LRU_EVICTION){
        if(max_entries <= 0) throw std::string("invalid size");
        if(eviction != LRU_EVICTION && eviction != LFU_EVICTION) throw std::string("invalid eviction option");

        this->max_entries = max_entries;
        if(eviction == LRU_EVICTION){
            policy = new LruPolicy();
        }else{
            policy = new LfuPolicy();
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

        if (aofBuf!=nullptr) {
            aofBuf->append(cmnd);
        }
    }

    std::optional<std::string> GET(const std::string& key){
        auto entry = db.find(key);
        if(entry == db.end()) return std::nullopt;
        if(policy->isExpired(key)){
            db.erase(entry);
            policy->remove(key);
            return std::nullopt;
        }
        policy->usage(key);
        return entry->second;
    }

    void DEL(const std::string& key){
        if(db.count(key)==0) return;
        policy->remove(key);
        db.erase(key);

        std::string cmnd = "*2\r\n$3\r\nDEL\r\n";
        cmnd += "$"+std::to_string(key.size())+"\r\n"+key+"\r\n";

        if (aofBuf!=nullptr) {
            aofBuf->append(cmnd);
        }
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