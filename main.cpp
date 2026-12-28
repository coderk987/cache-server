#include <iostream>
#include "models/Server.hpp"
#include "models/Store.hpp"

using namespace std;

int main(){
    //Make Store
    Store db;
    //Make Server
    
    Server server("4567", 10, &db);
    server.eventLoop();
    return 0;
}