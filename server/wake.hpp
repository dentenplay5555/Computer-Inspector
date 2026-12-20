#pragma once
#include <string>
#include <vector>
// Wake on LAN (README): the signal that makes a network card turn its pc on, to everyone in
// every network this computer is in. how many networks it went to; 0: it did not work
int wake_send(const std::vector<std::string>&macs);
bool mac_ok(const std::string&s);            // "a1:b2:c3:d4:e5:f6"
