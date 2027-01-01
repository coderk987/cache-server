#pragma once

#include <string>
#include <vector>
#include <cstdint>

class BasePolicy {
public:
    virtual std::string evict() = 0; //evicting a key based on algorithm
    virtual void usage(const std::string& key) = 0; //signify usage for recency/frequency of a key
    virtual void remove(const std::string& key) = 0; //when DEL called on a key
    virtual void push(const std::string& key,int64_t expiry) = 0;
    virtual std::vector<std::string> clearExpired() = 0;
    virtual bool isExpired(const std::string& key) = 0;
    virtual int64_t getExpiry(const std::string& key) = 0;
    virtual ~BasePolicy() = default;
};
