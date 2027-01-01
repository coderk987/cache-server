#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>
#include <errno.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <sys/epoll.h>
#include <sys/timerfd.h>
#include <time.h>
#include <fcntl.h>
#include <string>
#include <unordered_map>
#include <thread>
#include <atomic>
#include <sys/stat.h>
#include "UniqueFd.hpp"
#include "Store.hpp"
#include "Client.hpp"


class Server{
    UniqueFd serverFd; //use to find server Fd
    Store* db;
    std::unordered_map<int, Client> clientTable;
    UniqueFd epollFd;
    UniqueFd cleanupTimer;
    struct epoll_event serverEv;
    int connections;
    std::thread bgThread;
    std::atomic<bool> isAofDirty;
    std::string aofBuf;
    UniqueFd aofFile;
    UniqueFd rdbFile;

    void bgfsync(){
        while(true){
            if(isAofDirty.load()){
                fdatasync(aofFile.get());
            }
            sleep(1);
        }
    }
public:
    Server(std::string port="4567", int connections=10, Store* db=nullptr){
        this->db = db;

        struct addrinfo hints{}, *res, *p;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_family = AF_INET;
        hints.ai_flags = AI_PASSIVE;

        int status = getaddrinfo(nullptr, port.c_str(), &hints, &res);
        if(status!=0) throw "error getting address info";

        int yes = 1;
        
        for(p=res; p!=nullptr; p=p->ai_next){
            serverFd.reset(socket(p->ai_family, p->ai_socktype, p->ai_protocol));
            if(!serverFd.valid()) continue;

            status = setsockopt(serverFd.get(), SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(int));
            if(status==-1) continue;

            status = bind(serverFd.get(), p->ai_addr, p->ai_addrlen);
            if(status==-1) continue;

            break;
        }
        if(p==nullptr) throw "error binding socket";

        freeaddrinfo(res);

        if(listen(serverFd.get(), connections) == -1) throw "couldnt listen for sockets";

        int flags = fcntl(serverFd.get(), F_GETFL, 0);
        if(flags==-1) throw "error setting up socket";
        if(fcntl(serverFd.get(), F_SETFL, O_NONBLOCK | flags) == -1) throw "error setting up socket";

        epollFd.reset(epoll_create1(0));
        serverEv.events = EPOLLIN;
        serverEv.data.fd = serverFd.get();
        epoll_ctl(epollFd.get(), EPOLL_CTL_ADD, serverFd.get(), &serverEv);

        this->connections = connections;

        //make timer
        cleanupTimer.reset(timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC));
        if(!cleanupTimer.valid()) throw "error setting up cleanup timer";
        struct itimerspec its{};
        its.it_interval.tv_sec = 0;
        its.it_interval.tv_nsec = 100'000'000; //TODO REPLACE WITH CUSTOM HZ

        its.it_value.tv_sec = 0;
        its.it_value.tv_nsec = 100'000'000;

