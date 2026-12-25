#pragma once

#include <unistd.h>

class UniqueFd{
    int fd;
public:
    UniqueFd(int _fd = -1) noexcept{
        fd = _fd;
    }

    int get() const noexcept{
        return fd;
    }

    int valid() const noexcept{
        return fd>=0;
    }

    //cant copy
    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;

    ~UniqueFd() noexcept{
        if(fd>=0) close(fd);
    }

    void reset(int new_fd = -1) noexcept {
        int old_fd = fd;
        fd = new_fd;
        if(old_fd >= 0) close(old_fd);
    }
};