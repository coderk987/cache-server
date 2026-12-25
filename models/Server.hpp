#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <sys/wait.h>
#include <signal.h>
#include <sys/epoll.h>
#include <fcntl.h>
#include <string>
#include "UniqueFd.hpp"
#include "Store.hpp"


class Server{
    UniqueFd serverFd; //use to find server Fd
    //Store& db;
    //vector<Client> clientTable; later on
    UniqueFd epollFd;
    struct epoll_event serverEv;
    int connections;
public:
    Server(std::string port="4567", int connections=10){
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
    }

    void eventLoop(){
        struct epoll_event events[10];
        char buf[100];
        while(1){
            int n = epoll_wait(epollFd.get(), events, connections, -1);
            if(n==-1){
                printf("Error In Waiting for Connections \n");
                break;
            }

            for(int i=0;i<n;i++){
                if(events[i].data.fd==serverFd.get() && (events[i].events & EPOLLIN)){ //connections ready to create
                    while(1){
                        int client_fd = accept4(serverFd.get(), nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
                        if(client_fd==-1){
                            if(errno == EINTR) continue; //mid-connection 
                            break; //nothing to connect anymore
                        }

                        printf("Accepted a Client\n");

                        int flags = fcntl(client_fd, F_GETFL, 0);
                        if(flags==-1) throw "error setting up socket";
                        if(fcntl(client_fd, F_SETFL, flags | O_NONBLOCK) == -1) throw "error setting up socket";

                        struct epoll_event client_ev;
                        client_ev.events = EPOLLIN;
                        client_ev.data.fd = client_fd;

                        epoll_ctl(epollFd.get(), EPOLL_CTL_ADD, client_fd, &client_ev);
                    }
                }else{
                    int cur_fd = events[i].data.fd;
                    if(events[i].events & EPOLLIN){ //data ready to read from a socket
                        int numbytes = recv(cur_fd, &buf, 100-1, 0);
                        if(numbytes==-1) continue;
                        if(numbytes==0){
                            epoll_ctl(epollFd.get(), EPOLL_CTL_DEL, cur_fd, nullptr);
                            close(cur_fd);
                        }
                        buf[numbytes]='\0';

                        //parse buffer and get response
                        //send response
                        const char *response = "+OK\r\n";
                        send(cur_fd, response, strlen(response), MSG_NOSIGNAL); //simply replying with OK
                    }else if(events[i].events & (EPOLLERR | EPOLLHUP)){ //connection closing
                        epoll_ctl(epollFd.get(), EPOLL_CTL_DEL, cur_fd, nullptr);
                        close(cur_fd);
                    }
                }
            }
        }
    }
};