#include <iostream>
#include "models/Server.hpp"

using namespace std;

int main(){
    //Make Store
    //Make Server
    
    Server server("4567", 10);
    server.eventLoop();
    return 0;
}