        timerfd_settime(cleanupTimer.get(), 0, &its, nullptr);
        struct epoll_event timerEv;
        timerEv.data.fd = cleanupTimer.get();
        timerEv.events = EPOLLIN;
        epoll_ctl(epollFd.get(), EPOLL_CTL_ADD, cleanupTimer.get(), &timerEv);

        
        //Persistence setup:
        aofBuf = "";
        db->setAofBuffer(&aofBuf);
        isAofDirty.store(false);
        aofFile.reset(open("/tmp/logs.aof", O_CREAT | O_RDWR | O_APPEND, 0644));
        if(!aofFile.valid()) throw "error forming aof file";
        rdbFile.reset(open("snapshot.rdb", O_CREAT | O_RDWR | O_APPEND, 0644));
        if(!rdbFile.valid()) throw "error forming rdb file";
        bgThread = std::thread(&Server::bgfsync, this);
    }

    void eventLoop(){
        struct epoll_event events[10];
        char buf[BUFSIZ];
        pid_t childpid = -1;
        size_t aofBytes=0;
        UniqueFd tmpAofFile;
        while(1){
            int n = epoll_wait(epollFd.get(), events, 10, -1);
            if(n==-1){
                printf("Error In Waiting for Connections \n");
                break;
            }

            for(int i=0;i<n;i++){
                if(events[i].data.fd==serverFd.get() && (events[i].events & EPOLLIN)){ //connections ready to create
                    while(1){
                        int clientFd = accept4(serverFd.get(), nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
                        if(clientFd==-1){
                            if(errno == EINTR) continue; //mid-connection 
                            break; //nothing to connect anymore
                        }
                        printf("Accepted a Client\n");

                        int one = 1;
                        setsockopt(clientFd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
                        setsockopt(clientFd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

                        struct epoll_event client_ev;
                        client_ev.events = EPOLLIN;
                        client_ev.data.fd = clientFd;

                        epoll_ctl(epollFd.get(), EPOLL_CTL_ADD, clientFd, &client_ev);
                        clientTable.try_emplace(clientFd, clientFd, db);
                        clientTable[clientFd].wantWrite=true;
                    }
                }else if(events[i].data.fd == cleanupTimer.get() && (events[i].events & EPOLLIN)){ //timer fired
                    uint64_t hits = 0;
                    ssize_t status = read(cleanupTimer.get(), &hits, sizeof(hits));
                    if(status==sizeof(hits)){
                        db->expiryCleanup();
                    }
                }else{
                    int cur_fd = events[i].data.fd;
                    auto it = clientTable.find(cur_fd);
                    if (it == clientTable.end()) continue;
                    Client& client = it->second;
                    if(events[i].events & EPOLLIN){ //data ready to read from a socket
                        int numbytes = recv(cur_fd, &buf, BUFSIZ-1, 0);
                        if(numbytes==-1) continue;
                        if(numbytes==0){
                            epoll_ctl(epollFd.get(), EPOLL_CTL_DEL, cur_fd, nullptr);
                            clientTable.erase(cur_fd);
                            continue;
                        }
                        bool x = client.decode(std::string_view(buf, static_cast<std::size_t>(numbytes)));
                        if(x){
                            bool needWrite = client.hasPendingWrite();
                            if(needWrite!=client.wantWrite){
                                epoll_event ev{};
                                ev.data.fd = cur_fd;
                                ev.events = EPOLLIN;
                                if (needWrite) ev.events |= EPOLLOUT;
                                epoll_ctl(epollFd.get(), EPOLL_CTL_MOD, cur_fd, &ev);
                                client.wantWrite = needWrite;
                            }
                        }else{
                            epoll_ctl(epollFd.get(), EPOLL_CTL_DEL, cur_fd, nullptr);
                            clientTable.erase(cur_fd); //unique fd automatic raii;
                            continue;
                        }
                    }else if (events[i].events & EPOLLOUT) {
                        if (!client.flush()) {
                            epoll_ctl(epollFd.get(), EPOLL_CTL_DEL, cur_fd, nullptr);
                            clientTable.erase(it);
                            continue;
                        }

                        if (!client.hasPendingWrite() && client.wantWrite) {
                            epoll_event ev{};
                            ev.data.fd = cur_fd;
                            ev.events = EPOLLIN;
                            epoll_ctl(epollFd.get(), EPOLL_CTL_MOD, cur_fd, &ev);
                            client.wantWrite = false;
                        }
                    }else if(events[i].events & (EPOLLERR | EPOLLHUP)){ //connection closing
                        epoll_ctl(epollFd.get(), EPOLL_CTL_DEL, cur_fd, nullptr);
                        clientTable.erase(cur_fd);
                    }
                }
                if(aofBuf.length()>0){
                    aofBytes+=aofBuf.length();
                    ssize_t status = write(aofFile.get(), aofBuf.c_str(), aofBuf.length());
                    if(status==-1) continue;
                    if(childpid!=-1 && tmpAofFile.valid()){
                        status = write(tmpAofFile.get(), aofBuf.c_str(), aofBuf.length());
                        if(status==-1) continue;
                    }
                    isAofDirty.store(true);
                    aofBuf.clear();
                }

                if(aofBytes/8192 > 100 && childpid==-1){
                    aofBytes=0;
                    tmpAofFile.reset(open("/tmp/templogs.aof",  O_CREAT | O_RDWR | O_APPEND, 0644));
                    childpid = fork();
                    if(childpid == 0){
                        if(db->formSnapshot()) exit(0);
                        else exit(1);
                    }else if(childpid == -1){
                        tmpAofFile.reset();
                    }
                }
                if(childpid>=0){
                    int status = 0;
                    if(waitpid(childpid, &status, WNOHANG)==childpid){
                        childpid = -1;
                        if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
                            ::fdatasync(tmpAofFile.get());
                            ::rename("tmplogs.aof", "logs.aof");
                            aofFile.reset(tmpAofFile.get());
                            tmpAofFile.reset();
                        } else {
                            tmpAofFile.reset();
                            ::unlink("/tmp/templogs.aof");
                        }
                    }
                }
            }
        }
    }

    ~Server(){
        if(bgThread.joinable()) bgThread.join();
    }
};