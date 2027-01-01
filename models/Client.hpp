#pragma once

#include "UniqueFd.hpp"
#include <vector>
#include <string>
#include "Store.hpp"
#include <sys/socket.h>

enum class ReadStatus{
    noWait, //start must be *
    sizeWait, //incomplete size of args array, waiting for more numbers
    lenWait, //incomplete length of bulk string, waiting for more numbers or $
    strWait, //incomplete bulk string, waiting for more chars
};

class Client{
    UniqueFd socketFd;
    std::vector<std::string> args;
    ReadStatus status;
    int remainingArgs;
    int remainingChars;
    std::string curBuf;
    bool isError;
    bool isIncomplete;
    Store* store;
    std::string outBuf;
    size_t outOff = 0;
    //TODO: later a bitset of permissions CRUD
public:
    bool wantWrite;
    Client(int fd=-1, Store* _store=nullptr) : socketFd(fd) {
        store = _store;
        reset();
    }

    void reset(){
        remainingArgs=0;
        remainingChars=0;
        status=ReadStatus::noWait;
        args.clear();
        curBuf="";
        isError = false;
        isIncomplete = false;
    }

    bool hasPendingWrite() const {
        return outOff < outBuf.size();
    }

    int get(){
        return socketFd.get();
    }

    bool flush() { // returns false only on fatal socket error
        while (outOff < outBuf.size()) {
            ssize_t n = ::send(socketFd.get(), outBuf.data() + outOff, outBuf.size() - outOff, MSG_NOSIGNAL);
            if (n > 0) {
                outOff += static_cast<std::size_t>(n);
            }else if (n == -1 && errno == EINTR) {
                continue;
            } else if (n == -1 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                return true; // register EPOLLOUT in your event loop
            } else {
                return false; // close client
            }
        }
        outBuf.clear();
        outOff = 0;
        return true;
    }

    void respond() {
        auto sendReply = [this](const std::string& resp) {
            outBuf.append(resp);
        };

        if (isError || isIncomplete) {
            sendReply("-ERR\r\n");
            return;
        }
        if (args.empty()) {
            sendReply("-ERR empty command\r\n");
            return;
        }

        std::string response;
        std::string& cmnd = args[0];
        for (char& c : cmnd) {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }

        if (cmnd == "GET") {
            if (args.size() != 2) {
                response = "-ERR wrong number of arguments for 'GET'\r\n";
            } else {
                const std::optional<std::string> value = store->GET(args[1]);
                if (!value) {
                    response = "$-1\r\n";
                } else {
                    response = "$" + std::to_string(value->size()) + "\r\n" + *value + "\r\n";
                }
            }
        } else if (cmnd == "SET") {
            if (args.size() != 3 && args.size() != 5) {
                response = "-ERR syntax error\r\n";
            } else {
                try {
                    int64_t ttlMs = -1;
                    bool alreadyExpired = false;

                    if (args.size() == 5) {
                        std::string opt = args[3];
                        for (char& c : opt) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));

                        size_t pos = 0;
                        int64_t rawVal = std::stoll(args[4], &pos);
                        if (pos != args[4].size()) {
                            throw std::string("ERR value is not an integer or out of range");
                        }

                        auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch()
                        ).count();

                        if (opt == "EX") {
                            ttlMs = rawVal * 1000;
                            if (ttlMs <= 0) alreadyExpired = true;
                        } else if (opt == "PX") {
                            ttlMs = rawVal;
                            if (ttlMs <= 0) alreadyExpired = true;
                        } else if (opt == "EXAT") {
                            ttlMs = (rawVal * 1000) - nowMs;
                            if (ttlMs <= 0) alreadyExpired = true;
                        } else if (opt == "PXAT") {
                            ttlMs = rawVal - nowMs;
                            if (ttlMs <= 0) alreadyExpired = true;
                        } else {
                            throw std::string("ERR syntax error");
                        }
                    }

                    if (alreadyExpired) {
                        store->DEL(args[1]);
                    } else {
                        store->SET(args[1], args[2], ttlMs);
                    }
                    response = "+OK\r\n";
                } catch (const std::string& errmsg) {
                    response = "-" + errmsg + "\r\n";
                } catch (...) {
                    response = "-ERR value is not an integer or out of range\r\n";
                }
            }
        } else if (cmnd == "DEL") {
            if (args.size() != 2) {
                response = "-ERR wrong number of arguments for 'DEL'\r\n";
            } else {
                try {
                    store->DEL(args[1]);
                    response = "+OK\r\n";
                } catch (const std::string& errmsg) {
                    response = "-" + errmsg + "\r\n";
                }
            }
        } else if (cmnd == "PING") {
            response = "+PONG\r\n";
        } else {
            response = "-ERR unknown command\r\n";
        }

        sendReply(response);
    }

    bool decode(std::string_view buf) {
        // Safe non-negative integer parser => rejects empty, non-digits, and overflow
        auto parseNonNegInt = [](const std::string& s, std::size_t start, int maxVal, int& out) -> bool {
            if (start >= s.size()) return false;
            long long val = 0;
            for (std::size_t i = start; i < s.size(); ++i) {
                char c = s[i];
                if (c < '0' || c > '9') return false;
                val = val * 10 + (c - '0');
                if (val > maxVal) return false;
            }
            out = static_cast<int>(val);
            return true;
        };

        constexpr int MAX_ARGS = 1024;
        constexpr int MAX_BULK_LEN = 64 * 1024 * 1024; // 64 MB standard

        std::size_t curIdx = 0;

        while (curIdx < buf.size()) {
            if (status == ReadStatus::noWait) {
                if (buf[curIdx] != '*') { //needs args size
                    isError = true;
                    respond();
                    reset();
                    break;
                }
                curIdx++;
                curBuf.clear();
                isIncomplete = true;
                status = ReadStatus::sizeWait;
            } else if (status == ReadStatus::sizeWait) {
                std::size_t nextPos = buf.find("\r\n", curIdx);
                if (nextPos == std::string::npos) {
                    // incomplete args count, keep collecting digits
                    curBuf.append(buf, curIdx, buf.size() - curIdx);
                    isIncomplete = true;
                    break;
                }

                // finished args count line
                curBuf.append(buf, curIdx, nextPos - curIdx);
                curIdx = nextPos + 2;

                int count = 0;
                if (!parseNonNegInt(curBuf, 0, MAX_ARGS, count) || count == 0) {
                    isError = true;
                    respond();
                    reset();
                    break;
                }

                remainingArgs = count;
                args.clear();
                args.reserve(static_cast<std::size_t>(count));
                curBuf.clear();
                isIncomplete = true;
                status = ReadStatus::lenWait;
            } else if (status == ReadStatus::lenWait) {
                std::size_t nextPos = buf.find("\r\n", curIdx);
                if (nextPos == std::string::npos) {
                    // incomplete bulk length, keep collecting '$' / digits
                    curBuf.append(buf, curIdx, buf.size() - curIdx);
                    if (!curBuf.empty() && curBuf[0] != '$') {
                        isError = true;
                        respond();
                        reset();
                        break;
                    }
                    isIncomplete = true;
                    break;
                }

                // finished bulk length line
                curBuf.append(buf, curIdx, nextPos - curIdx);
                curIdx = nextPos + 2;

                if (curBuf.empty() || curBuf[0] != '$') {
                    isError = true;
                    respond();
                    reset();
                    break;
                }

                int len = 0;
                if (!parseNonNegInt(curBuf, 1, MAX_BULK_LEN, len)) {
                    isError = true;
                    respond();
                    reset();
                    break;
                }

                remainingChars = len;
                curBuf.clear();
                isIncomplete = true;
                status = ReadStatus::strWait;
            } else if (status == ReadStatus::strWait) {
                // Read exact byte count first (so '\r\n' inside a value won't break parsing)
                if (remainingChars > 0) {
                    std::size_t avail = buf.size() - curIdx;
                    std::size_t need = static_cast<std::size_t>(remainingChars);
                    std::size_t take = (avail < need) ? avail : need;

                    curBuf.append(buf, curIdx, take);
                    curIdx += take;
                    remainingChars -= static_cast<int>(take);

                    if (remainingChars > 0) {
                        isIncomplete = true;
                        break;
                    }
                }

                // Now verify the trailing "\r\n"
                if (buf.size() - curIdx < 2) {
                    isIncomplete = true;
                    break;
                }
                if (buf[curIdx] != '\r' || buf[curIdx + 1] != '\n') {
                    isError = true;
                    respond();
                    reset();
                    break;
                }

                args.push_back(curBuf);
                curBuf.clear();
                curIdx += 2;
                remainingArgs--;

                if (remainingArgs == 0) {
                    isIncomplete = false;
                    status = ReadStatus::noWait;
                    respond();
                    args.clear();
                    // loop continues if another pipelined command is already in buf
                } else {
                    status = ReadStatus::lenWait;
                }
            }
        }

        return flush();
    }
};